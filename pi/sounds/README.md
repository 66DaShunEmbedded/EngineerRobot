# Sounds

`startup.wav` here (any format ffmpeg reads: wav, mp3, ogg, ...) is played when the MCU powers on.
Without it the daemon plays a built-in chime (`erlink/audio.py: chime()`).
Change the file name / volume in `../config.json` (`startup.sound`, `startup.volume`).

Keep it short (about 1 s) and loud: the buzzer is resonant around 2-4 kHz, so bright sounds carry best.
Files here are uploaded by `deploy.py`; files put straight into `~/er_pi/sounds/` on the Pi are kept.
