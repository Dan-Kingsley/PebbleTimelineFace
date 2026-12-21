# Spiral Timeline

An analog Pebble watchface with the whole day drawn as a spiral around the
dial. The arm starts at the outer edge at midnight (12 o'clock) and winds inward
over two 12-hour laps, so every hour of the day has its own place. The arm has
two strips:

- **Outer strip:** yellow for daylight, grey for night, blue where rain is
  forecast. Weather, sunrise and sunset come from PebbleKit JS.
- **Inner strip:** events from your phone's calendars.

The whole day is drawn dimly; the hours around now are drawn brighter, fading
in as the hand approaches and out after it passes ("Fade length" in settings).
"Spiral width" sets how thick the arm is (default 10px, which uses 34px of the
screen's radius).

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
| Day (10:10) | ![Spiral Timeline on Emery, daytime](spiral-timeline/screenshots/screenshot_emery.png) | ![Spiral Timeline on Gabbro, daytime](spiral-timeline/screenshots/screenshot_gabbro.png) |
| Night (22:10) | ![Spiral Timeline on Emery, night](spiral-timeline/screenshots/screenshot_emery_night.png) | ![Spiral Timeline on Gabbro, night](spiral-timeline/screenshots/screenshot_gabbro_night.png) |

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
