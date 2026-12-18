// The SP-16 screen's own pixels, without the plug-in around it. Prints a hash of the canvas after every frame of a
// long scenario (the steps running and stopped, every tab pressed and shown, parameters moving, forced and reopened
// frames, a padded stride and a smaller canvas); `make test` builds it twice, once with ANVIL_SP16_REFERENCE (every
// pixel drawn every frame, nothing reused) and compares the two outputs, so the frames are the same to the bit.
// It also checks the masthead's loop point: the step from its last frame back to its first is no larger than its
// largest step between two neighbouring frames, and the cycle's frame after its last is its first.
//   sp16_screen > hashes.txt   (exit 1 on a failed check)
#include "screen_sp16.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace anvil;

namespace
{
int failures = 0;
#define CHECK(c) do { if (! (c)) { ++failures; std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

std::atomic<float> values[paramCount];
constexpr int W = ScreenSp16::width, H = ScreenSp16::height;

uint32_t hashOf (const uint32_t* px, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ px[i]) * 16777619u;
    return h;
}

void scenario ()
{
    for (unsigned i = 0; i < paramCount; ++i)
        values[i] = paramTable[i].def;
    StepState state;
    static ScreenSp16 screen (values, state);
    static uint32_t px[W * H];
    sixteen_screen_rect_t dirty[1];
    hdui::Edits edits;
    uint32_t now = 1000;
    screen.paintV2 (px, W, H, W, now, true, dirty, 1);
    std::printf ("%08x\n", hashOf (px, W * H));
    for (int f = 1; f <= 2400; ++f)
    {
        now += 40;
        state.running = f > 400 && f < 1200;
        state.step = (f / 3) % 8;
        const int tab = (f / 97) % 6;
        const bool press = f % 97 == 0, release = f % 97 == 1;
        if (press)
            screen.touch (SIXTEEN_TOUCH_DOWN, 378 + tab * 72, 40, edits); // painted pressed, let go next frame
        if (release)
            screen.touch (SIXTEEN_TOUCH_UP, 378 + tab * 72, 40, edits);
        if (f % 131 == 0)
        {
            const Param& p = paramTable[f % paramCount];
            values[f % paramCount] = p.min + (p.max - p.min) * ((f % 7) / 7.f);
        }
        if (f == 1500)
        {
            screen.close ();
            screen.open ();
        }
        const uint32_t n = screen.paintV2 (px, W, H, W, now, f % 509 == 0, dirty, 1);
        std::printf ("%d %u %d %d %d %d %08x\n", f, n, dirty[0].x, dirty[0].y, dirty[0].width, dirty[0].height,
                     hashOf (px, W * H));
    }
    static uint32_t padded[(W + 13) * H];
    for (int f = 0; f < 40; ++f)
    {
        now += 40;
        screen.paintV2 (padded, W, H, W + 13, now, f == 0, dirty, 1);
        std::printf ("padded %d %08x\n", f, hashOf (padded, (W + 13) * H));
    }
    static uint32_t small[500 * 60];
    for (int f = 0; f < 40; ++f)
    {
        now += 40;
        screen.paintV2 (small, 500, 60, 500, now, f == 0, dirty, 1);
        std::printf ("small %d %08x\n", f, hashOf (small, 500 * 60));
    }
}

// One whole masthead cycle on a fresh screen, nothing else moving: frame k is masthead pose k.
void loopPoint ()
{
    for (unsigned i = 0; i < paramCount; ++i)
        values[i] = paramTable[i].def;
    StepState state;
    static ScreenSp16 screen (values, state);
    constexpr int frames = hdui::masthead::frames, rows = 76;
    std::vector<uint32_t> px (W * H);
    std::vector<std::vector<uint32_t>> mast (frames + 1);
    sixteen_screen_rect_t dirty[1];
    for (int f = 0; f <= frames; ++f)
    {
        screen.paintV2 (px.data (), W, H, W, 1000 + f * hdui::torus::frameMs, f == 0, dirty, 1);
        mast[f].assign (px.begin (), px.begin () + rows * W);
    }
    auto distance = [&] (int a, int b) {
        uint64_t sum = 0;
        for (int i = 0; i < rows * W; ++i)
            for (int shift : {0, 8, 16})
                sum += (uint64_t) std::abs (int ((mast[a][i] >> shift) & 255) - int ((mast[b][i] >> shift) & 255));
        return sum;
    };
    uint64_t largest = 0;
    for (int f = 0; f + 1 < frames; ++f)
        if (hdui::masthead::glintFrame (f) < 0 && hdui::masthead::glintFrame (f + 1) < 0)
            largest = std::max (largest, distance (f, f + 1));
    const uint64_t wrap = distance (frames - 1, 0);
    std::fprintf (stderr, "sp16 screen: masthead loop step %llu, largest other step %llu\n", (unsigned long long) wrap,
                  (unsigned long long) largest);
    CHECK (wrap > 0 && wrap <= largest);
    CHECK (mast[frames] == mast[0]);
}
} // namespace

int main ()
{
    scenario ();
    loopPoint ();
    return failures == 0 ? 0 : 1;
}
