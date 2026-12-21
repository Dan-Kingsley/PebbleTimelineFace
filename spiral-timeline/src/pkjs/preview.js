// Live preview of the watchface for the settings page. This is page script, not
// PebbleKit JS: it is exported as text and inlined into the config page's HTML
// (see buildConfigUrl in index.js). It mirrors the drawing in src/c/main.c, so
// keep the two in step. No backticks or dollar-brace sequences in here.
module.exports = String.raw`
var PV = (function () {
  var RING_STEP = 10, RING_GAP = 2, LAP_GAP = 2, RING_MARGIN = 2, RING_END_PCT = 15;
  var C = {
    chrome: '#FFAA00', rainDay: '#00AAFF', rainNight: '#0055AA', red: '#AA0000',
    lowBatt: '#FF0000'
  };
  var EVENT_DARK = ['#00AAFF', '#AAFFAA', '#FFAA55', '#FF55FF', '#FFFF00', '#AAAAFF'];
  var EVENT_LIGHT = ['#0055AA', '#00AA00', '#FF5500', '#FF00AA', '#AA5500', '#AA00FF'];
  var DAYS = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'];
  var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];

  function mod(v, n) { return ((v % n) + n) % n; }
  function pad(n) { return (n < 10 ? '0' : '') + n; }
  function utf8(s) { return unescape(encodeURIComponent(s)); }

  // Same colour pick as the watch: hash of the (wire-shortened) title.
  function eventColorIdx(title) {
    var t = title.replace(/[;\s]+/g, ' ').trim();
    var b = utf8(t);
    if (b.length > 15) {
      var n = 15;
      while (n > 0 && (b.charCodeAt(n) & 0xC0) === 0x80) n--;
      b = b.slice(0, n);
    }
    b = utf8(decodeURIComponent(escape(b)).trim());
    var h = 0;
    for (var i = 0; i < b.length; i++) h = (Math.imul(h, 31) + b.charCodeAt(i)) >>> 0;
    return h % 6;
  }

  function draw(canvas, cfg, D) {
    var W = D.w, H = D.h, round = D.round;
    var scale = 2;
    canvas.width = W * scale; canvas.height = H * scale;
    var g = canvas.getContext('2d');
    g.setTransform(scale, 0, 0, scale, 0, 0);

    var now = new Date();
    var nowMin = now.getHours() * 60 + now.getMinutes();
    var thick = Math.min(18, Math.max(6, parseInt(cfg.thickness, 10) || 10));
    var spiral = String(cfg.timeline) === '24';
    var rainStyle = parseInt(cfg.rain, 10) || 0;
    var themeMode = parseInt(cfg.theme, 10) || 0;
    var hand = parseInt(cfg.hand, 10) || 0;
    var marker = parseInt(cfg.marker, 10) || 0;
    var slots = [cfg.slotTop, cfg.slotMid, cfg.slotLeft, cfg.slotRight, cfg.slotBottom].map(function (v) { return parseInt(v, 10) || 0; });
    var sunrise = D.sunrise >= 0 ? D.sunrise : 390, sunset = D.sunset >= 0 ? D.sunset : 1200;
    var rain = D.rain || '';

    function isDay(m) {
      m = mod(m, 1440);
      if (sunrise === sunset) return true;
      return sunrise < sunset ? (m >= sunrise && m < sunset) : (m >= sunrise || m < sunset);
    }
    function isRainy(m) { return rain.charAt(Math.floor(mod(m, 1440) / 30)) === '1'; }

    var light = themeMode === 1 || (themeMode === 0 && isDay(nowMin));
    var T = light
      ? { bg: '#FFFFFF', fg: '#000000', dim: '#555555', faint: '#AAAAAA', track: '#AAAAAA', day: '#FFAA00', night: '#555555', minute: '#0055AA' }
      : { bg: '#000000', fg: '#FFFFFF', dim: '#AAAAAA', faint: '#555555', track: '#555555', day: '#FFFF00', night: '#555555', minute: '#55AAFF' };

    var span = spiral ? 1440 : 720;
    var spiralW = Math.max(3, Math.floor(thick / 2));
    var sunW = spiral ? spiralW : thick, eventW = spiral ? spiralW : thick;
    var pitch = spiralW + LAP_GAP;
    var footprint = spiral ? RING_MARGIN + 4 * pitch + spiralW : RING_MARGIN + sunW + RING_GAP + eventW;
    var minWH = Math.min(W, H), cx = Math.floor(W / 2), cy = Math.floor(H / 2);

    // Background, clipped to the round screen.
    g.fillStyle = '#222'; g.fillRect(0, 0, W, H);
    g.save();
    g.beginPath();
    if (round) g.arc(W / 2, H / 2, W / 2, 0, Math.PI * 2); else g.rect(0, 0, W, H);
    g.clip();
    g.fillStyle = T.bg; g.fillRect(0, 0, W, H);

    function taper(full, ahead) {
      var pct = 100 - Math.floor((100 - RING_END_PCT) * ahead / span);
      return Math.max(1, Math.round(full * pct / 100));
    }
    function stripMid(eventStrip, ahead) {
      var edge = Math.floor(minWH / 2) - RING_MARGIN;
      if (!spiral) return eventStrip ? edge - sunW - RING_GAP - eventW / 2 : edge - sunW / 2;
      var inner = edge - 4 * pitch - spiralW;
      return inner + (eventStrip ? 0 : 2 * pitch) + pitch * ahead / 720 + spiralW / 2;
    }
    function ang(m) { return (m / 720) * Math.PI * 2 - Math.PI / 2; }
    function arcOut(rOut, w, m0, m1, color) {
      if (w < 1) return;
      g.beginPath();
      g.strokeStyle = color; g.lineWidth = w; g.lineCap = 'butt';
      g.arc(cx, cy, rOut - w / 2, ang(m0), ang(m1));
      g.stroke();
    }
    function spanDraw(eventStrip, from, to, full, color) {
      if (to <= from) return;
      for (var d = Math.floor((to - 1) / RING_STEP) * RING_STEP; d + RING_STEP > from; d -= RING_STEP) {
        var s = Math.max(d, from), e = Math.min(d + RING_STEP, to);
        var mid = (s + e) / 2, w = taper(full, mid);
        arcOut(stripMid(eventStrip, mid) + w / 2, w, nowMin + s, nowMin + Math.min(e + 0.6, span), color);
      }
    }

    // Sun strip.
    var d, mid;
    for (d = span - RING_STEP; d >= 0; d -= RING_STEP) {
      mid = nowMin + d + RING_STEP / 2;
      var day = isDay(mid);
      var c = day ? T.day : T.night;
      if (rainStyle === 0 && isRainy(mid)) c = day ? C.rainDay : C.rainNight;
      spanDraw(false, d, d + RING_STEP, sunW, c);
    }
    if (rainStyle !== 0) {
      for (d = span - RING_STEP; d >= 0; d -= RING_STEP) {
        if (!isRainy(nowMin + d + RING_STEP / 2)) continue;
        var m2 = d + RING_STEP / 2;
        var rc = isDay(nowMin + m2) ? C.rainDay : C.rainNight;
        var w = taper(sunW, m2), rOut = stripMid(false, m2) + w / 2;
        var s0 = nowMin + d, e0 = nowMin + d + RING_STEP + (d + RING_STEP < span ? 0.6 : 0);
        if (rainStyle === 1) {
          var b = w >= 9 ? 3 : (w >= 5 ? 2 : 1);
          if (w <= 2 * b) arcOut(rOut, w, s0, e0, rc);
          else { arcOut(rOut, b, s0, e0, rc); arcOut(rOut - w + b, b, s0, e0, rc); }
        } else if (rainStyle === 2) {
          var lw = Math.floor(w / 3) < 2 ? Math.min(w, 2) : Math.floor(w / 3);
          arcOut(rOut - (w - lw) / 2, lw, s0, e0, rc);
        } else {
          for (var m = s0; m < nowMin + d + RING_STEP; m++) {
            if (m % 7) continue;
            arcOut(rOut, w, m, Math.min(m + 3, nowMin + span), rc);
          }
        }
      }
    }

    // Event strip.
    var nowMs = now.getTime();
    var evs = (D.events || []).map(function (ev) {
      return {
        s: Math.max(0, Math.min(span, Math.floor((ev.s - nowMs) / 60000))),
        e: Math.max(0, Math.min(span, Math.floor((ev.e - nowMs) / 60000))),
        c: (light ? EVENT_LIGHT : EVENT_DARK)[eventColorIdx(ev.t || '')]
      };
    });
    for (d = span - RING_STEP; d >= 0; d -= RING_STEP) {
      mid = d + RING_STEP / 2;
      var covered = evs.some(function (ev) { return mid >= ev.s && mid < ev.e; });
      if (!covered) spanDraw(true, d, d + RING_STEP, Math.ceil(eventW / 2), T.track);
    }
    evs.forEach(function (ev) {
      var s = ev.s, e = ev.e;
      if (e <= s) return;
      if (e - s > 4 && e < span) e -= 2;
      spanDraw(true, s, e, eventW, ev.c);
    });

    function polar(a, r) { return [cx + Math.sin(a) * r, cy - Math.cos(a) * r]; }
    function line(p1, p2, w, color, capRound) {
      g.beginPath(); g.strokeStyle = color; g.lineWidth = w; g.lineCap = capRound ? 'round' : 'butt';
      g.moveTo(p1[0], p1[1]); g.lineTo(p2[0], p2[1]); g.stroke();
    }
    function dot(p, r, color) { g.beginPath(); g.fillStyle = color; g.arc(p[0], p[1], r, 0, Math.PI * 2); g.fill(); }
    function text(str, x, y, size, color, align, bold) {
      g.font = (bold ? 'bold ' : '') + size + 'px sans-serif';
      g.fillStyle = color; g.textAlign = align || 'center'; g.textBaseline = 'middle';
      g.fillText(str, x, y);
    }

    // Markers.
    var mr = Math.floor(minWH / 2) - footprint - 4;
    if (mr < 40) mr = Math.floor(minWH / 2) - 30;
    var hour12 = now.getHours() % 12;
    for (var i = 0; i < 12; i++) {
      var a = i * Math.PI / 6, card = i % 3 === 0, num = String(i === 0 ? 12 : i);
      if (marker === 0) dot(polar(a, mr - 4), card ? 3 : 2, card ? T.fg : T.dim);
      else if (marker === 1) line(polar(a, mr - (card ? 8 : 4)), polar(a, mr), card ? 3 : 1, T.fg);
      else if (marker === 2) { if (card) { var p = polar(a, mr - 10); text(num, p[0], p[1], 15, T.fg, 'center', true); } else dot(polar(a, mr - 4), 1, T.dim); }
      else if (marker === 3) { var q = polar(a, mr - 10); text(num, q[0], q[1], card ? 15 : 12, T.fg, 'center', card); }
      else if (marker === 4) { if (card) line(polar(a, mr - 8), polar(a, mr), 2, T.dim); }
      else if (marker === 5) { var f = polar(a, mr - 10); if (i === hour12) text(num, f[0], f[1], 20, T.fg, 'center', true); else dot(f, card ? 2 : 1, T.faint); }
    }

    // Widgets.
    function nextSunIsRise() { return mod(sunrise - nowMin, 1440) <= mod(sunset - nowMin, 1440); }
    function nextEvent() {
      var best = null;
      (D.events || []).forEach(function (ev) {
        if (ev.e <= nowMs || ev.s >= nowMs + 86400000) return;
        if (!best || ev.s < best.s) best = ev;
      });
      return best;
    }
    function dur(mins) { return mins < 60 ? mins + 'm' : Math.floor(mins / 60) + 'h' + pad(mins % 60); }
    function widgetText(type) {
      var ev;
      switch (type) {
        case 1: return (D.battery != null ? D.battery : 80) + '%';
        case 2: return pad(now.getDate()) + ' ' + MONTHS[now.getMonth()];
        case 3: return DAYS[now.getDay()];
        case 4: return DAYS[now.getDay()] + ' ' + pad(now.getDate());
        case 5: return (now.getHours() % 12 || 12) + ':' + pad(now.getMinutes());
        case 6: return pad(now.getHours()) + ':' + pad(now.getMinutes());
        case 7: ev = nextEvent(); return ev ? (ev.t || 'Event') : 'No events';
        case 8:
          ev = nextEvent();
          if (!ev) return '--';
          if (ev.s <= nowMs) return dur(Math.ceil((ev.e - nowMs) / 60000)) + ' left';
          return 'in ' + dur(Math.ceil((ev.s - nowMs) / 60000));
        case 10: return String(D.steps != null ? D.steps : 6543);
        case 9: var t = nextSunIsRise() ? sunrise : sunset; return pad(Math.floor(t / 60)) + ':' + pad(t % 60);
      }
      return '';
    }
    function icon(type, x, y, col) {
      g.save(); g.strokeStyle = col; g.fillStyle = col; g.lineWidth = 1;
      if (type === 1) {
        g.strokeRect(x + 0.5, y - 3.5, 10, 7); g.fillRect(x + 10, y - 1, 2, 3);
        var lvl = D.battery != null ? D.battery : 80;
        g.fillStyle = lvl <= 20 ? C.lowBatt : col; g.fillRect(x + 2, y - 1, Math.max(1, Math.round(6 * lvl / 100)), 3);
      } else if (type >= 2 && type <= 4 || type === 7) {
        g.strokeRect(x + 1.5, y - 4.5, 9, 9); g.fillRect(x + 1, y - 5, 10, 3);
        g.fillRect(x + 3, y - 7, 1, 2); g.fillRect(x + 8, y - 7, 1, 2);
        if (type === 7) g.fillRect(x + 6, y + 1, 3, 2);
      } else if (type === 5 || type === 6) {
        g.beginPath(); g.arc(x + 6, y, 5, 0, Math.PI * 2); g.stroke();
        g.beginPath(); g.moveTo(x + 6, y - 3); g.lineTo(x + 6, y); g.lineTo(x + 8, y); g.stroke();
      } else if (type === 8) {
        g.beginPath(); g.moveTo(x + 2, y - 5); g.lineTo(x + 10, y - 5); g.lineTo(x + 3, y + 5); g.lineTo(x + 10, y + 5); g.lineTo(x + 2, y - 5); g.stroke();
      } else if (type === 10) {
        g.fillRect(x + 1, y - 3, 4, 5); g.fillRect(x + 2, y + 3, 3, 2);
        g.fillRect(x + 7, y - 6, 4, 5); g.fillRect(x + 7, y, 3, 2);
      } else if (type === 9) {
        g.fillStyle = C.chrome; g.beginPath(); g.arc(x + 6, y + 4, 4, Math.PI, 0); g.fill();
        g.beginPath(); g.moveTo(x, y + 4.5); g.lineTo(x + 12, y + 4.5); g.stroke();
        g.fillStyle = col; g.beginPath();
        if (nextSunIsRise()) { g.moveTo(x + 6, y - 6); g.lineTo(x + 3.5, y - 3); g.lineTo(x + 8.5, y - 3); }
        else { g.moveTo(x + 6, y - 2); g.lineTo(x + 3.5, y - 5); g.lineTo(x + 8.5, y - 5); }
        g.fill();
      }
      g.restore();
    }
    var innerR = Math.floor(minWH / 2) - footprint;
    // With numerals, widgets move further in so they never cover one (see draw_widgets).
    var nums = marker === 2 || marker === 3 || marker === 5;
    var clearV = nums ? 30 : 16, clearH = nums ? 24 : (round ? 16 : 12);
    var topY = cy - innerR + clearV - (nums ? 4 : 0), bottomY = cy + innerR - clearV - 22;
    var midY = Math.max(cy - 44, topY + 20), sideY = cy - 11;
    var outerEdge = cx - innerR + clearH, hub = 8;
    var boxes = [
      [cx - 50, topY, 100, 'c'], [cx - 50, midY, 100, 'c'],
      [outerEdge, sideY, cx - hub - outerEdge, 'l'], [cx + hub, sideY, W - outerEdge - (cx + hub), 'r'],
      [cx - 50, bottomY, 100, 'c']
    ];
    for (i = 0; i < 5; i++) {
      var type = slots[i];
      if (!type) continue;
      var str = widgetText(type), bx = boxes[i];
      var avail = bx[2] - 15;
      var size = 14;
      g.font = size + 'px sans-serif';
      if (g.measureText(str).width > avail) { size = 11; g.font = size + 'px sans-serif'; }
      while (str.length > 1 && g.measureText(str).width > avail) str = str.slice(0, -2) + '…';
      var tw = g.measureText(str).width, ty = bx[1] + (size === 14 ? 12 : 10);
      var ix, tx, al;
      if (bx[3] === 'c') { ix = bx[0] + (bx[2] - 15 - tw) / 2; tx = ix + 15; al = 'left'; }
      else if (bx[3] === 'l') { ix = bx[0]; tx = bx[0] + 15; al = 'left'; }
      else { ix = bx[0] + bx[2] - 12; tx = bx[0] + bx[2] - 15; al = 'right'; }
      icon(type, Math.round(ix), Math.round(ty), T.dim);
      text(str, tx, ty, size, T.fg, al);
    }

    // Hands.
    var hr = Math.floor(minWH / 2) - footprint - 8;
    if (hr < 35) hr = Math.floor(minWH / 2) - 34;
    var minA = now.getMinutes() / 60 * Math.PI * 2;
    var hourA = (hour12 * 60 + now.getMinutes()) / 720 * Math.PI * 2;
    function drawHand(a, len, tail, w, col) {
      var tip = polar(a, len), back = polar(a + Math.PI, tail);
      if (hand === 0) line(back, tip, 1, col);
      else if (hand === 2) { line(back, polar(a, len - w), w, col); dot(polar(a, len - w / 2), w / 2 + 1, col); }
      else if (hand === 3) {
        line(back, polar(a, len - 8), w, col);
        var l = polar(a - Math.PI / 12, len - 10), r = polar(a + Math.PI / 12, len - 10);
        g.beginPath(); g.fillStyle = col; g.moveTo(tip[0], tip[1]); g.lineTo(l[0], l[1]); g.lineTo(r[0], r[1]); g.fill();
      } else if (hand === 4) {
        var hw = Math.max(2, w), pl = polar(a - Math.PI / 2, hw), pr = polar(a + Math.PI / 2, hw);
        g.beginPath(); g.fillStyle = col; g.strokeStyle = T.bg; g.lineWidth = 1;
        g.moveTo(tip[0], tip[1]); g.lineTo(pr[0], pr[1]); g.lineTo(back[0], back[1]); g.lineTo(pl[0], pl[1]); g.closePath();
        g.fill(); g.stroke();
      } else if (hand === 5) { line(back, polar(a, len - 6), w, col); var bd = polar(a, len - 6); dot(bd, w + 1, col); dot(bd, 1, T.bg); }
      else line(back, tip, w, col);
    }
    drawHand(hourA, Math.floor(hr * 65 / 100), 10, 5, T.fg);
    drawHand(minA, hr - 6, 12, 3, T.minute);
    dot([cx, cy], 4, T.fg);
    dot([cx, cy], 2, C.red);
    g.restore();
  }
  return { draw: draw };
})();
`;
