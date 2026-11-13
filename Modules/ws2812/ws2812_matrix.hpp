/*
 * WS2812 driver, layer 2: an LED matrix mapped onto a layer 1 string.
 *
 * The matrix is a grid of tiles (tiles_x * tiles_y), each tile_width * tile_height
 * pixels. Data enters every tile at the upper-left corner, and the out of one tile
 * feeds the in of the next tile. Inside a tile the LED lines are either
 *   Serpentine  (S shape): every other line runs backwards
 *   Progressive (Z shape): every line starts at the same side
 *
 * Coordinates: (0, 0) is the upper-left pixel of the whole matrix, x to the right,
 * y downwards. Example: 2 x 1 tiles of 8 x 8, rows wired, serpentine:
 *
 *        tile 0                    tile 1
 *   in -> 0  1  2 ...  7      in -> 64 65 ... 71
 *        15 14 13 ...  8           79 78 ... 72
 *        ...                       ...
 *        63 62 ... 56 -> out      127 ... 120 -> out
 *
 * (With an even line count the last LED is at the lower-left; the out pad at the
 * lower-right is just routed there on the PCB. Only the LED order matters here.)
 *
 * Same tile, progressive:
 *
 *   in -> 0  1  2 ...  7
 *         8  9 10 ... 15
 *        ...
 *        56 57 ... 63 -> out
 *
 * A single panel is just tiles_x = tiles_y = 1.
 */

#pragma once

#include "ws2812_strip.hpp"

namespace Hardware
{

class Ws2812Matrix
{
   public:
    // Direction of the LED lines inside one tile, starting at the upper-left corner
    enum class TileWiring : uint8_t
    {
        Rows,     // lines are rows, row 0 runs left->right
        Columns,  // lines are columns, column 0 runs top->bottom
    };

    // How consecutive lines follow each other (inside a tile, and along the tile chain)
    enum class LineOrder : uint8_t
    {
        Serpentine,   // S shape: every other line runs backwards
        Progressive,  // every line starts at the same side
    };

    // Order in which the tiles are chained
    enum class TileOrder : uint8_t
    {
        RowMajor,     // left->right, then next tile row
        ColumnMajor,  // top->bottom, then next tile column
    };

    struct Config
    {
        Ws2812Strip *strip   = nullptr;  // layer 1 string that holds the pixels
        uint16_t start_index = 0U;       // index of the first matrix LED on the string

        uint8_t tile_width  = 8U;
        uint8_t tile_height = 8U;
        uint8_t tiles_x     = 1U;
        uint8_t tiles_y     = 1U;

        TileWiring wiring = TileWiring::Rows;
        LineOrder lines   = LineOrder::Serpentine;   // LED lines inside a tile
        TileOrder order   = TileOrder::RowMajor;
        LineOrder chain   = LineOrder::Progressive;  // tile rows/columns of the chain
    };

    static constexpr uint16_t kInvalid = 0xFFFFU;

    explicit Ws2812Matrix(const Config &init_config);

    /** Check the matrix fits on the string. The string itself is initialized separately. */
    bool Init();

    uint16_t Width() const { return width; }
    uint16_t Height() const { return height; }

    /** Matrix (x, y) -> string index, kInvalid if outside */
    uint16_t Index(uint16_t x, uint16_t y) const;

    void SetPixel(uint16_t x, uint16_t y, Rgb color);
    void SetPixel(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b) { SetPixel(x, y, Rgb{r, g, b}); }
    Rgb GetPixel(uint16_t x, uint16_t y) const;
    void Fill(Rgb color);
    void Clear() { Fill(Rgb{}); }

    /** Copy a row-major frame (Width() * Height() pixels) into the string */
    void SetFrame(const Rgb *frame);

    bool Show() { return (config.strip != nullptr) && config.strip->Show(); }
    void ShowBlocking()
    {
        if (config.strip != nullptr)
            config.strip->ShowBlocking();
    }
    bool IsBusy() const { return (config.strip != nullptr) && config.strip->IsBusy(); }

    const Config &GetConfig() const { return config; }

   private:
    Config config;
    uint16_t width  = 0U;
    uint16_t height = 0U;
    bool ready      = false;
};

}  // namespace Hardware
