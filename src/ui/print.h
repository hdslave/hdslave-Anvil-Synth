// Silver and violet inks and the moving contour plate behind the Anvil lettering.
#pragma once

#include "page.h"
#include <array>

namespace hdui::print
{
constexpr Ink mix (Ink a, Ink b, unsigned weight)
{
    constexpr Ink rb = 0x00ff00ff, g = 0x0000ff00;
    const unsigned other = 256 - weight;
    return 0xff000000 | ((((a & rb)*other + (b & rb)*weight) >> 8) & rb)
                      | ((((a & g)*other + (b & g)*weight) >> 8) & g);
}

struct Drift
{
    int left, top, wx, wy;
    float inkOffset;

    explicit Drift (float phase)
    {
        // The plate follows a small ellipse. Its generated margin covers the
        // full excursion plus the next sample used for subpixel interpolation.
        const float x = 4.f + 3.1f*std::sin (phase);
        const float y = 3.f + 2.2f*std::cos (phase);
        left = int (x);
        top = int (y);
        wx = int (256*(x-left));
        wy = int (256*(y-top));
        inkOffset = 10.f*std::sin (phase - .55f);
    }
};

// keep, when given, holds a row mask for each of the raster's columns (bit y: row y); the rest are left as they are.
template <size_t Pitch = sizeof (art::contours[0])>
inline void underprint (const Raster& r, int origin, const Drift& drift, const uint8_t (*plate)[Pitch] = art::contours,
                        const uint64_t* keep = nullptr)
{
    static constexpr auto inks = [] {
        std::array<Ink,193> ramp {};
        for (unsigned i = 0; i < ramp.size(); ++i)
            ramp[i] = mix (ink::bg, art::inks[2], i*256/192);
        return ramp;
    }();
    auto at = [](const uint8_t* row, unsigned u) { return (row[u >> 2] >> (2*(u & 3))) & 3u; }; // level, for u >= 0
    // A pixel's ink depends only on the four plate levels around it (two bits each) once the drift is fixed, so
    // the bilinear blend is worked out once for each of their 256 combinations.
    Ink blend[256];
    for (int i = 0; i < 256; ++i)
    {
        const int q = (i & 3)*(256-drift.wx) + ((i >> 2) & 3)*drift.wx;
        const int s = ((i >> 4) & 3)*(256-drift.wx) + ((i >> 6) & 3)*drift.wx;
        blend[i] = inks[(q*(256-drift.wy) + s*drift.wy + 512) >> 10];
    }
    for (int y = 0; y < 59; ++y)
    {
        const auto* a = plate[y + drift.top];
        const auto* b = plate[y + drift.top + 1];
        const unsigned u0 = unsigned (origin + drift.left); // never negative: the plates are cut with a margin
        unsigned upper = at (a,u0), lower = at (b,u0); // the levels at u, carried along the row
        Ink* row = r.px + y*r.w;
        for (int x = 0; x < r.w; ++x)
        {
            const unsigned u = u0 + unsigned (x);
            const unsigned upperNext = at (a,u+1), lowerNext = at (b,u+1);
            if (! keep || ((keep[x] >> y) & 1))
                row[x] = blend[upper | upperNext << 2 | lower << 4 | lowerNext << 6];
            upper = upperNext;
            lower = lowerNext;
        }
    }
}

template<size_t N>
inline Ink sampleInk (const Ink (&ramp)[N], float position)
{
    position = std::clamp (position, 0.f, float (N-1));
    const int left = int (position);
    return mix (ramp[left], ramp[std::min (left+1, int (N-1))], unsigned (256*(position-left)));
}
} // namespace hdui::print
