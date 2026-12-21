# Spiral Timeline

An analog Pebble watchface with a timeline of what's ahead drawn around the
dial, starting under the hour hand and running clockwise. It has two strips:

- **Sun strip (outer):** yellow for daylight, grey for night. Weather, sunrise
  and sunset come from PebbleKit JS. "Rain" in settings picks how forecast rain
  shows: **Fill** (the strip turns blue, the default), **Border** (blue edges),
  **Centre line** (a blue line along the middle) or **Stripes** (blue bars across).
- **Event strip (inner):** events from your phone's calendars, on a thin grey
  track.

"Timeline" in settings picks how far ahead it shows:

- **Next 12 hours (rings), the default:** the strips are two concentric rings,
  once round the dial.
- **Next 24 hours (spiral):** two spirals winding outward, one after the other.
  The event spiral starts on the inside under the hour hand and does two laps;
  the sun spiral carries on from where it ends for two more laps, outermost.

Either way the strips are full width at now and taper to a sliver at the far
end, so the thick start sits right where the hour hand points. "Ring width" sets
how thick they are (default 10px: each ring is 10px; in the spiral each strip is
half that, as it has four laps to fit).

"Face" picks the look: **Automatic** (light between sunrise and sunset, dark
otherwise, the default), **Always light** or **Always dark**.

The settings page shows a live preview of the face at the top, drawn with your
latest weather and calendar, that updates as you change options.

The five widget slots (top, middle, left, right, bottom) each show a small icon
beside the text: battery, calendar, clock, next event, time to next event, or
sunrise/sunset (the arrow points up for sunrise, down for sunset).

Pebble apps can't read the calendar directly, so the face uses the Pebble mobile
app's built-in `calendar/event` [plugin source](https://developer.repebble.com/guides/plugins/preview/):

- Needs Pebble app 2.0 or later and the **Calendar** permission (asked on install).
- Which calendars are included is set in the Pebble app's calendar settings.
- All-day events are skipped; the next 8 timed events are kept on the watch, so
  they still show when the phone is out of range.
- The "Next event" and "Time to next event" widgets use the same data.

## Screenshots

| | Emery (Pebble Time 2) | Gabbro (Pebble Round 2) |
|---|---|---|
| Day (10:10, light face) | ![Spiral Timeline on Emery, daytime](spiral-timeline/screenshots/screenshot_emery.png) | ![Spiral Timeline on Gabbro, daytime](spiral-timeline/screenshots/screenshot_gabbro.png) |
| Night (22:10, dark face) | ![Spiral Timeline on Emery, night](spiral-timeline/screenshots/screenshot_emery_night.png) | ![Spiral Timeline on Gabbro, night](spiral-timeline/screenshots/screenshot_gabbro_night.png) |
| 24h spiral (10:10) | ![Spiral Timeline on Emery, 24h spiral](spiral-timeline/screenshots/screenshot_emery_spiral.png) | ![Spiral Timeline on Gabbro, 24h spiral](spiral-timeline/screenshots/screenshot_gabbro_spiral.png) |

Captured in the SDK 4.44 QEMU emulator with live weather data and a sample
calendar (standup, design review, lunch, gym, dinner).

## Build

Requires the [Pebble SDK](https://developer.repebble.com/sdk/) (`uv tool install pebble-tool`, then `pebble sdk install latest`).

```bash
cd spiral-timeline
pebble build                       # -> build/spiral-timeline.pbw
pebble install --emulator emery    # or --emulator gabbro
```

To refresh the screenshots:

```bash
pebble emu-set-time --emulator emery 10:09:57   # redraws on the next minute tick
pebble screenshot --no-open --emulator emery screenshots/screenshot_emery.png
```

Pushes to `main` build a `.pbw` and publish it as a GitHub release (see
`.github/workflows/build-release.yml`).
