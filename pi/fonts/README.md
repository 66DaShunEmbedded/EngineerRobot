# Fonts for the display

TTF / OTF / TTC files here are offered to the text feature (`GET /api/text/fonts`, `"font": "<file name>"`)
and come first in the default font chain: every character is drawn with the first font that has it, so a
Latin-only pixel font here still gets Chinese from the system's CJK fonts, and vice versa.

On 32×16 LEDs, pixel fonts drawn at their native size are the sharpest, e.g. a 12 px or 16 px CJK pixel font
(check the license; OFL fonts are fine). Without a font here the daemon uses a CJK capable system font
for Chinese (Noto Sans CJK, WenQuanYi, Droid Sans Fallback) and DejaVu Sans Bold for Latin / digits.
Note: Droid Sans Fallback (installed on the Pi) has no Latin glyphs at all, which is why fonts are chained.

Files here are uploaded by `deploy.py`.
