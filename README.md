# Spiral Timeline

An analog Pebble watchface with a 24-hour timeline around the dial. The outer
ring shows the hours around now: yellow segments are daylight, grey segments
are night, and stripes mark rain in the forecast. Segments fade in as the hour
hand gets close and fade out after it passes. Weather, sunrise and sunset come
from PebbleKit JS.

## Screenshots

| | Emery (Pebble Time 2) | Gabbro (Pebble Round 2) |
|---|---|---|
| Day (10:10) | ![Spiral Timeline on Emery, daytime](spiral-timeline/screenshots/screenshot_emery.png) | ![Spiral Timeline on Gabbro, daytime](spiral-timeline/screenshots/screenshot_gabbro.png) |
| Night (22:10) | ![Spiral Timeline on Emery, night](spiral-timeline/screenshots/screenshot_emery_night.png) | ![Spiral Timeline on Gabbro, night](spiral-timeline/screenshots/screenshot_gabbro_night.png) |

Captured in the SDK 4.44 QEMU emulator with live weather data.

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
