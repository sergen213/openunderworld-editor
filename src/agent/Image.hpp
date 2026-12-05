// Screenshot handling for the agent (docs/agent.md): the engine writes a P6 PPM of the whole window; the agent gets a PNG
// of the viewport (or one panel), scaled to at most `maxWidth` pixels wide, as base64 for an MCP image.
#pragma once

#include <array>
#include <string>
#include <vector>

namespace ou::agent {

struct Rgb {
    int w = 0, h = 0;
    std::vector<unsigned char> px; // w * h * 3
};

// A P6 PPM (maxval 255). "" = ok, else why not.
std::string parsePpm(const std::string& bytes, Rgb& out);
// The rectangle [x, y, w, h] (pixels, clipped to the image); empty / outside: the whole image.
Rgb crop(const Rgb& in, std::array<int, 4> rect);
// Box-filter downscale to at most maxWidth wide (never up).
Rgb fit(const Rgb& in, int maxWidth);
// PNG bytes; empty on failure.
std::string encodePng(const Rgb& in);
std::string base64(const std::string& bytes);
std::string unbase64(const std::string& b64); // the bytes (characters outside the alphabet are skipped)
// Decodes a base64 PNG / JPEG to RGBA8 scaled down (box) to at most maxSide pixels on its long side (never up). False: not an image.
bool decodeThumbnail(const std::string& base64Data, int maxSide, int& w, int& h, std::vector<unsigned char>& rgba);
// Pixels unlike the first one by more than 24 (summed channels): 0 means a flat image (a blank capture).
size_t litPixels(const Rgb& in);

} // namespace ou::agent
