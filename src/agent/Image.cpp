#include "agent/Image.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include <stb_image.h>
#include <stb_image_write.h>

namespace ou::agent {

std::string parsePpm(const std::string& b, Rgb& out) {
    size_t at = 0;
    auto token = [&]() -> std::string {
        while (at < b.size()) {
            if (b[at] == '#') { while (at < b.size() && b[at] != '\n') ++at; }
            else if (std::isspace(static_cast<unsigned char>(b[at]))) ++at;
            else break;
        }
        std::string t;
        while (at < b.size() && !std::isspace(static_cast<unsigned char>(b[at]))) t += b[at++];
        return t;
    };
    if (token() != "P6") return "not a P6 PPM";
    const int w = std::atoi(token().c_str()), h = std::atoi(token().c_str()), maxv = std::atoi(token().c_str());
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || maxv != 255) return "unsupported PPM header";
    ++at; // the single whitespace after maxval
    const size_t need = size_t(w) * size_t(h) * 3;
    if (b.size() < at + need) return "the PPM is cut short";
    out.w = w, out.h = h;
    out.px.assign(b.begin() + long(at), b.begin() + long(at + need));
    return "";
}

Rgb crop(const Rgb& in, std::array<int, 4> r) {
    const int x0 = std::clamp(r[0], 0, in.w), y0 = std::clamp(r[1], 0, in.h);
    const int x1 = std::clamp(r[0] + r[2], 0, in.w), y1 = std::clamp(r[1] + r[3], 0, in.h);
    if (x1 <= x0 || y1 <= y0) return in;
    Rgb o;
    o.w = x1 - x0, o.h = y1 - y0;
    o.px.resize(size_t(o.w) * size_t(o.h) * 3);
    for (int y = 0; y < o.h; ++y) std::memcpy(&o.px[size_t(y) * size_t(o.w) * 3], &in.px[(size_t(y0 + y) * size_t(in.w) + size_t(x0)) * 3], size_t(o.w) * 3);
    return o;
}

Rgb fit(const Rgb& in, int maxWidth) {
    if (in.w <= maxWidth || maxWidth < 1) return in;
    Rgb o;
    o.w = maxWidth, o.h = std::max(1, int(int64_t(in.h) * maxWidth / in.w));
    o.px.resize(size_t(o.w) * size_t(o.h) * 3);
    for (int y = 0; y < o.h; ++y) {
        const int sy0 = int(int64_t(y) * in.h / o.h), sy1 = std::max(sy0 + 1, int(int64_t(y + 1) * in.h / o.h));
        for (int x = 0; x < o.w; ++x) {
            const int sx0 = int(int64_t(x) * in.w / o.w), sx1 = std::max(sx0 + 1, int(int64_t(x + 1) * in.w / o.w));
            unsigned sum[3] = {0, 0, 0}, n = 0;
            for (int sy = sy0; sy < sy1; ++sy)
                for (int sx = sx0; sx < sx1; ++sx, ++n)
                    for (int c = 0; c < 3; ++c) sum[c] += in.px[(size_t(sy) * size_t(in.w) + size_t(sx)) * 3 + size_t(c)];
            for (int c = 0; c < 3; ++c) o.px[(size_t(y) * size_t(o.w) + size_t(x)) * 3 + size_t(c)] = static_cast<unsigned char>(sum[c] / n);
        }
    }
    return o;
}

std::string encodePng(const Rgb& in) {
    std::string out;
    const auto sink = [](void* ctx, void* data, int size) { static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), size_t(size)); };
    if (!stbi_write_png_to_func(sink, &out, in.w, in.h, 3, in.px.data(), in.w * 3)) return {};
    return out;
}

std::string base64(const std::string& s) {
    static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((s.size() + 2) / 3 * 4);
    for (size_t i = 0; i < s.size(); i += 3) {
        const unsigned v = (unsigned char)s[i] << 16 | (i + 1 < s.size() ? (unsigned char)s[i + 1] << 8 : 0) | (i + 2 < s.size() ? (unsigned char)s[i + 2] : 0);
        o += tab[v >> 18 & 63], o += tab[v >> 12 & 63], o += i + 1 < s.size() ? tab[v >> 6 & 63] : '=', o += i + 2 < s.size() ? tab[v & 63] : '=';
    }
    return o;
}

size_t litPixels(const Rgb& in) {
    if (in.px.size() < 3) return 0;
    size_t n = 0;
    for (size_t i = 3; i + 2 < in.px.size(); i += 3)
        n += std::abs(int(in.px[i]) - in.px[0]) + std::abs(int(in.px[i + 1]) - in.px[1]) + std::abs(int(in.px[i + 2]) - in.px[2]) > 24;
    return n;
}

} // namespace ou::agent

namespace ou::agent {

std::string unbase64(const std::string& b64) {
    std::string bytes;
    unsigned acc = 0;
    int bits = 0;
    for (const char ch : b64) {
        const char* p = std::strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", ch);
        if (!p || !ch) continue; // '=' and line breaks
        acc = (acc << 6) | unsigned(p - "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
        bits += 6;
        if (bits >= 8) bits -= 8, bytes += char((acc >> bits) & 0xFF);
    }
    return bytes;
}

bool decodeThumbnail(const std::string& b64, int maxSide, int& w, int& h, std::vector<unsigned char>& rgba) {
    const std::string bytes = unbase64(b64);
    int iw = 0, ih = 0, comp = 0;
    unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), &iw, &ih, &comp, 4);
    if (!px) return false;
    const float k = std::min(1.0f, float(maxSide) / float(std::max(iw, ih)));
    w = std::max(1, int(float(iw) * k)), h = std::max(1, int(float(ih) * k));
    rgba.assign(size_t(w) * h * 4, 0);
    for (int y = 0; y < h; ++y) {
        const int y0 = int(int64_t(y) * ih / h), y1 = std::max(y0 + 1, int(int64_t(y + 1) * ih / h));
        for (int x = 0; x < w; ++x) {
            const int x0 = int(int64_t(x) * iw / w), x1 = std::max(x0 + 1, int(int64_t(x + 1) * iw / w));
            unsigned sum[4] = {0, 0, 0, 0}, n = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx, ++n)
                    for (int c = 0; c < 4; ++c) sum[c] += px[(size_t(yy) * iw + xx) * 4 + c];
            for (int c = 0; c < 4; ++c) rgba[(size_t(y) * w + x) * 4 + c] = static_cast<unsigned char>(sum[c] / n);
        }
    }
    stbi_image_free(px);
    return true;
}

} // namespace ou::agent
