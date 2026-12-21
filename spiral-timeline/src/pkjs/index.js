// ---- AppMessage queue: the watch takes one message at a time ----
var sendQueue = [];
var sending = false;

function sendMessage(dict, label) {
  sendQueue.push({ dict: dict, label: label, tries: 0 });
  pumpQueue();
}

function pumpQueue() {
  if (sending || sendQueue.length === 0) return;
  sending = true;
  var item = sendQueue[0];
  Pebble.sendAppMessage(item.dict,
    function() {
      console.log(item.label + ' sent');
      sendQueue.shift();
      sending = false;
      pumpQueue();
    },
    function() {
      item.tries++;
      sending = false;
      if (item.tries >= 3) {
        console.log(item.label + ' send failed');
        sendQueue.shift();
        pumpQueue();
      } else {
        setTimeout(pumpQueue, 1000 * item.tries);
      }
    }
  );
}

var xhrRequest = function (url, type, callback) {
  var xhr = new XMLHttpRequest();
  xhr.onload = function () { callback(null, this.responseText); };
  xhr.onerror = function () { callback('xhr error'); };
  xhr.open(type, url);
  xhr.send();
};

function toLocalMinutes(isoString) {
  if (!isoString || isoString.length < 16) return -1;
  var parts = isoString.split('T')[1].split(':');
  return parseInt(parts[0], 10) * 60 + parseInt(parts[1], 10);
}

function buildRainSlots(hourlyPrecip, hourlyProb) {
  var slots = '';
  for (var h = 0; h < 24; h++) {
    var precip = (hourlyPrecip && hourlyPrecip[h] != null) ? hourlyPrecip[h] : 0;
    var prob = (hourlyProb && hourlyProb[h] != null) ? hourlyProb[h] : 0;
    var rainy = (precip >= 0.2 || prob >= 40) ? '1' : '0';
    slots += rainy + rainy;
  }
  while (slots.length < 48) slots += '0';
  return slots.slice(0, 48);
}

function locationSuccess(pos) {
  var lat = pos.coords.latitude;
  var lon = pos.coords.longitude;
  var url = 'https://api.open-meteo.com/v1/forecast?latitude=' + lat +
      '&longitude=' + lon +
      '&daily=sunrise,sunset&hourly=precipitation,precipitation_probability&current=temperature_2m,weather_code' +
      '&timezone=auto&forecast_days=1';

  xhrRequest(url, 'GET', function(err, responseText) {
    if (err || !responseText) {
      console.log('Weather fetch failed: ' + err);
      return;
    }
    try {
      var json = JSON.parse(responseText);
      var sunrise = -1;
      var sunset = -1;
      if (json.daily && json.daily.sunrise && json.daily.sunrise[0]) {
        sunrise = toLocalMinutes(json.daily.sunrise[0]);
      }
      if (json.daily && json.daily.sunset && json.daily.sunset[0]) {
        sunset = toLocalMinutes(json.daily.sunset[0]);
      }
      var rainSlots = '000000000000000000000000000000000000000000000000';
      if (json.hourly) {
        var precip = (json.hourly.precipitation || []).slice(0, 24);
        var prob = (json.hourly.precipitation_probability || []).slice(0, 24);
        rainSlots = buildRainSlots(precip, prob);
      }
      var temp = 0;
      var cond = 0;
      if (json.current) {
        temp = Math.round(json.current.temperature_2m || 0);
        cond = json.current.weather_code || 0;
      }
      var dictionary = {
        'SUNRISE': sunrise,
        'SUNSET': sunset,
        'RAIN_SLOTS': rainSlots,
        'TEMPERATURE': temp,
        'CONDITIONS': cond
      };
      try {
        localStorage.setItem('lastWeather', JSON.stringify({ sunrise: sunrise, sunset: sunset, rain: rainSlots }));
      } catch (e) {}
      console.log('Sun ' + sunrise + '-' + sunset + ' rain=' + rainSlots);
      sendMessage(dictionary, 'Weather');
    } catch (ex) {
      console.log('Parse error: ' + ex);
    }
  });
}

function locationError(err) {
  console.log('Location error: ' + err);
}

function getWeather() {
  navigator.geolocation.getCurrentPosition(
    locationSuccess,
    locationError,
    { timeout: 15000, maximumAge: 600000 }
  );
}

// ---- Minimal config page (no Clay dependency, works on all platforms) ----
function getStoredConfig() {
  var raw = localStorage.getItem('spiralConfig');
  if (!raw) {
    return {
      hand: '1', marker: '5', thickness: 10, timeline: '12', rain: '0', theme: '0',
      slotTop: '4', slotMid: '0', slotLeft: '1', slotRight: '8', slotBottom: '5'
    };
  }
  try { return JSON.parse(raw); } catch(e) { return {}; }
}

function encodeConfigToQuery(cfg) {
  var parts = [];
  for (var k in cfg) {
    if (cfg.hasOwnProperty(k)) parts.push(encodeURIComponent(k) + '=' + encodeURIComponent(cfg[k]));
  }
  return parts.join('&');
}

var PREVIEW_SRC = require('./preview');

// Screen shape and the latest weather/calendar data, for the settings preview.
function previewData() {
  var platform = 'gabbro';
  try {
    var info = Pebble.getActiveWatchInfo && Pebble.getActiveWatchInfo();
    if (info && info.platform) platform = info.platform;
  } catch (e) {}
  var screens = {
    emery: { w: 200, h: 228, round: false }, gabbro: { w: 260, h: 260, round: true },
    chalk: { w: 180, h: 180, round: true }
  };
  var d = screens[platform] || { w: 144, h: 168, round: false };
  var weather = {};
  try { weather = JSON.parse(localStorage.getItem('lastWeather')) || {}; } catch (e) {}
  d.sunrise = typeof weather.sunrise === 'number' ? weather.sunrise : -1;
  d.sunset = typeof weather.sunset === 'number' ? weather.sunset : -1;
  d.rain = weather.rain || '';
  d.events = calendarEvents.concat(recentlyEnded).slice(0, 16);
  return d;
}

function buildConfigUrl() {
  var cfg = getStoredConfig();
  var html = '<!DOCTYPE html><html><head><meta charset="utf-8">' +
    '<meta name="viewport" content="width=device-width,initial-scale=1">' +
    '<title>Spiral Timeline</title>' +
    '<style>body{font-family:sans-serif;background:#111;color:#eee;padding:12px;}label{display:block;margin-top:10px;font-size:14px;}select,input{width:100%;padding:8px;margin-top:4px;border-radius:6px;border:1px solid #444;background:#222;color:#eee;}button{margin-top:16px;width:100%;padding:12px;background:#2a8;color:#fff;border:0;border-radius:8px;font-size:16px;}h2{margin:0 0 8px;} .small{font-size:12px;color:#aaa;}' +
    '#pvwrap{text-align:center;position:sticky;top:0;background:#111;padding:6px 0 10px;z-index:1;}#pv{width:min(65vw,260px);border-radius:12px;}#pv.round{border-radius:50%;}</style>' +
    '</head><body><h2>Spiral Timeline</h2>' +
    '<div id="pvwrap"><canvas id="pv"></canvas></div>' +
    '<label>Hand style<select id="hand"><option value="0">Thin</option><option value="1">Thick</option><option value="2">Rounded</option><option value="3">Arrow</option><option value="4">Spiky</option><option value="5">Baton + dot</option></select></label>' +
    '<label>Marker style<select id="marker"><option value="0">Dots</option><option value="1">Batons</option><option value="2">Numerals 3/6/9/12</option><option value="3">Full numerals</option><option value="4">Minimal</option><option value="5">Focus (current hour only)</option></select></label>' +
    '<label>Timeline<select id="timeline"><option value="12">Next 12 hours (rings)</option><option value="24">Next 24 hours (spiral)</option></select></label>' +
    '<label>Rain<select id="rain"><option value="0">Fill (blue)</option><option value="1">Border</option><option value="2">Centre line</option><option value="3">Stripes</option></select></label>' +
    '<label>Face<select id="theme"><option value="0">Automatic (light by day, dark at night)</option><option value="1">Always light</option><option value="2">Always dark</option></select></label>' +
    '<label>Ring width (px)<input id="thickness" type="number" min="6" max="18" value="10"></label>' +
    '<label>Top widget<select id="slotTop"></select></label>' +
    '<label>Middle (above center)<select id="slotMid"></select></label>' +
    '<label>Left widget<select id="slotLeft"></select></label>' +
    '<label>Right widget<select id="slotRight"></select></label>' +
    '<label>Bottom widget<select id="slotBottom"></select></label>' +
    '<p class="small">Events come from your phone\'s calendars (Pebble app 2.0 or later). Choose which calendars in the Pebble app.</p>' +
    '<button id="save">Save</button>' +
    '<script>' +
    'var opts=[["0","Empty"],["1","Battery %"],["2","Date"],["3","Day of week"],["4","Day + date"],["5","Digital 12h"],["6","Digital 24h"],["7","Next event"],["8","Time to next event"],["9","Next sunrise/sunset"],["10","Steps today"]];' +
    'function fill(id){var s=document.getElementById(id);opts.forEach(function(o){var op=document.createElement("option");op.value=o[0];op.textContent=o[1];s.appendChild(op);});}' +
    '["slotTop","slotMid","slotLeft","slotRight","slotBottom"].forEach(fill);' +
    'var cfg=' + JSON.stringify(cfg) + ';' +
    'function setv(id,v){var e=document.getElementById(id); if(e) e.value=String(v);}'+
    'setv("hand",cfg.hand);setv("marker",cfg.marker);setv("thickness",cfg.thickness);setv("timeline",cfg.timeline||"12");setv("rain",cfg.rain||"0");setv("theme",cfg.theme||"0");' +
    'setv("slotTop",cfg.slotTop);setv("slotMid",cfg.slotMid);setv("slotLeft",cfg.slotLeft);setv("slotRight",cfg.slotRight);setv("slotBottom",cfg.slotBottom);' +
    PREVIEW_SRC.replace(/<\/script/gi, '<\\/script') +
    'var PVDATA=' + JSON.stringify(previewData()).replace(/</g, '\\u003c') + ';' +
    'var IDS=["hand","marker","timeline","rain","theme","thickness","slotTop","slotMid","slotLeft","slotRight","slotBottom"];' +
    'function readCfg(){var o={};IDS.forEach(function(id){o[id]=document.getElementById(id).value;});return o;}' +
    'function render(){var c=document.getElementById("pv");if(PVDATA.round)c.className="round";try{PV.draw(c,readCfg(),PVDATA);}catch(e){}}' +
    'IDS.forEach(function(id){var e=document.getElementById(id);e.addEventListener("change",render);e.addEventListener("input",render);});' +
    'render();setInterval(render,30000);' +
    'document.getElementById("save").onclick=function(){' +
    'var out={hand:hand.value,marker:marker.value,thickness:thickness.value,timeline:timeline.value,rain:rain.value,theme:theme.value,slotTop:slotTop.value,slotMid:slotMid.value,slotLeft:slotLeft.value,slotRight:slotRight.value,slotBottom:slotBottom.value};' +
    'location.href="pebblejs://close#"+encodeURIComponent(JSON.stringify(out));' +
    '};' +
    '</script></body></html>';
  return 'data:text/html;charset=utf-8,' + encodeURIComponent(html);
}

Pebble.addEventListener('showConfiguration', function() {
  Pebble.openURL(buildConfigUrl());
});

Pebble.addEventListener('webviewclosed', function(e) {
  if (!e || !e.response || e.response === 'CANCELLED') return;
  var cfg;
  try { cfg = JSON.parse(decodeURIComponent(e.response)); } catch(err) { console.log('config parse err'); return; }
  localStorage.setItem('spiralConfig', JSON.stringify(cfg));
  var dict = {
    'CFG_HAND_STYLE': parseInt(cfg.hand, 10) || 0,
    'CFG_MARKER_STYLE': parseInt(cfg.marker, 10) || 0,
    'CFG_RING_THICKNESS': parseInt(cfg.thickness, 10) || 10,
    'CFG_RAIN_STYLE': parseInt(cfg.rain, 10) || 0,
    'CFG_THEME': parseInt(cfg.theme, 10) || 0,
    'CFG_TIMELINE_HOURS': parseInt(cfg.timeline, 10) === 24 ? 24 : 12,
    'CFG_SLOT_TOP': parseInt(cfg.slotTop, 10) || 0,
    'CFG_SLOT_MID': parseInt(cfg.slotMid, 10) || 0,
    'CFG_SLOT_LEFT': parseInt(cfg.slotLeft, 10) || 0,
    'CFG_SLOT_RIGHT': parseInt(cfg.slotRight, 10) || 0,
    'CFG_SLOT_BOTTOM': parseInt(cfg.slotBottom, 10) || 0
  };
  sendMessage(dict, 'Config');
});

// ---- Calendar: the Pebble app's built-in calendar/event plugin source ----
// Pebble apps can't read the phone's calendar directly; the Pebble mobile app
// (2.0+) publishes upcoming events from the calendars enabled in its settings
// as the "calendar/event" source. See
// https://developer.repebble.com/guides/plugins/preview/
var MAX_EVENTS = 8;          // matches MAX_EVENTS in main.c
var TITLE_MAX_BYTES = 15;    // Event.title is char[16]
var WIRE_MAX_BYTES = 250;    // one persist string on the watch (256 incl. NUL)
var KEEP_ENDED_MS = 3 * 60 * 60 * 1000; // keep recently ended events a while
var lastCalendarWire = null;
var calendarEvents = [];     // [{s, e, t}] in ms, from the latest update
var recentlyEnded = loadRecentlyEnded();

function loadRecentlyEnded() {
  try { return JSON.parse(localStorage.getItem('calRecentlyEnded')) || []; } catch (e) { return []; }
}

function utf8Bytes(str) {
  return unescape(encodeURIComponent(str)).length;
}

// Shorten to maxBytes of UTF-8 without cutting a character in half.
function utf8Truncate(str, maxBytes) {
  var out = '';
  var chars = Array.from(str);
  for (var i = 0; i < chars.length; i++) {
    if (utf8Bytes(out + chars[i]) > maxBytes) break;
    out += chars[i];
  }
  return out;
}

function eventKey(ev) { return ev.s + '|' + ev.t; }

function eventsFromEnvelope(envelope) {
  var out = [];
  var instances = (envelope && envelope.instances) || [];
  for (var i = 0; i < instances.length; i++) {
    var p = instances[i].properties || {};
    if (p.all_day && p.all_day.boolean && p.all_day.boolean.value) continue; // no time to draw
    var s = p.starts_at && p.starts_at.timestamp && p.starts_at.timestamp.value;
    var e = p.ends_at && p.ends_at.timestamp && p.ends_at.timestamp.value;
    if (typeof s !== 'number' || typeof e !== 'number' || e <= s) continue;
    var title = (p.name && p.name.shortText && p.name.shortText.text) || '';
    out.push({ s: s * 1000, e: e * 1000, t: title });
  }
  return out;
}

// The plugin only lists events that haven't ended. Keep ones that just ended so
// they aren't lost while the phone catches up; an event that vanished before its end was deleted.
function updateRecentlyEnded(previous, current, now) {
  var stillListed = {};
  current.forEach(function(ev) { stillListed[eventKey(ev)] = true; });
  var kept = {};
  recentlyEnded.concat(previous).forEach(function(ev) {
    if (stillListed[eventKey(ev)]) return;
    if (ev.e <= now && ev.e > now - KEEP_ENDED_MS) kept[eventKey(ev)] = ev;
  });
  recentlyEnded = Object.keys(kept).map(function(k) { return kept[k]; });
  try { localStorage.setItem('calRecentlyEnded', JSON.stringify(recentlyEnded)); } catch (e) {}
}

// Wire format parsed by parse_events_string() in main.c:
//   "<base>;<start>-<end>:<title>;..."  base = Unix minutes, times = minutes after base
function buildCalendarWire(upcoming, ended, now) {
  upcoming = upcoming.slice().sort(function(a, b) { return a.s - b.s; });
  ended = ended.slice().sort(function(a, b) { return b.e - a.e; }); // most recent first
  var picked = upcoming.slice(0, MAX_EVENTS);
  picked = picked.concat(ended.slice(0, MAX_EVENTS - picked.length));
  picked.sort(function(a, b) { return a.s - b.s; });

  var base = Math.floor(now / 60000) - 12 * 60; // the dial shows 12h back at most
  function wire(list) {
    return base + ';' + list.map(function(ev) {
      var s = Math.max(0, Math.floor(ev.s / 60000) - base);
      var e = Math.max(s + 1, Math.ceil(ev.e / 60000) - base);
      var t = utf8Truncate(ev.t.replace(/[;\s]+/g, ' ').trim(), TITLE_MAX_BYTES).trim();
      return s + '-' + e + ':' + t;
    }).join(';');
  }
  var out = wire(picked);
  while (utf8Bytes(out) > WIRE_MAX_BYTES && picked.length > 0) {
    // drop the furthest-away event until it fits
    var far = 0;
    for (var i = 1; i < picked.length; i++) {
      if (Math.abs(picked[i].s - now) > Math.abs(picked[far].s - now)) far = i;
    }
    picked.splice(far, 1);
    out = wire(picked);
  }
  return out;
}

function onCalendarData(envelope) {
  var now = Date.now();
  var current = eventsFromEnvelope(envelope);
  updateRecentlyEnded(calendarEvents, current, now);
  calendarEvents = current;
  var wire = buildCalendarWire(current, recentlyEnded, now);
  if (wire === lastCalendarWire) return;
  lastCalendarWire = wire;
  console.log('Calendar: ' + current.length + ' upcoming, ' + recentlyEnded.length + ' recently ended');
  sendMessage({ 'CALENDAR_EVENTS': wire }, 'Calendar');
}

function subscribeToCalendar() {
  if (typeof Pebble.subscribeToSource !== 'function') {
    console.log('Calendar: needs Pebble app 2.0 or later (no Pebble.subscribeToSource)');
    return;
  }
  Pebble.subscribeToSource({
    category: 'calendar',
    item: 'event',
    properties: ['name', 'starts_at', 'ends_at', 'all_day'],
    limit: 30, // all-day events are skipped, so ask for more than we draw
    onData: onCalendarData,
    onError: function(err) {
      // PERMISSION_DENIED until the user allows Calendar; the subscription keeps going.
      console.log('Calendar: ' + (err && err.code) + ' ' + (err && err.message));
    }
  });
}

Pebble.addEventListener('ready', function() {
  console.log('Spiral Timeline JS ready');
  getWeather();
  subscribeToCalendar();
});

Pebble.addEventListener('appmessage', function(e) {
  if (e && e.payload && e.payload['REQUEST_WEATHER'] !== undefined) {
    getWeather();
  }
});
