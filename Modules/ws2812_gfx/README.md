# ws2812_gfx

[Adafruit GFX](../../ExLib/Adafruit-GFX-Library-1.13.0) on a `Hardware::Ws2812Matrix`.

```cpp
#include "ws2812_gfx.hpp"

Hardware::Ws2812Gfx gfx(matrix);  // matrix: Hardware::Ws2812Matrix

gfx.fillScreen(0);
gfx.drawCircle(3, 3, 3, Hardware::Ws2812Gfx::Color(0, 0, 255));
gfx.setTextWrap(false);
gfx.setCursor(1, 0);
gfx.setTextColor(Hardware::Ws2812Gfx::Color(255, 255, 255));
gfx.print('A');
gfx.Show();  // drawing only changes the pixel buffer
```

- Colors are RGB565 (`Ws2812Gfx::Color(r, g, b)`); `DrawPixelRgb()` takes full 24 bit `Rgb`.
- `setRotation(0..3)` is supported.
- Don't use `GFXcanvas1/8/16`: they allocate with `malloc`.

## Build

Adafruit GFX is an Arduino library. `Lib/arduino_compat/` provides the minimal pieces it needs
(`Arduino.h`, `Print`, a non-owning `String`, empty bus headers), without heap use. Required
build settings (already in the root `CMakeLists.txt`):

- sources: `ExLib/Adafruit-GFX-Library-1.13.0/Adafruit_GFX.cpp`, `Lib/ws2812_gfx/ws2812_gfx.cpp`
  (`glcdfont.c` is included by `Adafruit_GFX.cpp`, do not compile it separately)
- include dirs: `Lib/arduino_compat`, `ExLib/Adafruit-GFX-Library-1.13.0`, `Lib/ws2812_gfx`
- define: `ARDUINO=100`
