# Raspberry Pi side: `erlink`

The Pi renders everything the STM32 cannot afford to (video, text, audio decoding) and streams it over the
single USB cable (CH340 → USART2, 2 Mbaud). It also configures the LED strip and collects the MCU's debug
data for the web page.

```
 Pi (always on)                                     STM32F103 (relay powered)
 ┌──────────────────────────────┐   USB / CH340   ┌──────────────────────────────────────────┐
 │ erlink daemon (user service) │ ─────────────▶ │ packets: matrix frame + audio + commands  │──▶ WS2812 matrix (PA1)
 │  media (ffmpeg), scenes,     │   2 Mbaud       │ A/B DMA buffers, audio DMA is the clock   │──▶ buzzer PWM (PB8)
 │  mixer, strip config         │ ◀───────────── │ INFO / STATUS (credits) / debug channel   │──▶ strip effects (PA0)
 │  HTTP API :8765  ◀── website │                 │ power monitor (PA4)                       │
 └──────────────────────────────┘                 └──────────────────────────────────────────┘
```

* **Always streaming.** While the MCU is up, a 30 fps stream runs: each packet carries one matrix frame (the MCU
  refreshes the LEDs only when it changed), the audio that plays during it, and queued commands. With nothing
  to play the audio is "buzzer off" and the matrix shows the idle scene.
* **Startup sound.** The MCU reports a random `boot_id` and its uptime in every INFO. A new boot (relay closed)
  → the daemon plays `sounds/startup.wav` (or a built-in chime) as the first audio of the new stream.
  If the MCU stays up on USB power and only its input voltage comes back (PA4 monitor), that counts too.
* **LED strip** effects run on the MCU (they keep running without the Pi). The Pi sends the configuration and
  checks it against the CRC the MCU reports, so it is re-sent automatically after every MCU reboot.
* **Debug channel.** Watch variables (`Debug::Watch`), log lines (`Debug::Log`), task stacks / CPU, power
  events, link statistics → JSON API + live server-sent events for the web page.

Protocol: `Modules/pi_link/pi_link_protocol.h` (MCU) = `erlink/protocol.py` (Pi). Keep them in sync and bump
`PROTO_VERSION` on both sides when the wire format changes.

## Deploy (from the PC)

```
python pi/deploy.py             # upload + restart; installs the service on the first run
python pi/deploy.py --watch     # upload + restart on every save (leave it running while you work)
python pi/deploy.py --logs      # follow the log
python pi/deploy.py --status
python pi/deploy.py --install   # re-run install.sh (systemd unit changed, ...)
python pi/deploy.py --full      # also re-upload unchanged sounds/ and fonts/ (skipped otherwise)
```

Defaults: `xiaohei@xiaohei.local`, folder `~/er_pi` (override with `--host` / `--dest` or `ERLINK_HOST`).
Uses the ssh key login. On the Pi it runs as a **systemd user service** (`systemctl --user status erlink`),
so deploying never needs sudo. `config.json`, `data/` (state, media files) and `sounds/` on the Pi are kept.

One-time on the Pi, so the service also starts at boot when nobody is logged in
(install.sh tries it and prints this line if it needs a password):

```
sudo loginctl enable-linger xiaohei
```

Dependencies (already on the Pi image): `python3-serial python3-numpy python3-pil ffmpeg`, user in `dialout`.

## Configuration

`~/er_pi/config.json` overrides the defaults in `erlink/config.py` (start from `config.example.json`).
Settings changed through the API (strip, scene, brightness, volume) are saved in `data/state.json`.

Matrix layout default: 2 tiles of 32×8, columns, serpentine (as in `led_test_er/Tools/media_stream`).
Brightness default 0.04 (512 LEDs at full white would draw ~30 A); `max_brightness` caps API requests and
`current_limit_a` dims frames whose estimated current is above it.

## HTTP API (port 8765)

| | |
|---|---|
| `GET /api/status` | everything: link, MCU (boot, uptime, input voltage, CPU, errors), stream, media, matrix, audio, strip |
| `GET /api/robot` | clamp (`state` offline/open/opening/closing/closed, command, position °, speed, current A, temperature), arm (pitch / roll ° and targets, preset attitude, motors online, DM-J4310 state), remote, wheels |
| `GET /api/events` | server-sent events: `status` (1 s), `vars`, `robot` (every sample), `log`, `event`, `tasks` |
| `GET /api/debug/vars` | watch variables `{values: {name: value}, types: {...}, uptime_ms}` |
| `GET /api/debug/logs?since=N` | MCU log lines (`seq` > N) |
| `GET /api/debug/events?since=N` | boot, power, stream resets, media, link events |
| `GET /api/debug/tasks` | per task: stack free (bytes), CPU % |
| `POST /api/debug/config` | `{"period_ms": 50}` watch variable sample period (0 = off, min 20) |
| `GET/PUT /api/strip` | strip config, see below |
| `GET/PUT /api/matrix` | `{"brightness": 0.05, "scene": {...}}` (idle content, see below) |
| `GET /api/matrix/preview.png?scale=8` | what the display shows right now (for the web page) |
| `POST /api/text` | show text, see below; `GET /api/text` current, `DELETE /api/text` clear |
| `GET /api/text/fonts` | fonts the text can use (`pi/fonts/` + system), and the default fallback chain |
| `GET /api/media` | playing / queued + files in `data/media` |
| `POST /api/media/play` | `{"source": "intro.mp4", "loop": false, "volume": 1.0, "video": true, "audio": true}` (file in `data/media`, path or URL) |
| `POST /api/media/stop` | |
| `GET/PUT /api/audio` | `{"volume": 1.0, "muted": false}` |
| `POST /api/sound` | `{"source": "startup" \| "chime" \| "beep.wav", "volume": 1.0}` mixed over everything |

`http://xiaohei.local:8765/` is a small built-in debug dashboard (all of the above, live).

```
curl -s localhost:8765/api/status
curl -s -X POST localhost:8765/api/text -d '{"text": "工程 ENGINEER", "color": "#00c8ff"}'
curl -s -X POST localhost:8765/api/text -d '{"text": "ORE +1", "color": "rainbow", "duration_s": 3}'
curl -s -X POST localhost:8765/api/media/play -d '{"source": "badapple.mp4"}'
curl -s -N localhost:8765/api/events
```

Python (website backend): `from erlink.client import Client` → `Client().status()`, `.robot()`,
`.set_strip(...)`, `.show_text("ORE +1", color="rainbow", duration_s=3)`, `.set_scene(...)`, `.play(...)`,
`.preview_png()`, `for kind, data in Client().events(): ...`

### Display: everything is rendered here

The MCU only shows finished frames: it has no fonts, no matrix mapping, no drawing code. What the display
shows, highest priority first: a temporary text message → the playing video (`/api/media/play`; audio-only
files show a spectrum visualizer) → the idle content (`PUT /api/matrix {"scene": ...}`, kept across restarts):

| scene `type` | parameters |
|---|---|
| `off` | |
| `solid` | `color` |
| `text` | same as `POST /api/text` |
| `image` | `path`, `fit` (`crop` / `pad` / `stretch`); animated GIF / WebP / APNG play |

### Text (`POST /api/text`, `erlink/text.py`)

Rendered with Pillow on the Pi (crisp 1-bit glyphs, Chinese works), streamed as frames like video.
Without `duration_s` / `loops` the text becomes the idle content; with one of them it is a temporary message
over everything (video included, its audio keeps playing), and the previous content comes back afterwards.

| field | default | |
|---|---|---|
| `text` | | lines separated by `
` |
| `mode` | `auto` | `auto` static when it fits, else scroll · `static` · `scroll` (marquee) · `blink` · `lines` (one line at a time) |
| `color` | white | `"#rrggbb"`, `[r, g, b]` or `"rainbow"` (animated) |
| `background` | black | |
| `size` | `auto` | font px, `auto` = largest that fits the height (and, in auto / static mode, the width if possible) |
| `font` | | name from `/api/text/fonts` or a path, tried first. Each character uses the first font that has it: this one, `pi/fonts/`, DejaVu Sans Bold (Latin, digits), then the CJK fonts |
| `bold`, `smooth` | false | thicker strokes · anti-aliased glyphs |
| `speed`, `direction`, `gap` | 24, `left`, 32 | scroll px/s, `left` / `right`, px between repeats |
| `align` | `center` | static placement: `left` / `center` / `right` |
| `blink_hz`, `hold_s` | 2, 2.0 | blink rate · time per line in `lines` mode |
| `duration_s`, `loops` | | temporary: seconds, or scroll passes / blinks / line cycles |

### LED strip

```json
{"enabled": true, "brightness": 60,
 "segments": [{"start": 0, "count": 50, "mode": "breathe", "color": "#ff2000", "speed": 48, "param": 30},
              {"start": 50, "count": 50, "mode": "chase", "color": "#00ffff", "color2": "#000008",
               "speed": 96, "param": 10, "reverse": true, "mirror": false}]}
```

Up to 4 segments (later ones on top), `brightness` 0..255 global and per segment, `speed` = speed/64 cycles
per second. `param` per mode: `breathe` minimum level, `rainbow` hue span (32 = one rainbow), `chase` /
`scanner` tail length, `theater` spacing, `twinkle` density. Modes: off, solid, breathe, rainbow, chase,
blink, gradient (`c1`→`c2`, scrolls if speed > 0), theater, twinkle, scanner.

## Debug data from the MCU

Firmware side (`Modules/debug/debug.hpp`), from any task:

```cpp
#include "debug/debug.hpp"
Debug::Watch("arm.pitch", &arm.pitch);            // float / ints / bool / enums, up to 48 variables
Debug::Log(Debug::Level::Warn, "dm4310 fault", state);
```

New watch variables show up on the web page by themselves (names and types are sent on request).
`Application/Src/robot_debug.cpp` registers the robot's defaults (clamp, arm pitch / roll, remote, wheels)
as **raw values** in the units the firmware uses (rad, rotor rpm, raw current); `erlink/robot.py` converts
them and derives the clamp state for `/api/robot`. Keep the names in both files in sync.
The `TASKS` telemetry shows each FreeRTOS task's minimum free stack: use it to trim the stack sizes in
`app_entry.cpp` (RAM is the tight resource on the F103).

## Testing without the robot

```
cd pi
python -m erlink.sim --listen 127.0.0.1:5555 --preview --wav played.wav   # fake MCU, draws the matrix
python -m erlink --port socket://127.0.0.1:5555 --api-port 8766 --state sim_state.json
```

The simulator behaves like the firmware (credits on a real-time audio clock, resets, strip CRC, debug
channel) and can power-cycle itself (`--reboot-every 10`) to test the startup sound.

## Troubleshooting

* `journalctl --user-unit=erlink -f` on the Pi, or `python pi/deploy.py --logs`.
* `/api/status` → `link.connected` false: no `/dev/ttyUSB0` (cable, CH340 power). `mcu` null: no INFO from
  the MCU (MCU off, wrong firmware, TX/RX wires). `mcu.proto` ≠ 1: firmware and Pi code out of sync.
* `stream.mcu_underruns` growing: the Pi sends packets too late (CPU load on the Pi, USB). Lower `stream.fps`.
* `mcu.rx_errors` growing: bad bytes on the UART (wiring, ground, baud).
