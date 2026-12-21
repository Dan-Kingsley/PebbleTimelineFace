#include <pebble.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

// ---------------- Config / persistence ----------------
typedef enum {
  HAND_THIN = 0, HAND_THICK = 1, HAND_ROUNDED = 2, HAND_ARROW = 3, HAND_SPIKY = 4, HAND_BATON_DOT = 5
} HandStyle;
typedef enum {
  MARK_DOTS = 0, MARK_BATONS = 1, MARK_NUM_3_6_9_12 = 2, MARK_NUM_FULL = 3, MARK_MINIMAL = 4, MARK_FOCUS = 5
} MarkerStyle;
typedef enum {
  W_EMPTY=0, W_BATTERY=1, W_DATE=2, W_DAY=3, W_DAY_DATE=4, W_DIGITAL_12=5, W_DIGITAL_24=6,
  W_NEXT_EVENT=7, W_TIME_TO_NEXT=8, W_NEXT_SUN=9, W_STEPS=10
} WidgetType;
typedef enum { RAIN_FILL = 0, RAIN_BORDER = 1, RAIN_LINE = 2, RAIN_STRIPES = 3 } RainStyle;
typedef enum { THEME_AUTO = 0, THEME_DAY = 1, THEME_NIGHT = 2 } ThemeMode;

#define PKEY_HAND 1
#define PKEY_MARKER 2
#define PKEY_THICK 3
#define PKEY_FADE 4        // old fade length setting; deleted on load
#define PKEY_TIMELINE 5    // timeline length in hours: 12 (rings) or 24 (spiral)
#define PKEY_RAIN_STYLE 6
#define PKEY_THEME 7
#define PKEY_SLOT_TOP 10
#define PKEY_SLOT_MID 11
#define PKEY_SLOT_LEFT 12
#define PKEY_SLOT_RIGHT 13
#define PKEY_SLOT_BOTTOM 14
#define PKEY_SUNRISE 20
#define PKEY_SUNSET 21
#define PKEY_RAIN 22
#define PKEY_EVENTS 23     // old manually entered "HH:MM-HH:MM:Title" list; deleted on load
#define PKEY_CAL_EVENTS 26 // calendar events, in the CALENDAR_EVENTS wire format
#define PKEY_TEMP 24
#define PKEY_COND 25

typedef struct {
  int hand_style;
  int marker_style;
  int ring_thickness; // px
  int timeline_hours; // 12 or 24
  int rain_style;     // RainStyle
  int theme;          // ThemeMode
  int slot[5];        // top,mid,left,right,bottom
} Settings;

static Settings s_settings;

// Colours for the current theme (day = light face, night = dark face), set at
// the start of each redraw by theme_update().
typedef struct {
  bool light;
  GColor bg, fg, fg_dim, fg_faint; // text/markers, strongest to faintest
  GColor track;                    // empty event track
  GColor day, night;               // day / night on the sun strip
  GColor minute;                   // minute hand
} Theme;
static Theme s_theme;

// A calendar event from the phone (PebbleKit JS reads the Pebble app's built-in
// calendar/event plugin source). Times are absolute so a stored event never
// reappears on a later day.
typedef struct {
  time_t start;
  time_t end;
  char title[16];
  uint8_t color_idx; // see event_color()
} Event;

#define MAX_EVENTS 8
static Event s_events[MAX_EVENTS];
static int s_event_count = 0;

static int s_sunrise = 6*60 + 30; // minutes
static int s_sunset = 20*60 + 0;
static char s_rain_slots[49]; // 48 chars + null, '1' rainy
static bool s_has_weather = false;

static Window *s_window;
static Layer *s_canvas_layer;
static int s_battery_level = 100;
static bool s_bt_connected = true;

// ---------------- Utility ----------------
static int clamp_int(int v, int lo, int hi) { if (v < lo) return lo; if (v > hi) return hi; return v; }

static GPoint polar_point(GPoint center, int32_t angle, int16_t radius) {
  return (GPoint){
    .x = (int16_t)(center.x + (sin_lookup(angle) * radius / TRIG_MAX_RATIO)),
    .y = (int16_t)(center.y - (cos_lookup(angle) * radius / TRIG_MAX_RATIO))
  };
}

static int minutes_now(struct tm *t) {
  return t->tm_hour * 60 + t->tm_min;
}

static int mod1440(int v) {
  v %= 1440;
  if (v < 0) v += 1440;
  return v;
}

// circular forward distance from a->b in minutes (0..1439)
static int forward_diff(int from, int to) {
  int d = to - from;
  while (d < 0) d += 1440;
  while (d >= 1440) d -= 1440;
  return d;
}

// ---------------- Events parsing ----------------
static GColor event_color(int idx) {
#ifdef PBL_COLOR
  if (s_theme.light) { // darker shades that read on white
    switch (idx % 6) {
      case 0: return GColorCobaltBlue;
      case 1: return GColorIslamicGreen;
      case 2: return GColorOrange;
      case 3: return GColorFashionMagenta;
      case 4: return GColorWindsorTan;
      default: return GColorVividViolet;
    }
  }
  switch (idx % 6) {
    case 0: return GColorVividCerulean;
    case 1: return GColorMintGreen;
    case 2: return GColorRajah;
    case 3: return GColorShockingPink;
    case 4: return GColorYellow;
    default: return GColorBabyBlueEyes;
  }
#else
  return s_theme.fg;
#endif
}

// Copy at most dst_sz-1 bytes without splitting a UTF-8 character.
static void copy_utf8(char *dst, size_t dst_sz, const char *src) {
  size_t n = strlen(src);
  if (n > dst_sz - 1) {
    n = dst_sz - 1;
    while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--; // back off a continuation byte
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

// Reads an unsigned decimal number; returns false if there are no digits.
static bool read_uint(char **p, long *out) {
  if (!isdigit((unsigned char)**p)) return false;
  long v = 0;
  while (isdigit((unsigned char)**p)) { v = v * 10 + (**p - '0'); (*p)++; }
  *out = v;
  return true;
}

// CALENDAR_EVENTS wire format (built by src/pkjs/index.js, <= 255 bytes so it
// fits one persist string):
//   "<base>;<start>-<end>:<title>;<start>-<end>:<title>;..."
// <base> is Unix time in minutes; <start>/<end> are minutes after <base>.
// Titles never contain ';'.
static void parse_events_string(const char *str) {
  s_event_count = 0;
  if (!str || !str[0]) return;
  char buf[PERSIST_STRING_MAX_LENGTH];
  strncpy(buf, str, sizeof(buf)-1);
  buf[sizeof(buf)-1] = '\0';
  char *p = buf;
  long base;
  if (!read_uint(&p, &base) || *p != ';') return; // not this format (e.g. the old manual list)
  p++;
  while (*p && s_event_count < MAX_EVENTS) {
    char *seg = p;
    while (*p && *p != ';') p++;
    if (*p == ';') { *p = '\0'; p++; }
    char *q = seg;
    long s_off, e_off;
    if (!read_uint(&q, &s_off) || *q++ != '-' || !read_uint(&q, &e_off) || *q++ != ':') continue;
    if (e_off <= s_off) continue;
    Event *e = &s_events[s_event_count];
    e->start = (time_t)(base + s_off) * 60;
    e->end = (time_t)(base + e_off) * 60;
    copy_utf8(e->title, sizeof(e->title), q);
    // Colour from the title, so an event keeps its colour as others come and go.
    unsigned int h = 0;
    for (const char *c = e->title; *c; c++) h = h * 31 + (unsigned char)*c;
    e->color_idx = (uint8_t)(h % 6);
    s_event_count++;
  }
}

// ---------------- Settings ----------------
static void settings_set_defaults(void) {
  s_settings.hand_style = HAND_THICK;
  s_settings.marker_style = MARK_FOCUS;
  s_settings.ring_thickness = 10;
  s_settings.timeline_hours = 12;
  s_settings.rain_style = RAIN_FILL;
  s_settings.theme = THEME_AUTO;
  s_settings.slot[0] = W_DAY_DATE;      // top
  s_settings.slot[1] = W_EMPTY;         // mid
  s_settings.slot[2] = W_BATTERY;       // left
  s_settings.slot[3] = W_TIME_TO_NEXT;  // right
  s_settings.slot[4] = W_DIGITAL_12;    // bottom
}

static void settings_load(void) {
  settings_set_defaults();
  if (persist_exists(PKEY_HAND)) s_settings.hand_style = persist_read_int(PKEY_HAND);
  if (persist_exists(PKEY_MARKER)) s_settings.marker_style = persist_read_int(PKEY_MARKER);
  if (persist_exists(PKEY_THICK)) s_settings.ring_thickness = persist_read_int(PKEY_THICK);
  if (persist_exists(PKEY_FADE)) persist_delete(PKEY_FADE); // the timeline tapers instead
  if (persist_exists(PKEY_TIMELINE)) s_settings.timeline_hours = persist_read_int(PKEY_TIMELINE);
  if (persist_exists(PKEY_RAIN_STYLE)) s_settings.rain_style = persist_read_int(PKEY_RAIN_STYLE);
  if (persist_exists(PKEY_THEME)) s_settings.theme = persist_read_int(PKEY_THEME);
  if (persist_exists(PKEY_SLOT_TOP)) s_settings.slot[0] = persist_read_int(PKEY_SLOT_TOP);
  if (persist_exists(PKEY_SLOT_MID)) s_settings.slot[1] = persist_read_int(PKEY_SLOT_MID);
  if (persist_exists(PKEY_SLOT_LEFT)) s_settings.slot[2] = persist_read_int(PKEY_SLOT_LEFT);
  if (persist_exists(PKEY_SLOT_RIGHT)) s_settings.slot[3] = persist_read_int(PKEY_SLOT_RIGHT);
  if (persist_exists(PKEY_SLOT_BOTTOM)) s_settings.slot[4] = persist_read_int(PKEY_SLOT_BOTTOM);
  s_settings.ring_thickness = clamp_int(s_settings.ring_thickness, 6, 18);
  if (s_settings.timeline_hours != 24) s_settings.timeline_hours = 12;
  s_settings.rain_style = clamp_int(s_settings.rain_style, RAIN_FILL, RAIN_STRIPES);
  s_settings.theme = clamp_int(s_settings.theme, THEME_AUTO, THEME_NIGHT);

  if (persist_exists(PKEY_SUNRISE)) s_sunrise = persist_read_int(PKEY_SUNRISE);
  if (persist_exists(PKEY_SUNSET)) s_sunset = persist_read_int(PKEY_SUNSET);
  if (persist_exists(PKEY_RAIN)) {
    persist_read_string(PKEY_RAIN, s_rain_slots, sizeof(s_rain_slots));
  } else {
    strncpy(s_rain_slots, "000000000000000000000000000000000000000000000000", sizeof(s_rain_slots));
    s_rain_slots[48] = '\0';
  }
  if (persist_exists(PKEY_EVENTS)) persist_delete(PKEY_EVENTS); // manual events are gone
  char evbuf[PERSIST_STRING_MAX_LENGTH] = "";
  if (persist_exists(PKEY_CAL_EVENTS)) {
    persist_read_string(PKEY_CAL_EVENTS, evbuf, sizeof(evbuf));
  }
  parse_events_string(evbuf);
  s_has_weather = persist_exists(PKEY_SUNRISE) && persist_exists(PKEY_SUNSET);
}

static void settings_save(void) {
  persist_write_int(PKEY_HAND, s_settings.hand_style);
  persist_write_int(PKEY_MARKER, s_settings.marker_style);
  persist_write_int(PKEY_THICK, s_settings.ring_thickness);
  persist_write_int(PKEY_TIMELINE, s_settings.timeline_hours);
  persist_write_int(PKEY_RAIN_STYLE, s_settings.rain_style);
  persist_write_int(PKEY_THEME, s_settings.theme);
  persist_write_int(PKEY_SLOT_TOP, s_settings.slot[0]);
  persist_write_int(PKEY_SLOT_MID, s_settings.slot[1]);
  persist_write_int(PKEY_SLOT_LEFT, s_settings.slot[2]);
  persist_write_int(PKEY_SLOT_RIGHT, s_settings.slot[3]);
  persist_write_int(PKEY_SLOT_BOTTOM, s_settings.slot[4]);
}

// ---------------- Timeline ----------------
// The timeline starts under the hour hand and runs clockwise. It has two strips:
//   sun strip (outer): day (yellow) / night (grey), blue where rain is forecast
//   event strip (inner): calendar events, on a thin track
// Two layouts (the "Timeline" setting):
//   12h: two concentric rings, once round the dial (sun outside, events inside).
//   24h: two spirals, one after the other, winding outward. The event spiral
//        starts on the inside under the hour hand and does two laps; the sun
//        spiral carries on from where it ends for two more laps, outermost.
// Both taper from full width at now to a sliver at the far end, so the thick
// start sits beside the thin end, right where the hour hand points.
#define RING_STEP 10       // minutes per drawn segment
#define RING_GAP 2         // px between the rings (12h)
#define LAP_GAP 2          // px between spiral laps (24h)
#define RING_MARGIN 2      // px between the timeline and the screen edge
#define RING_END_PCT 15    // width at the far end, % of full width

static bool is_spiral(void) { return s_settings.timeline_hours == 24; }
static int timeline_min(void) { return is_spiral() ? 1440 : 720; }

// Strip widths. Rings get the full setting each. The spiral has four laps, so
// each strip is half the setting to fit in about the same space.
static int spiral_w(void) {
  int w = s_settings.ring_thickness / 2;
  return w < 3 ? 3 : w;
}
static int event_w(void) { return is_spiral() ? spiral_w() : s_settings.ring_thickness; }
static int sun_w(void) { return is_spiral() ? spiral_w() : s_settings.ring_thickness; }
static int lap_pitch(void) { return spiral_w() + LAP_GAP; }
// Radial space the timeline takes from the screen edge inward.
static int ring_footprint(void) {
  if (is_spiral()) return RING_MARGIN + 4 * lap_pitch() + spiral_w();
  return RING_MARGIN + sun_w() + RING_GAP + event_w();
}

static int32_t minute_to_angle(int minute_in_day) {
  // Position on the 12h dial; the hour hand uses the same mapping.
  return ((mod1440(minute_in_day) % 720) * TRIG_MAX_ANGLE) / 720;
}

static bool is_rainy_at(int minute_in_day) {
  int slot = mod1440(minute_in_day) / 30; // 0..47
  return s_rain_slots[slot] == '1';
}

static bool is_daytime(int minute_in_day) {
  int m = mod1440(minute_in_day);
  if (s_sunrise == s_sunset) return true;
  if (s_sunrise < s_sunset) {
    return (m >= s_sunrise && m < s_sunset);
  } else {
    // crosses midnight (unlikely but safe)
    return (m >= s_sunrise || m < s_sunset);
  }
}

static void theme_update(int now_min) {
  s_theme.light = s_settings.theme == THEME_DAY ||
                  (s_settings.theme == THEME_AUTO && is_daytime(now_min));
#ifdef PBL_COLOR
  if (s_theme.light) {
    s_theme = (Theme){ .light = true, .bg = GColorWhite, .fg = GColorBlack,
      .fg_dim = GColorDarkGray, .fg_faint = GColorLightGray, .track = GColorLightGray,
      .day = GColorChromeYellow, .night = GColorDarkGray, .minute = GColorCobaltBlue };
  } else {
    s_theme = (Theme){ .light = false, .bg = GColorBlack, .fg = GColorWhite,
      .fg_dim = GColorLightGray, .fg_faint = GColorDarkGray, .track = GColorDarkGray,
      .day = GColorYellow, .night = GColorDarkGray, .minute = GColorPictonBlue };
  }
#else
  bool l = s_theme.light;
  s_theme = (Theme){ .light = l, .bg = l ? GColorWhite : GColorBlack, .fg = l ? GColorBlack : GColorWhite,
    .fg_dim = l ? GColorBlack : GColorWhite, .fg_faint = GColorDarkGray, .track = GColorDarkGray,
    .day = l ? GColorBlack : GColorWhite, .night = GColorDarkGray, .minute = l ? GColorBlack : GColorWhite };
#endif
}

// Width of a strip `ahead` minutes from now: shrinks linearly over the timeline.
static int taper_width(int full, int ahead) {
  int pct = 100 - ((100 - RING_END_PCT) * ahead) / timeline_min();
  int w = (full * pct + 50) / 100;
  return w < 1 ? 1 : w;
}

// Fills an arc from radius r_out inward `width` px, between two minutes of the
// day (less than 12h apart).
static void draw_arc_out(GContext *ctx, GPoint center, int r_out, int width,
                         int start_min, int end_min, GColor color) {
  if (width < 1) return;
  GRect frame = GRect(center.x - r_out, center.y - r_out, r_out * 2, r_out * 2);
  int32_t a0 = minute_to_angle(start_min);
  int32_t a1 = minute_to_angle(end_min);
  graphics_context_set_fill_color(ctx, color);
  if (a1 <= a0) { // passes 12 o'clock
    graphics_fill_radial(ctx, frame, GOvalScaleModeFitCircle, width, a0, TRIG_MAX_ANGLE);
    if (a1 > 0) graphics_fill_radial(ctx, frame, GOvalScaleModeFitCircle, width, 0, a1);
  } else {
    graphics_fill_radial(ctx, frame, GOvalScaleModeFitCircle, width, a0, a1);
  }
}

// Same, centred on radius r_mid.
static void draw_arc(GContext *ctx, GPoint center, int r_mid, int width,
                     int start_min, int end_min, GColor color) {
  draw_arc_out(ctx, center, r_mid + width / 2, width, start_min, end_min, color);
}

// Centre radius of a strip `ahead` minutes from now.
static int strip_mid(GRect bounds, bool event_strip, int ahead) {
  int edge = (bounds.size.w < bounds.size.h ? bounds.size.w : bounds.size.h) / 2 - RING_MARGIN;
  if (!is_spiral()) {
    return event_strip ? edge - sun_w() - RING_GAP - event_w() / 2 : edge - sun_w() / 2;
  }
  // Spiral: moves out one lap pitch every 12h. The event spiral's first lap is
  // innermost; the sun spiral starts two laps out, where the event spiral ends.
  int inner = edge - 4 * lap_pitch() - spiral_w();
  int r = inner + (event_strip ? 0 : 2 * lap_pitch()) + (lap_pitch() * ahead + 360) / 720;
  return r + spiral_w() / 2;
}

// Draws [from, to) minutes ahead of now on one strip, split into RING_STEP
// pieces so the width (and the spiral's radius) follows the timeline. Each piece
// runs a minute past its end (abutting anti-aliased arcs leave hairline gaps),
// and pieces are drawn far to near so the wider piece covers the seam.
static void draw_strip_span(GContext *ctx, GRect bounds, GPoint center, bool event_strip,
                            int now_min, int from, int to, int full_width, GColor color) {
  if (to <= from) return;
  for (int d = ((to - 1) / RING_STEP) * RING_STEP; d + RING_STEP > from; d -= RING_STEP) {
    int s = d > from ? d : from;
    int e = d + RING_STEP < to ? d + RING_STEP : to;
    int mid = (s + e) / 2;
    int w = taper_width(full_width, mid);
    draw_arc(ctx, center, strip_mid(bounds, event_strip, mid), w,
             now_min + s, now_min + (e < timeline_min() ? e + 1 : e), color);
  }
}

#ifdef PBL_COLOR
#define RAIN_DAY GColorVividCerulean
#define RAIN_NIGHT GColorCobaltBlue
#else
#define RAIN_DAY GColorBlack
#define RAIN_NIGHT GColorWhite
#endif

// Rain marks on one RING_STEP block of the sun strip, drawn over the day/night
// colour (see the "Rain" setting).
static void draw_rain_block(GContext *ctx, GRect bounds, GPoint center, int now_min, int d) {
  int mid = d + RING_STEP / 2;
  GColor rain = is_daytime(now_min + mid) ? RAIN_DAY : RAIN_NIGHT;
  int w = taper_width(sun_w(), mid);
  int r_out = strip_mid(bounds, false, mid) + w / 2;
  int s = now_min + d;
  int e = now_min + d + RING_STEP + (d + RING_STEP < timeline_min() ? 1 : 0);
  switch (s_settings.rain_style) {
    case RAIN_BORDER: {   // a band along both edges
      int b = w >= 9 ? 3 : (w >= 5 ? 2 : 1);
      if (w <= 2 * b) { draw_arc_out(ctx, center, r_out, w, s, e, rain); break; }
      draw_arc_out(ctx, center, r_out, b, s, e, rain);
      draw_arc_out(ctx, center, r_out - w + b, b, s, e, rain);
      break;
    }
    case RAIN_LINE: {     // a line along the middle
      int lw = w / 3 < 2 ? (w < 2 ? w : 2) : w / 3;
      draw_arc_out(ctx, center, r_out - (w - lw) / 2, lw, s, e, rain);
      break;
    }
    case RAIN_STRIPES: {  // bars across the strip, 3 of every 7 minutes of the day
      int end = now_min + timeline_min();
      for (int m = s; m < now_min + d + RING_STEP; m++) {
        if (m % 7) continue;
        draw_arc_out(ctx, center, r_out, w, m, m + 3 < end ? m + 3 : end, rain);
      }
      break;
    }
    default: break;       // RAIN_FILL is drawn as the strip colour
  }
}

static void draw_sun_strip(GContext *ctx, GRect bounds, GPoint center, int now_min) {
  bool fill = s_settings.rain_style == RAIN_FILL;
  for (int d = timeline_min() - RING_STEP; d >= 0; d -= RING_STEP) { // far to near, see draw_strip_span
    int mid = now_min + d + RING_STEP / 2;
    bool day = is_daytime(mid);
    GColor c = day ? s_theme.day : s_theme.night;
    if (fill && is_rainy_at(mid)) c = day ? RAIN_DAY : RAIN_NIGHT;
    draw_strip_span(ctx, bounds, center, false, now_min, d, d + RING_STEP, sun_w(), c);
  }
  // Second pass so the next block's overlap can't cut into the rain marks.
  if (fill) return;
  for (int d = timeline_min() - RING_STEP; d >= 0; d -= RING_STEP) {
    if (is_rainy_at(now_min + d + RING_STEP / 2)) draw_rain_block(ctx, bounds, center, now_min, d);
  }
}

static void draw_event_strip(GContext *ctx, GRect bounds, GPoint center, int now_min) {
  int span = timeline_min();
  time_t now = time(NULL);
  // Each event as minutes ahead of now, clipped to the timeline.
  int ev_s[MAX_EVENTS], ev_e[MAX_EVENTS];
  for (int i = 0; i < s_event_count; i++) {
    long s = (long)(s_events[i].start - now) / 60;
    long e = (long)(s_events[i].end - now) / 60;
    ev_s[i] = s < 0 ? 0 : (s > span ? span : (int)s);
    ev_e[i] = e < 0 ? 0 : (e > span ? span : (int)e);
  }

  // Thin track between events, so the strip is visible when the calendar is empty.
  for (int d = span - RING_STEP; d >= 0; d -= RING_STEP) {
    int mid = d + RING_STEP / 2;
    bool covered = false;
    for (int i = 0; i < s_event_count && !covered; i++) {
      covered = mid >= ev_s[i] && mid < ev_e[i];
    }
    if (!covered) {
      draw_strip_span(ctx, bounds, center, true, now_min, d, d + RING_STEP,
                      (event_w() + 1) / 2, s_theme.track);
    }
  }

  for (int i = 0; i < s_event_count; i++) {
    int s = ev_s[i];
    int e = ev_e[i];
    if (e <= s) continue;
    if (e - s > 4 && e < span) e -= 2; // small gap before the next event
    draw_strip_span(ctx, bounds, center, true, now_min, s, e, event_w(), event_color(s_events[i].color_idx));
  }
}

// ---------------- Markers & hands ----------------
// Focus mode: distance of the dots (and the current-hour number that replaces
// one) inside the marker radius. Far enough in that the number clears the ring.
#define FOCUS_INSET 10
// Widgets stay this far inside the ring so they never cover a numeral.
#define NUMERAL_CLEAR_V 30 // above/below: clears "12" and "6"
#define NUMERAL_CLEAR_H 24 // beside: "3" and "9" are narrow

static bool shows_numerals(void) {
  int m = s_settings.marker_style;
  return m == MARK_NUM_3_6_9_12 || m == MARK_NUM_FULL || m == MARK_FOCUS;
}

static const char *hour_numeral(int h) {
  switch (h) {
    case 0: return "12"; case 1: return "1"; case 2: return "2"; case 3: return "3";
    case 4: return "4"; case 5: return "5"; case 6: return "6"; case 7: return "7";
    case 8: return "8"; case 9: return "9"; case 10: return "10"; case 11: return "11";
    default: return "";
  }
}

static void draw_markers(GContext *ctx, GRect bounds, GPoint center, int hour_12) {
  int radius = (bounds.size.w < bounds.size.h ? bounds.size.w : bounds.size.h) / 2 - ring_footprint() - 4;
  if (radius < 40) radius = (bounds.size.w < bounds.size.h ? bounds.size.w : bounds.size.h) / 2 - 30;

  graphics_context_set_text_color(ctx, s_theme.fg);
  for (int i = 0; i < 12; i++) {
    int32_t angle = (i * TRIG_MAX_ANGLE) / 12;
    bool is_cardinal = (i % 3 == 0);
    int marker_outer = radius;
    int marker_inner = radius - (is_cardinal ? 8 : 4);

    switch (s_settings.marker_style) {
      case MARK_DOTS: {
        int r = is_cardinal ? 3 : 2;
        GPoint p = polar_point(center, angle, radius - 4);
#ifdef PBL_COLOR
        graphics_context_set_fill_color(ctx, is_cardinal ? s_theme.fg : s_theme.fg_dim);
#else
        graphics_context_set_fill_color(ctx, s_theme.fg);
#endif
        graphics_fill_circle(ctx, p, r);
        break;
      }
      case MARK_BATONS: {
        GPoint p1 = polar_point(center, angle, marker_inner);
        GPoint p2 = polar_point(center, angle, marker_outer);
        graphics_context_set_stroke_color(ctx, s_theme.fg);
        graphics_context_set_stroke_width(ctx, is_cardinal ? 3 : 1);
        graphics_draw_line(ctx, p1, p2);
        break;
      }
      case MARK_NUM_3_6_9_12: {
        if (is_cardinal) {
          GPoint p = polar_point(center, angle, radius - 10);
          const char *num = hour_numeral(i);
          GRect box = GRect(p.x - 10, p.y - 10, 20, 20);
          graphics_draw_text(ctx, num, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD), box,
                             GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
        } else {
          GPoint p = polar_point(center, angle, radius - 4);
          graphics_context_set_fill_color(ctx, s_theme.fg_dim);
          graphics_fill_circle(ctx, p, 1);
        }
        break;
      }
      case MARK_NUM_FULL: {
        GPoint p = polar_point(center, angle, radius - 10);
        const char *num = hour_numeral(i);
        GRect box = GRect(p.x - 10, p.y - 10, 20, 20);
        graphics_draw_text(ctx, num, fonts_get_system_font(is_cardinal ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14),
                           box, GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
        break;
      }
      case MARK_MINIMAL: {
        if (is_cardinal) {
          GPoint p1 = polar_point(center, angle, marker_inner);
          GPoint p2 = polar_point(center, angle, marker_outer);
          graphics_context_set_stroke_color(ctx, s_theme.fg_dim);
          graphics_context_set_stroke_width(ctx, 2);
          graphics_draw_line(ctx, p1, p2);
        }
        break;
      }
      case MARK_FOCUS: {
        // show only current hour number; others as dots
        int current = hour_12 % 12;
        // The number takes the place of its dot: both are centred on the same point.
        GPoint p = polar_point(center, angle, radius - FOCUS_INSET);
        if (i == current) {
          const char *num = hour_numeral(i);
          // Gothic 24 draws digits ~8px below the box top; shift up to centre them on p.
          GRect box = GRect(p.x - 16, p.y - 16, 32, 28);
          graphics_draw_text(ctx, num, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), box,
                             GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
        } else {
          graphics_context_set_fill_color(ctx, s_theme.fg_faint);
          graphics_fill_circle(ctx, p, is_cardinal ? 2 : 1);
        }
        break;
      }
      default: break;
    }
  }
}

static void draw_hand_line(GContext *ctx, GPoint center, int32_t angle, int16_t length, int16_t tail, int width, GColor color) {
  GPoint tip = polar_point(center, angle, length);
  GPoint back = polar_point(center, angle + TRIG_MAX_ANGLE/2, tail);
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, width);
  graphics_draw_line(ctx, back, tip);
}

static void draw_hand_rounded(GContext *ctx, GPoint center, int32_t angle, int16_t length, int16_t tail, int width, GColor color) {
  // draw as thick line with circle tip
  draw_hand_line(ctx, center, angle, length - width, tail, width, color);
  GPoint tip = polar_point(center, angle, length - width/2);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_circle(ctx, tip, width/2 + 1);
  graphics_fill_circle(ctx, center, width/2);
}

static void draw_hand_arrow(GContext *ctx, GPoint center, int32_t angle, int16_t length, int16_t tail, int width, GColor color) {
  // shaft
  draw_hand_line(ctx, center, angle, length - 8, tail, width, color);
  // arrow head
  GPoint tip = polar_point(center, angle, length);
  GPoint left = polar_point(center, angle - (TRIG_MAX_ANGLE/24), length - 10);
  GPoint right = polar_point(center, angle + (TRIG_MAX_ANGLE/24), length - 10);
  // fill triangle via path
  GPathInfo info;
  GPoint pts[3];
  pts[0] = tip; pts[1] = left; pts[2] = right;
  info.num_points = 3; info.points = pts;
  GPath *p = gpath_create(&info);
  graphics_context_set_fill_color(ctx, color);
  gpath_draw_filled(ctx, p);
  gpath_destroy(p);
}

static void draw_hand_spiky(GContext *ctx, GPoint center, int32_t angle, int16_t length, int16_t tail, int width, GColor color) {
  // diamond-like thin hand
  GPoint tip = polar_point(center, angle, length);
  GPoint back = polar_point(center, angle + TRIG_MAX_ANGLE/2, tail);
  int32_t left_a = angle - TRIG_MAX_ANGLE/4;
  int32_t right_a = angle + TRIG_MAX_ANGLE/4;
  int16_t half_w = width > 2 ? width : 2;
  GPoint left = polar_point(center, left_a, half_w);
  GPoint right = polar_point(center, right_a, half_w);
  GPoint pts[4] = { tip, right, back, left };
  GPathInfo info = { .num_points = 4, .points = pts };
  GPath *p = gpath_create(&info);
  graphics_context_set_fill_color(ctx, color);
  gpath_draw_filled(ctx, p);
#ifdef PBL_COLOR
  graphics_context_set_stroke_color(ctx, s_theme.bg);
  graphics_context_set_stroke_width(ctx, 1);
  gpath_draw_outline(ctx, p);
#endif
  gpath_destroy(p);
}

static void draw_hand_baton_dot(GContext *ctx, GPoint center, int32_t angle, int16_t length, int16_t tail, int width, GColor color) {
  draw_hand_line(ctx, center, angle, length - 6, tail, width, color);
  GPoint tip = polar_point(center, angle, length - 6);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_circle(ctx, tip, width + 1);
#ifdef PBL_COLOR
  graphics_context_set_fill_color(ctx, s_theme.bg);
  graphics_fill_circle(ctx, tip, 1);
#endif
}

static void draw_hand(GContext *ctx, GPoint center, int32_t angle, int16_t length, int16_t tail, int width, GColor color) {
  switch (s_settings.hand_style) {
    case HAND_THIN:      draw_hand_line(ctx, center, angle, length, tail, 1, color); break;
    case HAND_THICK:     draw_hand_line(ctx, center, angle, length, tail, width, color); break;
    case HAND_ROUNDED:   draw_hand_rounded(ctx, center, angle, length, tail, width, color); break;
    case HAND_ARROW:     draw_hand_arrow(ctx, center, angle, length, tail, width, color); break;
    case HAND_SPIKY:     draw_hand_spiky(ctx, center, angle, length, tail, width, color); break;
    case HAND_BATON_DOT: draw_hand_baton_dot(ctx, center, angle, length, tail, width, color); break;
    default:             draw_hand_line(ctx, center, angle, length, tail, width, color); break;
  }
}

static void draw_hands(GContext *ctx, GRect bounds, GPoint center, struct tm *t) {
  int radius = (bounds.size.w < bounds.size.h ? bounds.size.w : bounds.size.h) / 2 - ring_footprint() - 8;
  if (radius < 35) radius = (bounds.size.w < bounds.size.h ? bounds.size.w : bounds.size.h) / 2 - 34;

  int minute = t->tm_min;
  int hour = t->tm_hour % 12;

  int32_t min_angle = TRIG_MAX_ANGLE * minute / 60;
  int32_t hour_angle = (TRIG_MAX_ANGLE * (hour * 60 + minute)) / (12 * 60);

  int16_t min_len = radius - 6;
  int16_t hour_len = (radius * 65) / 100;

  // hour hand
#ifdef PBL_COLOR
  draw_hand(ctx, center, hour_angle, hour_len, 10, 5, s_theme.fg);
#else
  draw_hand(ctx, center, hour_angle, hour_len, 10, 3, s_theme.fg);
#endif
  // minute hand
#ifdef PBL_COLOR
  draw_hand(ctx, center, min_angle, min_len, 12, 3, s_theme.minute);
#else
  draw_hand(ctx, center, min_angle, min_len, 12, 1, s_theme.fg);
#endif

  // center cap
  graphics_context_set_fill_color(ctx, s_theme.fg);
  graphics_fill_circle(ctx, center, 4);
#ifdef PBL_COLOR
  graphics_context_set_fill_color(ctx, GColorDarkCandyAppleRed);
  graphics_fill_circle(ctx, center, 2);
#else
  graphics_context_set_fill_color(ctx, s_theme.bg);
  graphics_fill_circle(ctx, center, 2);
#endif
}

// ---------------- Widgets ----------------
static void format_time_hm(int minutes, bool use_24h, char *out, size_t out_sz) {
  minutes = mod1440(minutes);
  int h = minutes / 60;
  int m = minutes % 60;
  if (use_24h) {
    snprintf(out, out_sz, "%02d:%02d", h, m);
  } else {
    int h12 = h % 12; if (h12 == 0) h12 = 12;
    snprintf(out, out_sz, "%d:%02d%s", h12, m, (h >= 12) ? "p" : "a");
  }
}

// The event in progress, else the soonest one starting within 24h.
static Event *find_next_event(time_t now) {
  Event *best = NULL;
  for (int i = 0; i < s_event_count; i++) {
    Event *e = &s_events[i];
    if (e->end <= now || e->start >= now + 24 * 3600) continue;
    if (e->start <= now) return e; // ongoing
    if (!best || e->start < best->start) best = e;
  }
  return best;
}

// "45m" or "3h05"
static void format_duration(int minutes, char *out, size_t out_sz) {
  if (minutes < 60) snprintf(out, out_sz, "%dm", minutes);
  else snprintf(out, out_sz, "%dh%02d", minutes / 60, minutes % 60);
}

static bool next_sun_is_rise(int now_min) {
  return forward_diff(now_min, s_sunrise) <= forward_diff(now_min, s_sunset);
}

static void get_widget_text(int type, struct tm *t, char *out, size_t out_sz) {
  out[0] = '\0';
  int now = minutes_now(t);
  switch (type) {
    case W_EMPTY: return;
    case W_BATTERY:
      snprintf(out, out_sz, "%d%%", s_battery_level);
      return;
    case W_DATE:
      strftime(out, out_sz, "%d %b", t);
      return;
    case W_DAY:
      strftime(out, out_sz, "%a", t);
      return;
    case W_DAY_DATE:
      strftime(out, out_sz, "%a %d", t);
      return;
    case W_DIGITAL_12: {
      int h = t->tm_hour % 12; if (h == 0) h = 12;
      snprintf(out, out_sz, "%d:%02d", h, t->tm_min);
      return;
    }
    case W_DIGITAL_24:
      snprintf(out, out_sz, "%02d:%02d", t->tm_hour, t->tm_min);
      return;
    case W_NEXT_EVENT: {
      Event *e = find_next_event(time(NULL));
      if (e) snprintf(out, out_sz, "%s", e->title[0] ? e->title : "Event");
      else snprintf(out, out_sz, "No events");
      return;
    }
    case W_TIME_TO_NEXT: {
      time_t now_t = time(NULL);
      Event *e = find_next_event(now_t);
      if (!e) { snprintf(out, out_sz, "--"); return; }
      char d[12];
      if (e->start <= now_t) {
        format_duration((int)((e->end - now_t + 59) / 60), d, sizeof(d));
        snprintf(out, out_sz, "%s left", d);
      } else {
        format_duration((int)((e->start - now_t + 59) / 60), d, sizeof(d));
        snprintf(out, out_sz, "in %s", d);
      }
      return;
    }
    case W_STEPS: {
#if defined(PBL_HEALTH)
      HealthServiceAccessibilityMask mask =
          health_service_metric_accessible(HealthMetricStepCount, time_start_of_today(), time(NULL));
      if (!(mask & HealthServiceAccessibilityMaskAvailable)) { snprintf(out, out_sz, "--"); return; }
      int steps = (int)health_service_sum_today(HealthMetricStepCount);
      if (steps < 10000) snprintf(out, out_sz, "%d", steps);
      else snprintf(out, out_sz, "%d.%dk", steps / 1000, (steps % 1000) / 100);
#else
      snprintf(out, out_sz, "--");
#endif
      return;
    }
    case W_NEXT_SUN: {
      int sr = s_sunrise;
      int ss = s_sunset;
      // The icon shows whether it's sunrise or sunset.
      format_time_hm(next_sun_is_rise(now) ? sr : ss, clock_is_24h_style(), out, out_sz);
      return;
    }
    default: return;
  }
}

// ---- Widget icons ----
// Small line icons drawn with primitives, ICON_W px wide, vertically centred on cy.
#define ICON_W 12
#define ICON_GAP 3

static void icon_calendar(GContext *ctx, int x, int cy, GColor c, bool dot) {
  GRect r = GRect(x + 1, cy - 5, 10, 10);
  graphics_context_set_stroke_color(ctx, c);
  graphics_context_set_fill_color(ctx, c);
  graphics_draw_rect(ctx, r);
  graphics_fill_rect(ctx, GRect(r.origin.x, r.origin.y, 10, 3), 0, GCornerNone);
  graphics_draw_line(ctx, GPoint(x + 3, cy - 7), GPoint(x + 3, cy - 5));
  graphics_draw_line(ctx, GPoint(x + 8, cy - 7), GPoint(x + 8, cy - 5));
  if (dot) graphics_fill_rect(ctx, GRect(x + 6, cy + 1, 3, 2), 0, GCornerNone);
}

static void icon_battery(GContext *ctx, int x, int cy, GColor c) {
  GColor level = c;
#ifdef PBL_COLOR
  if (s_battery_level <= 20) level = GColorRed;
#endif
  graphics_context_set_stroke_color(ctx, c);
  graphics_draw_rect(ctx, GRect(x, cy - 3, 10, 7));
  graphics_context_set_fill_color(ctx, c);
  graphics_fill_rect(ctx, GRect(x + 10, cy - 1, 2, 3), 0, GCornerNone);
  int fill = (6 * clamp_int(s_battery_level, 0, 100) + 50) / 100;
  if (fill < 1) fill = 1;
  graphics_context_set_fill_color(ctx, level);
  graphics_fill_rect(ctx, GRect(x + 2, cy - 1, fill, 3), 0, GCornerNone);
}

static void icon_clock(GContext *ctx, int x, int cy, GColor c) {
  GPoint m = GPoint(x + 6, cy);
  graphics_context_set_stroke_color(ctx, c);
  graphics_draw_circle(ctx, m, 5);
  graphics_draw_line(ctx, m, GPoint(m.x, m.y - 3));
  graphics_draw_line(ctx, m, GPoint(m.x + 2, m.y));
}

static void icon_hourglass(GContext *ctx, int x, int cy, GColor c) {
  graphics_context_set_stroke_color(ctx, c);
  graphics_draw_line(ctx, GPoint(x + 2, cy - 5), GPoint(x + 10, cy - 5));
  graphics_draw_line(ctx, GPoint(x + 2, cy + 5), GPoint(x + 10, cy + 5));
  graphics_draw_line(ctx, GPoint(x + 3, cy - 5), GPoint(x + 9, cy + 5));
  graphics_draw_line(ctx, GPoint(x + 9, cy - 5), GPoint(x + 3, cy + 5));
}

// Two footprints, the right one a step ahead.
static void icon_steps(GContext *ctx, int x, int cy, GColor c) {
  graphics_context_set_fill_color(ctx, c);
  // left foot: sole + heel
  graphics_fill_rect(ctx, GRect(x + 1, cy - 3, 4, 5), 2, GCornersAll);
  graphics_fill_rect(ctx, GRect(x + 2, cy + 3, 3, 2), 1, GCornersAll);
  // right foot, higher
  graphics_fill_rect(ctx, GRect(x + 7, cy - 6, 4, 5), 2, GCornersAll);
  graphics_fill_rect(ctx, GRect(x + 7, cy, 3, 2), 1, GCornersAll);
}

// Half sun on the horizon with an arrow: up for sunrise, down for sunset.
static void icon_sun(GContext *ctx, int x, int cy, GColor c, bool rise) {
#ifdef PBL_COLOR
  GColor sun = GColorChromeYellow;
#else
  GColor sun = c;
#endif
  GPoint m = GPoint(x + 6, cy + 3);
  graphics_context_set_fill_color(ctx, sun);
  graphics_fill_radial(ctx, GRect(m.x - 4, m.y - 4, 9, 9), GOvalScaleModeFitCircle, 4,
                       -TRIG_MAX_ANGLE / 4, TRIG_MAX_ANGLE / 4);
  graphics_context_set_stroke_color(ctx, c);
  graphics_draw_line(ctx, GPoint(x, m.y + 1), GPoint(x + 12, m.y + 1));
  // Solid triangle above the sun, 3 rows: point up for sunrise, down for sunset.
  for (int i = 0; i < 3; i++) {
    int y = rise ? cy - 6 + i : cy - 4 - i;
    graphics_draw_line(ctx, GPoint(m.x - i, y), GPoint(m.x + i, y));
  }
}

static bool widget_has_icon(int type) {
  return type != W_EMPTY;
}

static void draw_widget_icon(GContext *ctx, int type, int x, int cy, GColor c) {
  switch (type) {
    case W_BATTERY: icon_battery(ctx, x, cy, c); break;
    case W_DATE: case W_DAY: case W_DAY_DATE: icon_calendar(ctx, x, cy, c, false); break;
    case W_DIGITAL_12: case W_DIGITAL_24: icon_clock(ctx, x, cy, c); break;
    case W_NEXT_EVENT: icon_calendar(ctx, x, cy, c, true); break;
    case W_TIME_TO_NEXT: icon_hourglass(ctx, x, cy, c); break;
    case W_STEPS: icon_steps(ctx, x, cy, c); break;
    case W_NEXT_SUN: {
      time_t now = time(NULL);
      struct tm *lt = localtime(&now);
      icon_sun(ctx, x, cy, c, next_sun_is_rise(lt ? minutes_now(lt) : 0));
      break;
    }
    default: break;
  }
}

static GSize text_size(const char *text, GFont font) {
  return graphics_text_layout_get_content_size(text, font, GRect(0, 0, 200, 22),
                                               GTextOverflowModeWordWrap, GTextAlignmentLeft);
}

// Gothic 18 when the text fits on one line in `width`, otherwise Gothic 14.
static GFont fit_font(const char *text, int width) {
  GFont big = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  return (text_size(text, big).w <= width) ? big : fonts_get_system_font(FONT_KEY_GOTHIC_14);
}

static void draw_text_shadowed(GContext *ctx, const char *text, GFont font, GRect box, GTextAlignment align) {
  if (!s_theme.light) { // shadow for legibility over the timeline
    graphics_context_set_text_color(ctx, GColorBlack);
    GRect shadow = box;
    shadow.origin.y += 1;
    graphics_draw_text(ctx, text, font, shadow, GTextOverflowModeTrailingEllipsis, align, NULL);
  }
  graphics_context_set_text_color(ctx, s_theme.fg);
  graphics_draw_text(ctx, text, font, box, GTextOverflowModeTrailingEllipsis, align, NULL);
}

// Draws icon + text in box. Centred widgets centre the pair; side widgets put the
// icon on the outer side (left widget: left of the text, right widget: right of it).
static void draw_widget(GContext *ctx, GRect box, int type, const char *text, GTextAlignment align) {
  bool icon = widget_has_icon(type);
  int icon_space = icon ? ICON_W + ICON_GAP : 0;
  GFont font = fit_font(text, box.size.w - icon_space);
  bool big = font == fonts_get_system_font(FONT_KEY_GOTHIC_18);
  int text_w = text_size(text, font).w;
  if (text_w > box.size.w - icon_space) text_w = box.size.w - icon_space;
  int icon_cy = box.origin.y + (big ? 12 : 10); // middle of the digits
  int icon_x;
  GRect tbox = box;
  if (align == GTextAlignmentCenter) {
    int left = box.origin.x + (box.size.w - icon_space - text_w) / 2;
    icon_x = left;
    tbox = GRect(left + icon_space, box.origin.y, text_w + 2, box.size.h);
    align = GTextAlignmentLeft;
  } else if (align == GTextAlignmentLeft) {
    icon_x = box.origin.x;
    tbox.origin.x += icon_space;
    tbox.size.w -= icon_space;
  } else {
    icon_x = box.origin.x + box.size.w - ICON_W;
    tbox.size.w -= icon_space;
  }
  if (icon) draw_widget_icon(ctx, type, icon_x, icon_cy, s_theme.fg_dim);
  draw_text_shadowed(ctx, text, font, tbox, align);
}

static void draw_widgets(GContext *ctx, GRect bounds, struct tm *t) {
  // slots: 0 top,1 mid-above-center,2 left,3 right,4 bottom
  int w = bounds.size.w;
  int h = bounds.size.h;
  int cx = w / 2;
  int cy = h / 2;

  // Widgets sit well inside the timeline and markers, so they read as part of
  // the dial rather than the edge. Measured from the centre (emery is taller
  // than wide, so the screen edge is the wrong reference).
  int inner_r = (w < h ? w : h) / 2 - ring_footprint();
  // With numerals, widgets move further in so they never cover one.
  bool nums = shows_numerals();
  int clear_v = nums ? NUMERAL_CLEAR_V : 16;
  int clear_h = nums ? NUMERAL_CLEAR_H : PBL_IF_ROUND_ELSE(16, 12);
  int top_y = cy - inner_r + clear_v - (nums ? 4 : 0); // clear of the 12 o'clock marker
  int bottom_y = cy + inner_r - clear_v - 22;          // clear of the 6 o'clock marker
  int mid_y = cy - 44;
  if (mid_y < top_y + 20) mid_y = top_y + 20; // below the top widget
  int side_y = cy - 11;
  int outer_edge = cx - inner_r + clear_h;     // clear of the 3/9 markers
  int hub_clear = 8; // keep text out from under the centre cap

  GRect boxes[5];
  GTextAlignment aligns[5];
  boxes[0] = GRect(cx - 50, top_y, 100, 22);       aligns[0] = GTextAlignmentCenter; // top
  boxes[1] = GRect(cx - 50, mid_y, 100, 22);       aligns[1] = GTextAlignmentCenter; // mid
  boxes[2] = GRect(outer_edge, side_y, cx - hub_clear - outer_edge, 22); aligns[2] = GTextAlignmentLeft;   // left
  boxes[3] = GRect(cx + hub_clear, side_y, w - outer_edge - (cx + hub_clear), 22); aligns[3] = GTextAlignmentRight; // right
  boxes[4] = GRect(cx - 50, bottom_y, 100, 22);    aligns[4] = GTextAlignmentCenter; // bottom

  for (int i = 0; i < 5; i++) {
    int type = s_settings.slot[i];
    if (type == W_EMPTY) continue;
    char buf[24];
    get_widget_text(type, t, buf, sizeof(buf));
    if (buf[0]) draw_widget(ctx, boxes[i], type, buf, aligns[i]);
  }

  // small bluetooth indicator (subtle, no widget slot) - top center dot only when disconnected
  if (!s_bt_connected) {
    graphics_context_set_fill_color(ctx, GColorDarkCandyAppleRed);
    graphics_fill_circle(ctx, GPoint(cx, top_y - 4), 2);
  }
}

// ---------------- Main draw ----------------
static void canvas_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  GPoint center = grect_center_point(&bounds);

  time_t temp = time(NULL);
  // Copy: localtime() returns a shared struct.
  struct tm *lt = localtime(&temp);
  if (!lt) return;
  struct tm now_tm = *lt;
  struct tm *t = &now_tm;
  int now_min = minutes_now(t);
  theme_update(now_min);

  graphics_context_set_fill_color(ctx, s_theme.bg);
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_stroke_width(ctx, 1);

  draw_sun_strip(ctx, bounds, center, now_min);
  draw_event_strip(ctx, bounds, center, now_min);
  draw_markers(ctx, bounds, center, t->tm_hour % 12);
  draw_widgets(ctx, bounds, t);
  draw_hands(ctx, bounds, center, t);
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  if (s_canvas_layer) layer_mark_dirty(s_canvas_layer);

  // Refresh weather/sun every 60 minutes (battery friendly) and on day change
  if (tick_time->tm_min == 0 || !s_has_weather) {
    DictionaryIterator *iter;
    AppMessageResult result = app_message_outbox_begin(&iter);
    if (result == APP_MSG_OK) {
      dict_write_uint8(iter, MESSAGE_KEY_REQUEST_WEATHER, 1);
      app_message_outbox_send();
    }
  }
}

static void battery_callback(BatteryChargeState state) {
  s_battery_level = state.charge_percent;
  if (s_canvas_layer) layer_mark_dirty(s_canvas_layer);
}

static void bt_callback(bool connected) {
  s_bt_connected = connected;
  if (s_canvas_layer) layer_mark_dirty(s_canvas_layer);
}

// ---------------- Messaging ----------------
static int tuple_int(Tuple *t) {
  if (!t) return 0;
  if (t->type == TUPLE_CSTRING) return atoi(t->value->cstring);
  if (t->type == TUPLE_INT) return (int)t->value->int32;
  if (t->type == TUPLE_UINT) return (int)t->value->uint32;
  return (int)t->value->int32;
}

static void inbox_received_callback(DictionaryIterator *iter, void *context) {
  bool config_changed = false;

  Tuple *t_hand = dict_find(iter, MESSAGE_KEY_CFG_HAND_STYLE);
  if (t_hand) { s_settings.hand_style = tuple_int(t_hand); config_changed = true; }
  Tuple *t_marker = dict_find(iter, MESSAGE_KEY_CFG_MARKER_STYLE);
  if (t_marker) { s_settings.marker_style = tuple_int(t_marker); config_changed = true; }
  Tuple *t_thick = dict_find(iter, MESSAGE_KEY_CFG_RING_THICKNESS);
  if (t_thick) { s_settings.ring_thickness = tuple_int(t_thick); config_changed = true; }
  Tuple *t_timeline = dict_find(iter, MESSAGE_KEY_CFG_TIMELINE_HOURS);
  if (t_timeline) { s_settings.timeline_hours = tuple_int(t_timeline); config_changed = true; }
  Tuple *t_rain_style = dict_find(iter, MESSAGE_KEY_CFG_RAIN_STYLE);
  if (t_rain_style) { s_settings.rain_style = tuple_int(t_rain_style); config_changed = true; }
  Tuple *t_theme = dict_find(iter, MESSAGE_KEY_CFG_THEME);
  if (t_theme) { s_settings.theme = tuple_int(t_theme); config_changed = true; }

  Tuple *t_top = dict_find(iter, MESSAGE_KEY_CFG_SLOT_TOP);
  if (t_top) { s_settings.slot[0] = tuple_int(t_top); config_changed = true; }
  Tuple *t_mid = dict_find(iter, MESSAGE_KEY_CFG_SLOT_MID);
  if (t_mid) { s_settings.slot[1] = tuple_int(t_mid); config_changed = true; }
  Tuple *t_left = dict_find(iter, MESSAGE_KEY_CFG_SLOT_LEFT);
  if (t_left) { s_settings.slot[2] = tuple_int(t_left); config_changed = true; }
  Tuple *t_right = dict_find(iter, MESSAGE_KEY_CFG_SLOT_RIGHT);
  if (t_right) { s_settings.slot[3] = tuple_int(t_right); config_changed = true; }
  Tuple *t_bottom = dict_find(iter, MESSAGE_KEY_CFG_SLOT_BOTTOM);
  if (t_bottom) { s_settings.slot[4] = tuple_int(t_bottom); config_changed = true; }

  Tuple *t_events = dict_find(iter, MESSAGE_KEY_CALENDAR_EVENTS);
  if (t_events && t_events->type == TUPLE_CSTRING) {
    char buf[PERSIST_STRING_MAX_LENGTH];
    strncpy(buf, t_events->value->cstring, sizeof(buf)-1);
    buf[sizeof(buf)-1] = '\0';
    persist_write_string(PKEY_CAL_EVENTS, buf);
    parse_events_string(buf);
  }

  Tuple *t_sunrise = dict_find(iter, MESSAGE_KEY_SUNRISE);
  Tuple *t_sunset = dict_find(iter, MESSAGE_KEY_SUNSET);
  if (t_sunrise) {
    s_sunrise = (int)t_sunrise->value->int32;
    persist_write_int(PKEY_SUNRISE, s_sunrise);
    s_has_weather = true;
  }
  if (t_sunset) {
    s_sunset = (int)t_sunset->value->int32;
    persist_write_int(PKEY_SUNSET, s_sunset);
    s_has_weather = true;
  }
  Tuple *t_rain = dict_find(iter, MESSAGE_KEY_RAIN_SLOTS);
  if (t_rain) {
    strncpy(s_rain_slots, t_rain->value->cstring, sizeof(s_rain_slots)-1);
    s_rain_slots[sizeof(s_rain_slots)-1] = '\0';
    persist_write_string(PKEY_RAIN, s_rain_slots);
  }

  if (config_changed) {
    s_settings.ring_thickness = clamp_int(s_settings.ring_thickness, 6, 18);
    if (s_settings.timeline_hours != 24) s_settings.timeline_hours = 12;
    s_settings.rain_style = clamp_int(s_settings.rain_style, RAIN_FILL, RAIN_STRIPES);
    s_settings.theme = clamp_int(s_settings.theme, THEME_AUTO, THEME_NIGHT);
    settings_save();
  }

  if (s_canvas_layer) layer_mark_dirty(s_canvas_layer);
}

static void inbox_dropped_callback(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_WARNING, "Inbox dropped: %d", (int)reason);
}

// ---------------- Window lifecycle ----------------
static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  s_canvas_layer = layer_create(bounds);
  layer_set_update_proc(s_canvas_layer, canvas_update_proc);
  layer_add_child(root, s_canvas_layer);
}

static void window_unload(Window *window) {
  layer_destroy(s_canvas_layer);
  s_canvas_layer = NULL;
}

static void init(void) {
  settings_load();
  // default rain slots empty if not set
  if (s_rain_slots[0] == '\0') {
    memset(s_rain_slots, '0', 48);
    s_rain_slots[48] = '\0';
  }

  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers){
    .load = window_load,
    .unload = window_unload
  });
  window_stack_push(s_window, true);

  tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);
  battery_state_service_subscribe(battery_callback);
  battery_callback(battery_state_service_peek());
  connection_service_subscribe((ConnectionHandlers){
    .pebble_app_connection_handler = bt_callback
  });
  s_bt_connected = connection_service_peek_pebble_app_connection();

  app_message_register_inbox_received(inbox_received_callback);
  app_message_register_inbox_dropped(inbox_dropped_callback);
  app_message_open(512, 64);

  // Request initial weather/sun data
  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) == APP_MSG_OK) {
    dict_write_uint8(iter, MESSAGE_KEY_REQUEST_WEATHER, 1);
    app_message_outbox_send();
  }
}

static void deinit(void) {
  tick_timer_service_unsubscribe();
  battery_state_service_unsubscribe();
  connection_service_unsubscribe();
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
