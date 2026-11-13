#include "ws2812_matrix.hpp"

namespace Hardware
{

Ws2812Matrix::Ws2812Matrix(const Config &init_config)
{
    config = init_config;
    width  = static_cast<uint16_t>(config.tile_width * config.tiles_x);
    height = static_cast<uint16_t>(config.tile_height * config.tiles_y);
}

bool Ws2812Matrix::Init()
{
    ready = false;

    if (config.strip == nullptr || width == 0U || height == 0U)
        return false;

    const uint32_t total = static_cast<uint32_t>(width) * height;
    if (config.start_index + total > config.strip->Count())
        return false;

    ready = true;
    return true;
}

uint16_t Ws2812Matrix::Index(uint16_t x, uint16_t y) const
{
    if (!ready || x >= width || y >= height)
        return kInvalid;

    const uint16_t tw = config.tile_width;
    const uint16_t th = config.tile_height;

    // Which tile in the chain
    uint16_t tx = x / tw;
    uint16_t ty = y / th;
    uint16_t tile;
    if (config.order == TileOrder::RowMajor)
    {
        if (config.chain == LineOrder::Serpentine && (ty % 2U))
            tx = static_cast<uint16_t>(config.tiles_x - 1U - tx);
        tile = static_cast<uint16_t>(ty * config.tiles_x + tx);
    }
    else
    {
        if (config.chain == LineOrder::Serpentine && (tx % 2U))
            ty = static_cast<uint16_t>(config.tiles_y - 1U - ty);
        tile = static_cast<uint16_t>(tx * config.tiles_y + ty);
    }

    // Position inside the tile, starting at the upper-left corner
    const uint16_t lx     = x % tw;
    const uint16_t ly     = y % th;
    const bool serpentine = (config.lines == LineOrder::Serpentine);
    uint16_t local;
    if (config.wiring == TileWiring::Rows)
    {
        const uint16_t pos = (serpentine && (ly % 2U)) ? static_cast<uint16_t>(tw - 1U - lx) : lx;
        local              = static_cast<uint16_t>(ly * tw + pos);
    }
    else
    {
        const uint16_t pos = (serpentine && (lx % 2U)) ? static_cast<uint16_t>(th - 1U - ly) : ly;
        local              = static_cast<uint16_t>(lx * th + pos);
    }

    return static_cast<uint16_t>(config.start_index + tile * tw * th + local);
}

void Ws2812Matrix::SetPixel(uint16_t x, uint16_t y, Rgb color)
{
    const uint16_t i = Index(x, y);
    if (i != kInvalid)
        config.strip->SetPixel(i, color);
}

Rgb Ws2812Matrix::GetPixel(uint16_t x, uint16_t y) const
{
    const uint16_t i = Index(x, y);
    if (i == kInvalid)
        return Rgb{};
    return config.strip->GetPixel(i);
}

void Ws2812Matrix::Fill(Rgb color)
{
    if (!ready)
        return;
    const uint16_t total = static_cast<uint16_t>(width * height);
    for (uint16_t i = 0U; i < total; i++)
        config.strip->SetPixel(static_cast<uint16_t>(config.start_index + i), color);
}

void Ws2812Matrix::SetFrame(const Rgb *frame)
{
    if (!ready || frame == nullptr)
        return;
    for (uint16_t y = 0U; y < height; y++)
    {
        for (uint16_t x = 0U; x < width; x++)
            config.strip->SetPixel(Index(x, y), frame[y * width + x]);
    }
}

}  // namespace Hardware
