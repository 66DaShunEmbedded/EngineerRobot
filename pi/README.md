# Raspberry Pi side: `erlink`

The Pi renders everything the STM32 cannot afford to (video, text, audio decoding) and streams it over the
single USB cable (CH340 → USART2, 2 Mbaud). It also configures the LED strip, collects the MCU's debug
data, serves the dashboard (operator camera view, score calculator, robot health) and streams the USB camera.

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
* **Dashboard** at `http://<pi>:8765/`: an *Operator* page (camera, clamp, arm, match clock, score) and a
  *Monitor* page (score calculator, robot, system statistics, display / sound / camera settings).
* **Clamp indicator.** The clamp state is drawn as a 3×3 square in the top-left corner of the display:
  green open, yellow moving, red closed. Hidden while media (music / video) plays.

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

Dependencies (already on the Pi image): `python3-serial python3-numpy python3-pil ffmpeg`, user in `dialout`
(serial port) and `video` (camera).

## Configuration

`~/er_pi/config.json` overrides the defaults in `erlink/config.py` (start from `config.example.json`).
Settings changed through the API (strip, scene, brightness, volume, camera, clamp indicator) and the match
score are saved in `data/state.json`.

## Dashboard

Open `http://10.42.0.1:8765/` (Pi hotspot) or `http://xiaohei.local:8765/` and pick a page. Everything
updates live; any number of browsers can be open (the score is kept on the Pi, so all of them show the same).

* **Operator** (`/operator`, for the driver): the robot camera (and its sound) in the middle, the clamp on the left
  (open / moving / closed, the same colors as on the robot display), arm pitch and roll with their targets,
  the match clock with phase warnings ("ramps open in 0:08", "back to your half in 0:12"), both scores, and
  warnings (remote lost, robot disabled, motor offline / hot, low battery, camera). `F` = full screen.
  Works on a phone (the camera goes on top).
* **Monitor** (`/monitor`, for the teammate at the side; English or Chinese, switch top right, kept per browser):
  * *Match*: the score calculator (below), clock control, rounds, team names, score on the robot display.
  * *Robot*: clamp, arm, wheel motors, remote channels.
  * *System*: MCU uptime / resets / input voltage / load, stream and USB link statistics, camera, FreeRTOS
    tasks (stack free, CPU), all watch variables, MCU log, Pi events.
  * *Display & sound*: display preview and content, brightness, clamp indicator, text, LED strip, volume,
    media, camera settings and preview.

Pages: `erlink/web/` (plain HTML / JS / CSS, no build step, no internet needed).

### Sound from the robot (`erlink/mic.py`)

The microphone of the camera (the BRIO has one) or any USB microphone, chosen in *Display & sound* →
*Microphone* from the list of microphones on the Pi (`GET /api/mic/devices`). "Automatic" takes the
microphone on the same USB device as the camera, else the first USB microphone. It records only while a page
listens (stops 10 s after the last listener) and streams plain 16-bit mono PCM (16 kHz = 32 KB/s per
listener), which the pages play with ~0.1 s of delay; a slow link drops old sound instead of lagging behind.
Operator page: the *Sound* button (or `M`). Browsers only play sound after a click or key press on the page,
so after a reload the button says *Tap for sound* until the first tap. Monitor page: *Listen here* and a level
meter to check the microphone.

### Score calculator (`erlink/score.py`)

Rules of the ENTERPRIZE RM2027 Internal rule book v1.1 (`ExDocs/`): section 3.4 scoring, 3.3 penalties, 3.2.1
phases. The monitor taps what the referees count; every tap is an entry, and the totals are recomputed from
all entries, so a wrong one is just removed (× in the list, or "Undo the last red entry").

| | points |
|---|---|
| Silver ore, exchange level 1 / 2 / 3 | 10 / 15 / 25, ×2 when upgraded by the AR (needs the own upgrade zone open) or taken over the ramp (not both) |
| Gold ore, level 1 / 2 / 3 | 15 / 35 / 55, no bonus, 4 on the central island (one can fall out of the field) |
| Vision: color / angle recognition | 10 / 30 (void, and −5, when the CV device was touched) |
| First AR drop task: low / standard / balanced | 10 / 40 / 80; standard and balanced open the upgrade zone |
| Restricted zone / contact in zone / ramming | −15 / −20 / −20 |
| Blocking | −10 per second |
| AR picked up early | first one in a match is a warning, then −5, at most −20 per round |
| Adjust | any ± points with a reason (cases the table does not cover) |

Also counted: ores exchanged and correct ball drops (group stage bonus points at 10 ores / 2 balls). The
clock follows the round (3:50: protection 0:30, free 3:00, end 0:20) with start / pause / ±1 s to stay in step
with the referee clock. "End round" keeps the result in the match history (BO3: games won), "New match"
clears it. The score can be shown on the robot display (scene `score`: red total on top, blue below, a bar of
the remaining round time at the bottom).

### Camera (`erlink/camera.py`)

Any USB camera (UVC) works; *Display & sound* lists the cameras on the Pi with the formats, sizes and frame
rates each one offers (read from the driver, `GET /api/camera/devices`), and size / fps are picked from that
list. "Automatic" takes the best camera: one with MJPEG, in color (a Logitech BRIO also has an infrared camera
and metadata nodes, which are left out or ranked last), the largest picture. The choice is kept by its stable
name (`/dev/v4l/by-id/...`), so it survives replugging. The camera runs only while a page shows it and stops
10 s after the last viewer. The camera's own MJPEG is passed
through without re-encoding (almost no CPU on the Pi); each viewer always gets the newest picture, so a slow
Wi-Fi link drops frames instead of adding delay. 640×480 at 30 fps is about 1 to 2 MB/s per viewer: lower the
size or fps in *Display & sound* if the hotspot struggles. Turn / mirror there too if the camera is mounted
upside down (done in the browser, free for the Pi).

Matrix layout default: 2 tiles of 32×8, columns, serpentine (as in `led_test_er/Tools/media_stream`).
Brightness default 0.04 (512 LEDs at full white would draw ~30 A); `max_brightness` caps API requests and
`current_limit_a` dims frames whose estimated current is above it.

## HTTP API (port 8765)

| | |
|---|---|
| `GET /api/status` | everything: link, MCU (boot, uptime, input voltage, CPU, errors), stream, media, matrix, audio, strip, camera |
| `GET /api/robot` | clamp (`state` offline/open/opening/closing/closed, command, position °, speed, current A, temperature), arm (pitch / roll ° and targets, preset attitude, motors online, DM-J4310 state), remote, wheels |
| `GET /api/events?topics=robot,score` | server-sent events: `status` (1 s), `vars`, `robot` (every sample), `log`, `event`, `tasks`, `score`; `topics` limits them |
| `GET /api/debug/vars` | watch variables `{values: {name: value}, types: {...}, uptime_ms}` |
| `GET /api/debug/logs?since=N` | MCU log lines (`seq` > N) |
| `GET /api/debug/events?since=N` | boot, power, stream resets, media, link events |
| `GET /api/debug/tasks` | per task: stack free (bytes), CPU % |
| `POST /api/debug/config` | `{"period_ms": 50}` watch variable sample period (0 = off, min 20) |
| `GET/PUT /api/strip` | strip config, see below |
| `GET/PUT /api/matrix` | `{"brightness": 0.05, "scene": {...}, "clamp_indicator": true}` (content, see below) |
| `GET /api/matrix/preview.png?scale=8` | what the display shows right now (for the web page) |
| `POST /api/text` | show text, see below; `GET /api/text` current, `DELETE /api/text` clear |
| `GET /api/text/fonts` | fonts the text can use (`pi/fonts/` + system), and the default fallback chain |
| `GET /api/media` | playing / queued + files in `data/media` |
| `POST /api/media/play` | `{"source": "intro.mp4", "loop": false, "volume": 1.0, "video": true, "audio": true}` (file in `data/media`, path or URL) |
| `POST /api/media/stop` | |
| `GET/PUT /api/audio` | `{"volume": 1.0, "muted": false}` |
| `POST /api/sound` | `{"source": "startup" \| "chime" \| "beep.wav", "volume": 1.0}` mixed over everything |
| `GET/PUT /api/camera` | camera state; settings `{"enabled", "device", "width", "height", "fps", "format", "quality", "rotate", "flip"}` |
| `GET /api/camera/devices` | USB cameras: `path` (stable name for `device`), `name`, `formats` with `sizes` and `fps`; `auto` = the one "auto" takes |
| `GET /api/camera/stream.mjpg?fps=15` | live picture (multipart JPEG: `<img src=...>`), `?fps` caps the rate |
| `GET /api/camera/snapshot.jpg` | one picture |
| `GET/PUT /api/mic` | microphone state (level in dBFS); settings `{"enabled", "device", "rate"}` (`device`: `auto`, `plughw:CARD=BRIO,DEV=0`, `test`) |
| `GET /api/mic/devices` | microphones (ALSA capture devices): `device`, `name`, `camera` (on the camera's USB device), `auto` |
| `GET /api/mic/stream.pcm` | live sound: raw 16-bit little-endian mono PCM, rate in the `X-Audio-Rate` header |
| `GET /api/score` | the match: teams, clock, per team totals and details, gold ores, entries (with points) |
| `GET /api/score/rules` | the scoring table the calculator uses |
| `POST /api/score/event` | `{"team": "red", "kind": "exchange", "ore": "silver", "level": 2, "bonus": "upgrade" \| "ramp"}`, kinds: `exchange`, `vision` (`task` color / angle), `ar_task` (`level` low / standard / balanced), `zone` (`open`), `ball`, `penalty` (`type`, `seconds`), `adjust` (`points`, `note`), `gold_lost` |
| `POST /api/score/undo` | `{"id": 12}` that entry, `{"team": "red"}` the newest of red, `{}` the newest |
| `PUT /api/score/setup` | `{"teams": {"red": "...", "blue": "..."}, "us": "red", "label": "..."}` |
| `POST /api/score/clock` | `{"action": "start" \| "pause" \| "toggle" \| "reset" \| "set" \| "nudge", "value": s}` |
| `POST /api/score/round` | `{"action": "end", "winner": "red"}` (winner only after overtime) or `{"action": "new_match"}` |

```
curl -s localhost:8765/api/status
curl -s -X POST localhost:8765/api/text -d '{"text": "工程 ENGINEER", "color": "#00c8ff"}'
curl -s -X POST localhost:8765/api/text -d '{"text": "ORE +1", "color": "rainbow", "duration_s": 3}'
curl -s -X POST localhost:8765/api/media/play -d '{"source": "badapple.mp4"}'
curl -s -X POST localhost:8765/api/score/event -d '{"team": "blue", "kind": "penalty", "type": "blocking", "seconds": 2}'
curl -s -N localhost:8765/api/events
```

Python (website backend): `from erlink.client import Client` → `Client().status()`, `.robot()`,
`.set_strip(...)`, `.show_text("ORE +1", color="rainbow", duration_s=3)`, `.set_scene(...)`, `.play(...)`,
`.preview_png()`, `.score()`, `.score_event("red", "exchange", ore="gold", level=3)`, `.show_score(5)`,
`.camera_snapshot()`, `for kind, data in Client().events(["robot", "score"]): ...`

### Display: everything is rendered here

The MCU only shows finished frames: it has no fonts, no matrix mapping, no drawing code. What the display
shows, highest priority first: a temporary scene (text message, score popup) → the playing video
(`/api/media/play`; audio-only files show a spectrum visualizer) → the idle content
(`PUT /api/matrix {"scene": ...}`, kept across restarts). On top, except while media plays, the clamp state
square in the top-left corner (`clamp_indicator`; size and colors in `matrix.clamp_indicator` of the config).

| scene `type` | parameters |
|---|---|
| `off` | |
| `solid` | `color` |
| `text` | same as `POST /api/text` |
| `image` | `path`, `fit` (`crop` / `pad` / `stretch`); animated GIF / WebP / APNG play |
| `score` | `bar` (true: remaining round time on the bottom row) |

Any scene with `duration_s` is temporary: `{"scene": {"type": "score", "duration_s": 5}}` shows the score for 5 s.

### Text (`POST /api/text`, `erlink/text.py`)

Rendered with Pillow on the Pi (crisp 1-bit glyphs, Chinese works), streamed as frames like video.
Without `duration_s` / `loops` the text becomes the idle content; with one of them it is a temporary message
over everything (video included, its audio keeps playing), and the previous content comes back afterwards.

| field | default | |
|---|---|---|
| `text` | | lines separated by `\n` |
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
channel) and can power-cycle itself (`--reboot-every 10`) to test the startup sound. Its clamp closes and
opens every 4 s. For the dashboard on a PC without a camera, use a config with `{"camera": {"device": "test"}}`
(`--config`): a moving test pattern instead of the camera.

## Troubleshooting

* `journalctl --user-unit=erlink -f` on the Pi, or `python pi/deploy.py --logs`.
* `/api/status` → `link.connected` false: no `/dev/ttyUSB0` (cable, CH340 power). `mcu` null: no INFO from
  the MCU (MCU off, wrong firmware, TX/RX wires). `mcu.proto` ≠ 1: firmware and Pi code out of sync.
* `stream.mcu_underruns` growing: the Pi sends packets too late (CPU load on the Pi, USB). Lower `stream.fps`.
* `mcu.rx_errors` growing: bad bytes on the UART (wiring, ground, baud).
* Camera: `GET /api/camera` → `error`. "no USB camera found": `ls /dev/v4l/by-id/`; permission denied: user
  not in `video`; "sends no pictures": try another size / fps (`ffmpeg -f v4l2 -list_formats all -i
  /dev/video0` lists what the camera offers). A picture that lags: lower size / fps, fewer viewers.
* Microphone: `GET /api/mic` → `error`. "no microphone found": `cat /proc/asound/cards` (the BRIO shows up as
  a USB-Audio card); "busy": another program records from it; no sound in the page: tap the page once.
