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
      console.log('Sun ' + sunrise + '-' + sunset + ' rain=' + rainSlots);
      Pebble.sendAppMessage(dictionary,
        function() { console.log('Weather sent'); },
        function(e) { console.log('Send failed'); }
      );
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
      hand: '1', marker: '1', thickness: 10, fade: 60,
      slotTop: '2', slotMid: '0', slotLeft: '1', slotRight: '9', slotBottom: '4',
      events: '09:00-10:00:Standup;12:00-13:00:Lunch;15:00-16:00:Review'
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

function buildConfigUrl() {
  var cfg = getStoredConfig();
  var html = '<!DOCTYPE html><html><head><meta charset="utf-8">' +
    '<meta name="viewport" content="width=device-width,initial-scale=1">' +
    '<title>Spiral Timeline</title>' +
    '<style>body{font-family:sans-serif;background:#111;color:#eee;padding:12px;}label{display:block;margin-top:10px;font-size:14px;}select,input{width:100%;padding:8px;margin-top:4px;border-radius:6px;border:1px solid #444;background:#222;color:#eee;}button{margin-top:16px;width:100%;padding:12px;background:#2a8;color:#fff;border:0;border-radius:8px;font-size:16px;}h2{margin:0 0 8px;} .small{font-size:12px;color:#aaa;}</style>' +
    '</head><body><h2>Spiral Timeline</h2>' +
    '<label>Hand style<select id="hand"><option value="0">Thin</option><option value="1">Thick</option><option value="2">Rounded</option><option value="3">Arrow</option><option value="4">Spiky</option><option value="5">Baton + dot</option></select></label>' +
    '<label>Marker style<select id="marker"><option value="0">Dots</option><option value="1">Batons</option><option value="2">Numerals 3/6/9/12</option><option value="3">Full numerals</option><option value="4">Minimal</option><option value="5">Focus (current hour only)</option></select></label>' +
    '<label>Ring thickness<input id="thickness" type="number" min="4" max="18" value="10"></label>' +
    '<label>Fade length (minutes)<input id="fade" type="number" min="15" max="180" step="15" value="60"></label>' +
    '<label>Top widget<select id="slotTop"></select></label>' +
    '<label>Middle (above center)<select id="slotMid"></select></label>' +
    '<label>Left widget<select id="slotLeft"></select></label>' +
    '<label>Right widget<select id="slotRight"></select></label>' +
    '<label>Bottom widget<select id="slotBottom"></select></label>' +
    '<label>Events <span class="small">(HH:MM-HH:MM:Title; separated)</span><input id="events" type="text" value=""></label>' +
    '<button id="save">Save</button>' +
    '<script>' +
    'var opts=[["0","Empty"],["1","Battery %"],["2","Date"],["3","Day of week"],["4","Day + date"],["5","Digital 12h"],["6","Digital 24h"],["7","Next event"],["8","Time to next event"],["9","Next sunrise/sunset"]];' +
    'function fill(id){var s=document.getElementById(id);opts.forEach(function(o){var op=document.createElement("option");op.value=o[0];op.textContent=o[1];s.appendChild(op);});}' +
    '["slotTop","slotMid","slotLeft","slotRight","slotBottom"].forEach(fill);' +
    'var cfg=' + JSON.stringify(cfg) + ';' +
    'function setv(id,v){var e=document.getElementById(id); if(e) e.value=String(v);}'+
    'setv("hand",cfg.hand);setv("marker",cfg.marker);setv("thickness",cfg.thickness);setv("fade",cfg.fade);' +
    'setv("slotTop",cfg.slotTop);setv("slotMid",cfg.slotMid);setv("slotLeft",cfg.slotLeft);setv("slotRight",cfg.slotRight);setv("slotBottom",cfg.slotBottom);' +
    'setv("events",cfg.events||"");' +
    'document.getElementById("save").onclick=function(){' +
    'var out={hand:hand.value,marker:marker.value,thickness:thickness.value,fade:fade.value,slotTop:slotTop.value,slotMid:slotMid.value,slotLeft:slotLeft.value,slotRight:slotRight.value,slotBottom:slotBottom.value,events:events.value};' +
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
    'CFG_FADE_MINUTES': parseInt(cfg.fade, 10) || 60,
    'CFG_SLOT_TOP': parseInt(cfg.slotTop, 10) || 0,
    'CFG_SLOT_MID': parseInt(cfg.slotMid, 10) || 0,
    'CFG_SLOT_LEFT': parseInt(cfg.slotLeft, 10) || 0,
    'CFG_SLOT_RIGHT': parseInt(cfg.slotRight, 10) || 0,
    'CFG_SLOT_BOTTOM': parseInt(cfg.slotBottom, 10) || 0,
    'CFG_EVENTS': cfg.events || ''
  };
  Pebble.sendAppMessage(dict, function(){ console.log('config sent'); }, function(){ console.log('config send fail'); });
});

Pebble.addEventListener('ready', function() {
  console.log('Spiral Timeline JS ready');
  getWeather();
});

Pebble.addEventListener('appmessage', function(e) {
  if (e && e.payload && e.payload['REQUEST_WEATHER'] !== undefined) {
    getWeather();
  }
});
