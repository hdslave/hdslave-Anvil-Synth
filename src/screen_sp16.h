#pragma once

// Body screen for sp16plugins hosts: org.sixteen.screen/2 (with dirty rectangles and clap.remote-controls) and
// org.sixteen.screen/1 (fixed 780 x 285 with knobs()). The MPC page (screen.h, three knobs) is a separate object and
// is not used here.

#include "screen.h"
#include "ui/sp16_canvas.h"

#include <clap/ext/remote-controls.h>
#include <sixteen/screen-v1.h>
#include <sixteen/screen.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace anvil
{
class ScreenSp16
{
    using Ink = hdui::Ink;

public:
    static constexpr int width = SIXTEEN_SCREEN_DEFAULT_WIDTH;
    static constexpr int height = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
    static constexpr uint32_t remotePageCount = 15; // 8 step pages (0..7) + 7 synth/seq banks (8..14)
    // Tab row. The tests press these centres: STEPS (378, 40), VCO (450, 40), MIX (522, 40).
    static constexpr int tabX = 344, tabY = 30, tabW = 68, tabH = 38, tabPitch = 72, tabRadius = 6;
    static constexpr int pillX = 705, pillY = 3, pillW = 67, pillH = 20, pillRadius = 5; // the RUN / STOP state
    static constexpr int laneLeft = 68, laneW = 87;
    static constexpr int stepGridBottom = height - 13;
    static constexpr int pitchZero = 159, pitchTravel = 24, velocityBottom = 254, velocityTravel = 33;

    ScreenSp16 (const std::atomic<float>* values, const StepState& state) : values (values), state (state) {}

    void open ()
    {
        painted = false;
        drag = Drag::None;
        dragId = hdui::noParam;
    }

    // Ends any in-progress touch drag (SPEC 9.7: no TOUCH_UP arrives after on_close). Returns its parameter id or noParam.
    uint32_t close ()
    {
        const uint32_t ended = draggingParam ();
        drag = Drag::None;
        dragId = hdui::noParam;
        painted = false;
        return ended;
    }

    uint32_t draggingParam () const
    {
        // Merely selecting a step must not open an automation gesture.
        if (drag == Drag::None || (drag == Drag::Step && dragAxis == Axis::Pending))
            return hdui::noParam;
        return dragId;
    }

    uint32_t currentPageId () const
    {
        switch (tab)
        {
            case Steps: return (uint32_t) picked;
            case Vco:   return 8u + (uint32_t) bankVco;
            case Mix:   return 10u;
            case Vcf:   return 11u;
            case Vca:   return 12u;
            case Seq:   return 13u + (uint32_t) bankSeq;
            default:    return 0u;
        }
    }

    static bool remotePage (uint32_t index, clap_remote_controls_page_t* out)
    {
        if (index >= remotePageCount || out == nullptr)
            return false;
        *out = {};
        out->page_id = index;
        for (uint32_t k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k)
            out->param_ids[k] = CLAP_INVALID_ID;
        if (index < 8)
        {
            std::snprintf (out->section_name, sizeof (out->section_name), "Steps");
            std::snprintf (out->page_name, sizeof (out->page_name), "STEP 0%u", index + 1);
            out->param_ids[0] = ParamId::pitch1 + index;
            out->param_ids[1] = ParamId::velocity1 + index;
            out->param_ids[2] = ParamId::cutoff;
            out->param_ids[3] = ParamId::resonance;
            out->param_ids[4] = ParamId::vcfDecay;
            out->param_ids[5] = ParamId::vcaDecay;
            return true;
        }
        struct Entry { int tab; int bank; const char* section; const char* name; };
        static constexpr Entry kPages[7] = {
            { Vco, 0, "Synth", "VCO 1/2" },
            { Vco, 1, "Synth", "VCO 2/2" },
            { Mix, 0, "Synth", "MIX" },
            { Vcf, 0, "Synth", "VCF" },
            { Vca, 0, "Synth", "VCA" },
            { Seq, 0, "Seq",   "SEQ 1/2" },
            { Seq, 1, "Seq",   "SEQ 2/2" },
        };
        const auto& e = kPages[index - 8];
        std::snprintf (out->section_name, sizeof (out->section_name), "%s", e.section);
        std::snprintf (out->page_name, sizeof (out->page_name), "%s", e.name);
        const auto& bank = banks[e.tab][e.bank];
        for (uint32_t k = 0; k < 6; ++k)
            out->param_ids[k] = bank.ids[k] == hdui::noParam ? CLAP_INVALID_ID : bank.ids[k];
        return true;
    }

    bool knobs (uint32_t ids[6], char tabName[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE]) const
    {
        if (tab == Steps)
        {
            ids[0] = ParamId::pitch1 + picked;
            ids[1] = ParamId::velocity1 + picked;
            ids[2] = ParamId::cutoff;
            ids[3] = ParamId::resonance;
            ids[4] = ParamId::vcfDecay;
            ids[5] = ParamId::vcaDecay;
            std::snprintf (tabName, SIXTEEN_SCREEN_V1_TAB_NAME_SIZE, "ANVIL - STEP 0%c", '1' + picked);
        }
        else
        {
            const int which = currentBank ();
            const auto& bank = banks[tab][which];
            std::copy_n (bank.ids, 6, ids);
            if (twoBanks ())
                std::snprintf (tabName, SIXTEEN_SCREEN_V1_TAB_NAME_SIZE, "ANVIL - %s %d/2", tabNames[tab], which + 1);
            else
                std::snprintf (tabName, SIXTEEN_SCREEN_V1_TAB_NAME_SIZE, "ANVIL - %s", tabNames[tab]);
        }
        return true;
    }

    bool turn (int delta)
    {
        if (delta == 0)
            return false;
        if (tab == Steps)
        {
            const int next = std::clamp (picked + delta, 0, 7);
            if (next == picked)
                return false;
            picked = next;
            return true;
        }
        if (tab == Vco || tab == Seq)
        {
            int& bank = tab == Vco ? bankVco : bankSeq;
            const int next = delta > 0 ? 1 : 0;
            if (next == bank)
                return false;
            bank = next;
            return true;
        }
        return false;
    }

    bool push (hdui::Edits& out)
    {
        if (tab == Steps)
        {
            out.press (auditionId + (uint32_t) picked);
            flashBtn = 1;
            flashFrames = 8;
            return true;
        }
        if (tab == Vco || tab == Seq)
        {
            int& bank = tab == Vco ? bankVco : bankSeq;
            bank ^= 1;
            return true;
        }
        return false;
    }

    // The tab at this point, or -1.
    static int tabAt (int x, int y)
    {
        if (y < tabY || y >= tabY + tabH || x < tabX || (x - tabX) % tabPitch >= tabW)
            return -1;
        const int slot = (x - tabX) / tabPitch;
        return slot < TabCount ? slot : -1;
    }

    bool touch (int phase, int x, int y, hdui::Edits& out)
    {
        if (phase == SIXTEEN_TOUCH_UP || phase == SIXTEEN_TOUCH_MOVE)
        {
            if (drag == Drag::None)
                return false;
            moveParameter (x, y, out);
            if (phase == SIXTEEN_TOUCH_UP)
                drag = Drag::None;
            return true;
        }
        if (phase != SIXTEEN_TOUCH_DOWN)
            return false;
        drag = Drag::None;

        if (const int slot = tabAt (x, y); slot >= 0)
        {
            if (tab == slot && (slot == Vco || slot == Seq))
                (slot == Vco ? bankVco : bankSeq) ^= 1;
            else
                tab = slot;
            return true;
        }

        if (tab == Steps && hitButton (x, y, out))
            return true;

        if (tab == Steps && x >= laneLeft && x < laneLeft + 8 * laneW && y >= 108 && y < stepGridBottom)
        {
            const int i = (x - laneLeft) / laneW;
            if (i >= 0 && i < 8)
            {
                picked = i;
                // The number is a selection handle. The bar and its value share a relative drag.
                if (y >= 132 && y < 212)
                    beginDrag (Drag::Step, ParamId::pitch1 + i, x, y);
                else if (y > 212)
                    beginDrag (Drag::Step, ParamId::velocity1 + i, x, y);
                return true;
            }
        }

        if (tab != Steps && touchBank (x, y))
            return true;
        if (hasStepDetail ())
            for (int k = 0; k < 2; ++k)
                if (detailRect (k).contains (x, y))
                {
                    beginDrag (Drag::Step, (k == 0 ? ParamId::pitch1 : ParamId::velocity1) + picked, x, y);
                    return true;
                }

        if (tab != Steps && x >= 572 && x < 764 && y >= 104 && y < 170)
        {
            const int i = (x - 572) / 24;
            if (i >= 0 && i < 8)
            {
                picked = i;
                return true;
            }
        }
        return false;
    }

    bool paint (uint32_t* pixels, int stride, uint32_t now, bool force)
    {
        sixteen_screen_rect_t dirty[1];
        return paintV2 (pixels, width, height, stride, now, force, dirty, 1) > 0;
    }

    uint32_t paintV2 (uint32_t* pixels, int w, int h, int stride, uint32_t now, bool force,
                      sixteen_screen_rect_t* dirty, uint32_t maxDirty)
    {
        if (pixels == nullptr || w <= 0 || h <= 0 || stride < w)
            return 0;
        if (maxDirty == 0 || dirty == nullptr)
        {
            if (force)
                painted = false;
            return 0;
        }
        step = std::clamp (state.step.load (std::memory_order_relaxed), 0, 7);
        running = state.running.load (std::memory_order_relaxed);
        if (! painted)
            motionStart = now;
        const uint64_t tick = (uint64_t) (now - motionStart) / hdui::torus::frameMs;
        const int pose = (int) (tick % hdui::masthead::frames);
        const int glint = hdui::masthead::glintFrame (tick);

        bool moved = false;
        for (unsigned i = 0; i < paramCount; ++i)
        {
            const float v = values[i].load (std::memory_order_relaxed);
            if (! painted || v != sampled[i])
                moved = true;
            sampled[i] = v;
        }
        const int flashWas = flashFrames;
        if (flashFrames > 0)
            --flashFrames;

        const bool full = force || ! painted;
        const int lenNow = length ();
        const bool runParamNow = value (ParamId::run) >= 0.5f;
        const bool drawMast = full || pose != lastPose || glint != lastGlint;
        const bool drawHeader = full || tab != shownTab || picked != shownPicked || bankVco != shownVco
                                || bankSeq != shownSeq || step != shownStep || running != shownRunning
                                || lenNow != shownLength || runParamNow != shownRunParam;
        const uint32_t held = draggingParam ();
        const bool drawPage = full || held != shownHeld || moved || step != shownStep || running != shownRunning
                              || tab != shownTab || bankVco != shownVco || bankSeq != shownSeq
                              || picked != shownPicked || flashWas > 0;
        if (! drawMast && ! drawHeader && ! drawPage)
            return 0;

        if (drawMast)
            composeMast (pose, glint);
        Canvas canvas {pixels, w, h, stride};
        const bool paintTop = drawMast || drawHeader;
        if (full)
            canvas.box (0, 0, w, h, sp16::base);
        if (paintTop)
        {
            paintMast (canvas);
            chrome (canvas);
        }
        if (drawPage)
        {
            if (h > mastHeight + 1)
            {
                canvas.box (0, mastHeight + 1, w, h - mastHeight - 1, sp16::base);
                body (canvas);
            }
            shownHeld = held;
            shownStep = step;
            shownRunning = running;
            shownTab = tab;
            shownVco = bankVco;
            shownSeq = bankSeq;
            shownPicked = picked;
            shownLength = lenNow;
            shownRunParam = runParamNow;
        }
        lastPose = pose;
        lastGlint = glint;
        painted = true;

        if (full || (paintTop && drawPage))
        {
            dirty[0] = { 0, 0, (uint16_t) w, (uint16_t) h };
            return 1;
        }
        if (paintTop)
        {
            const int topH = std::min (h, mastHeight + 1);
            dirty[0] = { 0, 0, (uint16_t) w, (uint16_t) topH };
            return 1;
        }
        if (h > mastHeight + 1)
        {
            dirty[0] = { 0, (int16_t) (mastHeight + 1), (uint16_t) w, (uint16_t) (h - mastHeight - 1) };
            return 1;
        }
        return 0;
    }

private:
    enum Tab { Steps = 0, Vco, Mix, Vcf, Vca, Seq, TabCount };
    enum class Drag { None, Step, Parameter };
    enum class Axis { Pending, Horizontal, Vertical };
    inline static constexpr const char* tabNames[] = { "STEPS", "VCO", "MIX", "VCF", "VCA", "SEQ" };

    using Canvas = sp16::Canvas;

    const std::atomic<float>* values;
    const StepState& state;
    float sampled[paramCount] {};
    static constexpr int mastHeight = 76;
    static constexpr int artWidth = hdui::art::sp16ArtWidth, artHeight = 59; // Row 59 of the MPC tile is its own separator.
    Ink mastTile[160 * (artHeight + 1)];
    static constexpr int titleInset = hdui::art::sp16TitleInset;
    Ink mastArt[artHeight][artWidth + titleInset];
    // Where each canvas column of the masthead samples the art (8.8 fixed point) and how far it fades to the base.
    struct Sample { int sx; unsigned fade; };
    static constexpr std::array<Sample, width> xMap = [] {
        auto ease = [](float t) {
            t = std::clamp (t, 0.f, 1.f);
            return t * t * (3.f - 2.f * t);
        };
        std::array<Sample, width> samples {};
        for (int x = 0; x < width; ++x)
        {
            const int artX = x - titleInset;
            const int sx = titleInset * 256 + artX * (artWidth - 1) * 256 / (width - 1);
            const float fade = .72f * ease ((artX - 239.f) / 178.f) + .12f * ease ((artX - 417.f) / 362.f);
            samples[x] = {sx, (unsigned) (fade * 256.f + .5f)};
        }
        return samples;
    }();
    static constexpr int fadeStart = [] { // the first canvas column that fades; none before it does
        int x = 0;
        while (x < width && xMap[x].fade == 0) ++x;
        for (int after = x; after < width; ++after)
            if (xMap[after].fade == 0) return 0; // a gap in the fade: fade (or not) column by column everywhere
        return x;
    }();
    static constexpr int artRowOf (int y) { return y * (artHeight - 1) * 256 / (mastHeight - 1); } // 8.8 fixed point

    // What a masthead frame needs to draw. The chrome paints its tabs and status pill opaque over the masthead, so
    // the canvas pixels under them (shown leaves them out) and the art pixels only they sample are never seen. The
    // lettering is drawn last in its column, so its pixels are the same in every frame: after the first frame they
    // stay in mastArt. keep holds, for each mastArt column, the rows still drawn every frame (bit y: row y): those
    // seen and not lettering, and the glint's box, which is drawn over the lettering.
#ifdef ANVIL_SP16_REFERENCE // tests/sp16_screen.cpp: every pixel drawn every frame, nothing reused, to compare against
    static constexpr bool reference = true;
#else
    static constexpr bool reference = false;
#endif
    struct Run { int16_t from, to; };
    struct Runs
    {
        static constexpr int capacity = 16;
        Run runs[capacity] {};
        int count = 0;
        const Run* begin () const { return runs; }
        const Run* end () const { return runs + count; }
    };
    struct Cull
    {
        Runs shown[mastHeight];       // canvas columns painted on each masthead row
        Runs across[artHeight];       // canvas columns each art row is stretched across
        uint64_t keep[artWidth + titleInset] {};
    };
    // The wire's 160 poses, each traced the first time it is drawn (about 1.2 MB in all, shared by every Anvil
    // screen): the trace depends on the pose alone, and is most of the ring's cost.
    static const hdui::torus::Trace& traced (int pose, float phase)
    {
        static hdui::torus::Trace poses[hdui::torus::frames];
        static bool done[hdui::torus::frames];
        if (reference || ! done[pose])
        {
            hdui::torus::trace (poses[pose], phase);
            done[pose] = true;
        }
        return poses[pose];
    }

    // The cloth's wave at every art column for each of the 160 poses, worked out the first time a pose is drawn
    // (about 0.95 MB, shared like the wire's): on the unit each is a sine and a cosine from the C library, in software.
    using Waves = std::array<hdui::masthead::Wave, std::size (hdui::art::ribbon)>;
    static const hdui::masthead::Wave* waves (int pose, float phase)
    {
        static Waves poses[hdui::torus::frames];
        static bool done[hdui::torus::frames];
        if (reference || ! done[pose])
        {
            for (int x = 0; x < int (poses[pose].size ()); ++x)
                poses[pose][x] = hdui::masthead::waveAt (phase, x);
            done[pose] = true;
        }
        return poses[pose].data ();
    }

    static Runs runsOf (const bool* on, int n)
    {
        Runs out;
        for (int x = 0; x < n;)
        {
            if (! on[x]) { ++x; continue; }
            int to = x;
            while (to < n && on[to]) ++to;
            if (out.count == Runs::capacity) // more gaps than expected: draw the whole row, which is never wrong
                return Runs { { { 0, (int16_t) n } }, 1 };
            out.runs[out.count++] = { (int16_t) x, (int16_t) to };
            x = to;
        }
        return out;
    }
    static const Cull& cull ()
    {
        static const Cull built = [] {
            Cull m;
            static bool hidden[mastHeight][width];
            // The opaque part of Canvas::rounded, one pixel narrower on the curved rows so that rounding in its
            // square root can never make it claim a pixel the chrome only blends.
            auto opaque = [](int x, int y, int wide, int high, int radius) {
                const int r = std::min ({radius, wide / 2, high / 2});
                auto span = [&](int row, int inset) {
                    if (row < 0 || row >= mastHeight) return;
                    for (int i = std::max (0, x + inset); i < std::min (width, x + wide - inset); ++i)
                        hidden[row][i] = true;
                };
                for (int row = y + r; row < y + high - r; ++row)
                    span (row, 0);
                for (int j = 0; j < r; ++j)
                {
                    const float dy = r - j - 0.5f;
                    const int inset = hdui::ceilInt (r - std::sqrt (r * r - dy * dy)) + 1;
                    span (y + j, inset);
                    span (y + high - 1 - j, inset);
                }
            };
            for (int i = 0; i < TabCount && ! reference; ++i)
                opaque (tabX + i * tabPitch, tabY, tabW, tabH, tabRadius);
            if (! reference)
                opaque (pillX, pillY, pillW, pillH, pillRadius);

            static bool needed[artHeight][artWidth + titleInset], across[artHeight][width];
            for (int y = 0; y < mastHeight; ++y)
            {
                bool shown[width];
                const int sy = artRowOf (y), upper = sy >> 8, lower = std::min (upper + 1, artHeight - 1);
                for (int x = 0; x < width; ++x)
                {
                    shown[x] = ! hidden[y][x];
                    if (! shown[x]) continue;
                    const int left = xMap[x].sx >> 8, right = std::min (left + 1, artWidth + titleInset - 1);
                    for (int row : {upper, lower})
                    {
                        needed[row][left] = needed[row][right] = true;
                        across[row][x] = true;
                    }
                }
                m.shown[y] = runsOf (shown, width);
            }
            for (int row = 0; row < artHeight; ++row)
                m.across[row] = runsOf (across[row], width);

            // The lettering's art column x lands in mastArt column titleInset + 1 + x (masthead::draw's dx).
            const int glintLeft = titleInset + 160 + hdui::masthead::glintX - hdui::masthead::glintReachX;
            const int glintRight = titleInset + 160 + hdui::masthead::glintX + hdui::masthead::glintReachX;
            for (int col = 0; col < artWidth + titleInset; ++col)
            {
                const uint64_t letters = reference ? 0 : hdui::masthead::letterRows (col - titleInset - 1);
                for (int row = 0; row < artHeight; ++row)
                {
                    const bool glintBox = col >= glintLeft && col <= glintRight
                                          && std::abs (row - hdui::masthead::glintY) <= hdui::masthead::glintReachY;
                    const bool lettering = (letters >> row) & 1;
                    if (needed[row][col] && (! lettering || glintBox))
                        m.keep[col] |= uint64_t (1) << row;
                }
            }
            return m;
        }();
        return built;
    }

    int tab = Steps, bankVco = 0, bankSeq = 0, picked = 0;
    int step = 0;
    bool running = false, painted = false;
    Drag drag = Drag::None;
    uint32_t dragId = hdui::noParam, shownHeld = hdui::noParam;
    Axis dragAxis = Axis::Pending;
    int dragX = 0, dragY = 0, dragUsed = 0;
    int flashBtn = 0, flashFrames = 0;
    uint32_t motionStart = 0;
    bool mastReady = false; // mastArt holds a whole frame, lettering included
    int lastPose = -1, lastGlint = -2;
    int shownStep = -1, shownTab = -1, shownVco = -1, shownSeq = -1, shownPicked = -1, shownLength = -1;
    bool shownRunning = false, shownRunParam = false;

    float value (uint32_t id) const
    {
        const int index = paramIndex (id);
        return index < 0 ? 0.f : values[index].load (std::memory_order_relaxed);
    }
    TextContext context () const
    {
        TextContext c;
        c.quantize = value (ParamId::quantize);
        return c;
    }
    void textOf (uint32_t id, char* buf, int size) const
    {
        const int index = paramIndex (id);
        if (index < 0)
        {
            std::snprintf (buf, (size_t) size, "-");
            return;
        }
        formatParam (paramTable[index], value (id), buf, (uint32_t) size, context ());
    }
    struct Bank
    {
        const char* heading;
        uint32_t ids[6];
    };
    // In encoder order. Drawing, hit testing and the hardware strip use the same bindings.
    inline static constexpr Bank banks[TabCount][2] = {
        {}, // Steps has a pitch/velocity pair for the selected lane.
        {{"Oscillators", {ParamId::vco1Freq, ParamId::vco1EgAmt, ParamId::vco1Wave, ParamId::vco2Freq, ParamId::vco2EgAmt, ParamId::vco2Wave}},
         {"Modulation & sync", {ParamId::vcoDecay, ParamId::fmAmt, ParamId::egFmAmt, ParamId::seqPitchMod, ParamId::hardSync, hdui::noParam}}},
#ifdef ANVIL_SP16
        {{"Mixer & output", {ParamId::vco1Level, ParamId::noiseLevel, ParamId::vco2Level, ParamId::noiseColor, ParamId::outputBoost, hdui::noParam}}},
#else
        {{"Source mixer", {ParamId::vco1Level, ParamId::noiseLevel, ParamId::vco2Level, ParamId::noiseColor, hdui::noParam, hdui::noParam}}},
#endif
        {{"Ladder filter", {ParamId::cutoff, ParamId::resonance, ParamId::vcfMode, ParamId::vcfDecay, ParamId::vcfEgAmt, ParamId::noiseVcfMod}}},
        {{"Amplifier & patch", {ParamId::vcaEg, ParamId::vcaDecay, ParamId::volume, ParamId::velCutoff, ParamId::pitchCutoff, ParamId::vcfEgVco2}}},
        {{"Clock & groove", {ParamId::clockDiv, ParamId::length, ParamId::swing, ParamId::direction, ParamId::chance, ParamId::ratchet}},
         {"Scale & note control", {ParamId::quantize, ParamId::noteMode, ParamId::run, hdui::noParam, hdui::noParam, hdui::noParam}}},
    };
    bool twoBanks () const { return tab == Vco || tab == Seq; }
    int currentBank () const { return tab == Vco ? bankVco : (tab == Seq ? bankSeq : 0); }

    struct Rect
    {
        int x, y, w, h;
        bool contains (int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    };
    bool hasStepDetail () const { return tab == Vcf || tab == Vca || tab == Seq; }
    static constexpr Rect detailRect (int k) { return {570 + k * 100, 214, 96, 59}; }
    struct BankLayout
    {
        Rect area;
        int count;
        bool compact;

        Rect card (int i) const
        {
            constexpr int gap = 3;
            const int columns = compact ? count : (count + 1) / 2;
            const int col = i % columns, rows = compact ? 1 : 2;
            const int inner = area.w - 12 + gap;
            const int across = i < columns ? columns : count - columns;
            const int left = col * inner / across, right = (col + 1) * inner / across - gap;
            const int h = (area.h - 32 - (rows - 1) * gap) / rows;
            return {area.x + 6 + left, area.y + 27 + (i / columns) * (h + gap), right - left, h};
        }
    };
    BankLayout bankLayout (int which) const
    {
        const auto& bank = banks[tab][which];
        int count = 0;
        while (count < 6 && bank.ids[count] != hdui::noParam) ++count;
        return {{8, 82 + which * 101, 548, twoBanks () ? 96 : 197}, count, twoBanks ()};
    }
    bool touchBank (int x, int y)
    {
        for (int which = 0; which < (twoBanks () ? 2 : 1); ++which)
        {
            const auto layout = bankLayout (which);
            if (! layout.area.contains (x, y)) continue;
            const bool switched = which != currentBank ();
            if (tab == Vco) bankVco = which;
            if (tab == Seq) bankSeq = which;
            for (int i = 0; i < layout.count; ++i)
            {
                if (! layout.card (i).contains (x, y)) continue;
                beginDrag (Drag::Parameter, banks[tab][which].ids[i], x, y);
                return true;
            }
            return switched;
        }
        return false;
    }

    void beginDrag (Drag kind, uint32_t id, int x, int y)
    {
        drag = kind;
        dragId = id;
        dragAxis = Axis::Pending;
        dragX = x;
        dragY = y;
        dragUsed = 0;
    }

    void moveParameter (int x, int y, hdui::Edits& out)
    {
        x = std::clamp (x, 0, width - 1);
        y = std::clamp (y, 0, height - 1);
        const int dx = x - dragX, up = dragY - y;
        const bool lane = drag == Drag::Step;
        const auto& p = paramTable[paramIndex (dragId)];
        const bool stepped = p.kind != Kind::continuous;
        // A tap on a stepped card only picks its bank: a finger may drift 25 pixels before the value steps.
        const int slop = lane ? 10 : stepped ? 25 : 0;
        if (dragAxis == Axis::Pending)
        {
            if (std::max (std::abs (dx), std::abs (up)) < std::max (slop + 1, 4)) return;
            dragAxis = std::abs (dx) > std::abs (up) ? Axis::Horizontal : Axis::Vertical;
        }
        // Keep the dead zone centred on touch-down, including when dragging back to the start.
        const int offset = dragAxis == Axis::Horizontal ? dx : up;
        const int travel = offset - std::clamp (offset, -slop, slop) - dragUsed;
        const float current = value (dragId);
        // Retain sub-detent travel for stepped controls. Read the current value on each move
        // so a hardware turn during this gesture is included in the next adjustment.
        constexpr int pixelsPerDetent = 12;
        // Step pitch covers ten octaves, so give a semitone three pixels. Velocity spans 160.
        const float span = lane ? (p.unit == Unit::semitones ? 360.f : 160.f) : 128.f;
        const float delta = stepped ? (float) (travel / pixelsPerDetent) : travel * (p.max - p.min) / span;
        const float next = clampParam (p, current + delta);
        const bool atLimit = (travel < 0 && next == p.min) || (travel > 0 && next == p.max);
        dragUsed += stepped && ! atLimit ? (travel / pixelsPerDetent) * pixelsPerDetent : travel;
        if (next != current) out.set (dragId, next);
    }
    bool hitButton (int x, int y, hdui::Edits& out)
    {
        if (y < 79 || y >= 104)
            return false;
        if (x >= 536 && x < 648)
        {
            out.press (auditionId + (uint32_t) picked);
            flashBtn = 1;
            flashFrames = 8;
            return true;
        }
        if (x >= 654 && x < 710)
        {
            out.press (ParamId::trigger);
            flashBtn = 2;
            flashFrames = 8;
            return true;
        }
        if (x >= 716 && x < 772)
        {
            out.press (ParamId::advance);
            flashBtn = 3;
            flashFrames = 8;
            return true;
        }
        return false;
    }

    void composeMast (int pose, int glint)
    {
        const float cycle = float (pose % hdui::torus::frames) / hdui::torus::frames;
        const float phase = cycle * hdui::torus::tau;
        const float travel = 2.f * cycle;
        const hdui::print::Drift drift (pose * hdui::torus::tau / hdui::masthead::frames);
        // After the first frame only the kept pixels are drawn (see Cull): the rest are either the lettering, the same
        // in every frame and already in mastArt, or hidden under the chrome's opaque tabs and never shown.
        const uint64_t* keep = mastReady && ! reference ? cull ().keep : nullptr;
        const hdui::masthead::Wave* wave = waves (pose % hdui::torus::frames, phase);
        // Compose at the artwork's authored coordinates so the cloth, wire and glint stay registered.
        for (int origin = 0; origin < artWidth;)
        {
            const int tileW = origin == 160 ? 80 : std::min (160, artWidth - origin);
            const uint64_t* kept = keep ? keep + titleInset + origin : nullptr;
            hdui::Raster r {mastTile, tileW, artHeight + 1};
            std::fill_n (mastTile + artHeight * tileW, tileW, hdui::ink::bg);
            if (origin < hdui::art::sp16TailOrigin)
                hdui::print::underprint (r, origin, drift, hdui::art::contours, kept);
            else
                hdui::print::underprint (r, origin - hdui::art::sp16TailOrigin, drift, hdui::art::sp16ContourTail, kept);
            if (origin == 160)
            {
                const hdui::torus::Trace& wire = traced (pose % hdui::torus::frames, phase);
                hdui::torus::printMesh (r, wire.mesh, drift.inkOffset);
                hdui::masthead::draw (r, origin, phase, travel, drift.inkOffset, &wire.outlet, kept, wave);
                hdui::masthead::drawGlint (r, glint);
            }
            else
                hdui::masthead::draw (r, origin, phase, travel, drift.inkOffset, nullptr, kept, wave);
            if (! kept)
                for (int y = 0; y < artHeight; ++y)
                    std::copy_n (mastTile + y * tileW, tileW, mastArt[y] + titleInset + origin);
            else // the kept pixels alone, a column at a time from its mask (in 32-bit halves: cheap on 32-bit ARM)
                for (int x = 0; x < tileW; ++x)
                    for (int half = 0; half < 2; ++half)
                        for (uint32_t left = uint32_t (kept[x] >> (32 * half)); left; left &= left - 1)
                        {
                            const int y = 32 * half + __builtin_ctz (left);
                            mastArt[y][titleInset + origin + x] = mastTile[y * tileW + x];
                        }
            origin += tileW;
        }
        // The original crop begins one column before its first printed check.
        // Fill that column and the newly exposed left edge with the incoming fold.
        constexpr int leadWidth = int (std::size (hdui::art::sp16RibbonLead));
        static_assert (leadWidth == titleInset + 1);
        hdui::Raster lead {mastTile, leadWidth, artHeight};
        hdui::print::underprint (lead, 0, drift, hdui::art::sp16ContourLead);
        for (int x = 0; x < leadWidth; ++x)
            hdui::masthead::ribbonColumn (lead, x, x - leadWidth, hdui::art::sp16RibbonLead[x],
                                          phase, travel, drift.inkOffset, nullptr);
        for (int y = 0; y < artHeight; ++y)
            std::copy_n (mastTile + y * leadWidth, leadWidth, mastArt[y]);
        mastReady = true;
    }

    void paintMast (Canvas& c) const
    {
        const int maxY = std::min (mastHeight, c.h);
        const int maxX = std::min (width, c.w);
        const Cull& m = cull ();
        // Each art row is stretched across once and kept for the canvas rows it lies under or over (the art's 59
        // rows fill 76): the same blends as taking both rows' neighbours for every pixel, a third fewer of them.
        Ink across[2][width];
        int held[2] = {-1, -1};
        auto stretched = [&] (int artRow) -> const Ink* {
            int slot = held[0] == artRow ? 0 : (held[1] == artRow ? 1 : -1);
            if (slot < 0)
            {
                slot = held[0] < held[1] ? 0 : 1; // the older row: canvas rows only ever move down the art
                held[slot] = artRow;
                const Ink* art = mastArt[artRow];
                Ink* out = across[slot];
                for (const Run& run : m.across[artRow])
                {
                    const int end = std::min (int (run.to), width); // a local bound, so the loop is vectorized
                    for (int x = run.from; x < end; ++x)
                    {
                        const int sx = xMap[x].sx, left = sx >> 8, right = std::min (left + 1, artWidth + titleInset - 1);
                        out[x] = hdui::print::mix (art[left], art[right], sx & 255);
                    }
                }
            }
            return across[slot];
        };
        for (int y = 0; y < maxY; ++y)
        {
            const int sy = artRowOf (y);
            const Ink* upper = stretched (sy >> 8);
            const Ink* lower = stretched (std::min ((sy >> 8) + 1, artHeight - 1));
            Ink* row = c.px + y * c.stride;
            for (const Run& run : m.shown[y]) // the chrome's opaque tabs are painted over the rest
            {
                const int end = std::min (int (run.to), maxX);
                int x = run.from;
                for (; x < std::min (end, fadeStart); ++x) // no fade yet: the colour itself
                    row[x] = hdui::print::mix (upper[x], lower[x], sy & 255);
                for (; x < end; ++x)
                    row[x] = hdui::print::mix (hdui::print::mix (upper[x], lower[x], sy & 255), sp16::base, xMap[x].fade);
            }
        }
    }

    int length () const { return std::clamp ((int) std::lround (value (ParamId::length)), 1, 8); }
    bool playing () const { return running && value (ParamId::run) >= 0.5f; }

    void chrome (Canvas& c) const
    {
        using namespace sp16;
        char head[32];
        if (tab == Steps)
            std::snprintf (head, sizeof head, "Step %02d", picked + 1);
        else if (tab == Vco || tab == Seq)
            std::snprintf (head, sizeof head, "%s   %d / 2", tabNames[tab], 1 + (tab == Vco ? bankVco : bankSeq));
        else
            std::snprintf (head, sizeof head, "%s", tabNames[tab]);
        c.text (tabX + 3, 7, head, white, Control);

        const bool live = playing ();
        const int len = length ();
        for (int i = 0; i < 8; ++i)
            c.rounded (565 + i * 8, 11, 6, 5, 2, i == step && i < len ? (live ? lime : lilac) : (i < len ? rail : panel));
        char pos[32];
        std::snprintf (pos, sizeof pos, "%02d / %02d", step + 1, len);
        c.text (638, 8, pos, secondary);
        const char* stateText = value (ParamId::run) < 0.5f ? "STOP" : (live ? "RUN" : "ARMED");
        c.rounded (pillX, pillY, pillW, pillH, pillRadius, live ? lime : tile);
        c.center (pillX, 8, pillW, stateText, live ? base : secondary);

        for (int i = 0; i < TabCount; ++i)
        {
            const int x = tabX + i * tabPitch;
            const bool on = i == tab;
            c.rounded (x, tabY, tabW, tabH, tabRadius, on ? lime : tile);
            c.center (x, tabY + 12, tabW, tabNames[i], on ? base : secondary, Control);
            if (i == Vco || i == Seq)
            {
                const int bank = i == Vco ? bankVco : bankSeq;
                for (int j = 0; j < 2; ++j)
                    c.rounded (x + 25 + j * 10, tabY + 30, 8, 2, 1,
                               j == bank ? (on ? base : violet) : (on ? 0xff92b324 : rail));
            }
        }
        c.box (0, mastHeight, width, 1, rule);
    }

    static const char* panelName (const Param& p)
    {
        switch (p.id)
        {
            case ParamId::vco1Freq: return "Osc 1 freq";
            case ParamId::vco1EgAmt: return "Osc 1 EG";
            case ParamId::vco1Wave: return "Osc 1 wave";
            case ParamId::vco2Freq: return "Osc 2 freq";
            case ParamId::vco2EgAmt: return "Osc 2 EG";
            case ParamId::vco2Wave: return "Osc 2 wave";
            case ParamId::fmAmt: return "FM amount";
            case ParamId::egFmAmt: return "EG to FM";
            case ParamId::seqPitchMod: return "Pitch mod";
            case ParamId::noiseVcfMod: return "Noise to filter";
            default: return p.name;
        }
    }

    static void dial (Canvas& c, int cx, int cy, float u, bool bipolar)
    {
        using namespace sp16;
        struct Point { float x, y; };
        constexpr int segments = 32;
        static const auto arc = [] {
            std::array<Point, segments + 1> points {};
            for (int i = 0; i <= segments; ++i)
            {
                const float a = (0.375f + 0.75f * i / segments) * hdui::torus::tau;
                points[i] = {std::cos (a), std::sin (a)};
            }
            return points;
        }();
        const int stop = (int) std::lround (u * segments), start = bipolar ? segments / 2 : 0;
        for (int i = 0; i < segments; ++i)
        {
            const Ink colour = i >= std::min (start, stop) && i < std::max (start, stop) ? lilac : rail;
            c.line (cx + 14 * arc[i].x, cy + 14 * arc[i].y, cx + 14 * arc[i + 1].x, cy + 14 * arc[i + 1].y, 2.5f, colour);
        }
        const auto at = arc[stop];
        c.line (cx + 4 * at.x, cy + 4 * at.y, cx + 10 * at.x, cy + 10 * at.y, 2.5f, white);
    }

    static void choices (Canvas& c, int x, int y, int w, int count, int selected, Ink accent)
    {
        for (int i = 0; i < count; ++i)
        {
            const int left = i * w / count;
            c.rounded (x + left, y, (i + 1) * w / count - left - 2, 5, 2, i == selected ? accent : sp16::rail);
        }
    }

    void card (Canvas& c, int x, int y, int w, int h, int knob, uint32_t id, bool active, bool compact) const
    {
        using namespace sp16;
        const auto& p = paramTable[paramIndex (id)];
        const float v = value (id);
        const float u = std::clamp ((v - p.min) / (p.max - p.min), 0.f, 1.f);
        const bool bipolar = p.min < 0.f;
        char readout[32], key[3] = { 'K', (char) ('1' + knob), 0 };
        formatParam (p, v, readout, sizeof readout, context ());
        const bool held = drag == Drag::Parameter && dragId == id;
        c.rounded (x, y, w, h, 5, held ? selection : (active ? tile : panel));
        c.text (x + 8, y + 6, panelName (p), active ? secondary : muted, compact ? Label : Control);
        if (compact)
        {
            const auto size = Canvas::measure (readout, Control) <= w - 14 ? Control : Label;
            c.text (x + 8, y + 24, readout, active ? white : secondary, size);
            c.text (x + 8, y + h - 15, key, active ? lilac : muted);
            const int left = x + 30, span = w - 38, mid = bipolar ? span / 2 : 0;
            if (p.kind == Kind::choice)
            {
                choices (c, left, y + h - 11, span, (int) p.max + 1, (int) std::lround (v), active ? lilac : secondary);
                return;
            }
            const int at = (int) std::lround (u * (span - 1));
            c.rounded (left, y + h - 10, span, 3, 1, rail);
            c.box (left + std::min (at, mid), y + h - 10, std::abs (at - mid), 3, active ? violet : muted);
            c.rounded (left + at - 1, y + h - 12, 3, 7, 1, active ? lilac : secondary);
        }
        else
        {
            c.right (x + w - 9, y + 7, key, lilac);
            c.text (x + 9, y + h - 33, readout, white, Value);
            if (p.kind == Kind::choice)
                choices (c, x + w - 41, y + h - 25, 32, (int) p.max + 1, (int) std::lround (v), lilac);
            else
                dial (c, x + w - 24, y + h - 23, u, bipolar);
        }
    }

    void bankBox (Canvas& c, int which) const
    {
        using namespace sp16;
        const auto& bank = banks[tab][which];
        const auto layout = bankLayout (which);
        const auto [x, y, w, h] = layout.area;
        const bool active = which == currentBank ();
        c.rounded (x, y, w, h, 7, active ? panel : shade);
        c.rounded (x + 8, y + 8, 3, 12, 1, active ? lime : violet);
        c.text (x + 18, y + 7, bank.heading, active ? white : secondary, Control);
        if (layout.compact)
            c.right (x + w - 9, y + 9, active ? "EDITING" : "TAP TO EDIT", active ? lime : muted);
        for (int i = 0; i < layout.count; ++i)
        {
            const auto r = layout.card (i);
            card (c, r.x, r.y, r.w, r.h, i, bank.ids[i], active, layout.compact);
        }
    }

    void mini (Canvas& c) const
    {
        using namespace sp16;
        constexpr int x = 564, y = 82, w = 208;
        const bool detailed = hasStepDetail ();
        c.rounded (x, y, w, detailed ? 197 : 96, 7, panel);
        c.text (x + 9, y + 8, "Sequence", white, Control);
        char clock[24];
        textOf (ParamId::clockDiv, clock, sizeof clock);
        c.right (x + w - 10, y + 10, clock, lilac);
        const int len = length (), q = (int) std::lround (value (ParamId::quantize));
        for (int i = 0; i < 8; ++i)
        {
            const int lx = x + 8 + i * 24;
            const bool live = playing () && i < len && i == step;
            const Ink col = live ? lime : (i < len ? lilac : muted);
            c.rounded (lx + 1, y + 28, 21, 59, 3, i == picked ? sp16::selection : shade);
            const float pitch = quantizedSemitones (value (ParamId::pitch1 + i), q);
            const int py = y + 49 - (int) std::lround (pitch * 15.f / 60.f);
            c.box (lx + 4, y + 49, 15, 1, rail);
            c.rounded (lx + 4, py - 1, 15, 3, 1, col);
            const int vel = (int) std::lround (value (ParamId::velocity1 + i) * 15);
            c.box (lx + 8, y + 83 - vel, 7, vel, i < len ? (live ? lime : violet) : rail);
            if (i == picked || live)
                c.box (lx + 4, y + 28, 15, 2, live ? lime : lilac);
        }
        if (detailed)
        {
            c.box (x + 9, y + 99, w - 18, 1, rule);
            char selected[24], pitch[24], vel[16];
            std::snprintf (selected, sizeof selected, "Step %02d", picked + 1);
            textOf (ParamId::pitch1 + picked, pitch, sizeof pitch);
            textOf (ParamId::velocity1 + picked, vel, sizeof vel);
            c.text (x + 10, y + 112, selected, white, Control);
            for (int k = 0; k < 2; ++k)
            {
                const auto r = detailRect (k);
                const uint32_t id = (k == 0 ? ParamId::pitch1 : ParamId::velocity1) + picked;
                c.rounded (r.x, r.y, r.w, r.h, 5, draggingParam () == id ? sp16::selection : tile);
                c.text (r.x + 7, r.y + 8, k == 0 ? "Pitch" : "Velocity", secondary);
                const char* readout = k == 0 ? pitch : vel;
                const auto size = Canvas::measure (readout, Value) <= r.w - 14 ? Value : Control;
                c.text (r.x + 7, r.y + 29, readout, k == 0 ? lilac : white, size);
            }
        }
    }

    void steps (Canvas& c) const
    {
        using namespace sp16;
        char clock[24], dir[24], swing[24], quant[24], info[160];
        textOf (ParamId::clockDiv, clock, sizeof clock);
        textOf (ParamId::direction, dir, sizeof dir);
        textOf (ParamId::swing, swing, sizeof swing);
        textOf (ParamId::quantize, quant, sizeof quant);
        const int len = length ();
        std::snprintf (info, sizeof info, "%s    %s     /     Length %d     /     Swing %s     /     Scale %s", clock, dir, len, swing, quant);
        c.text (8, 86, info, secondary);
        char aud[24];
        std::snprintf (aud, sizeof aud, "Audition %02d", picked + 1);
        button (c, 536, 112, aud, flashFrames > 0 && flashBtn == 1);
        button (c, 654, 56, "Trig", flashFrames > 0 && flashBtn == 2);
        button (c, 716, 56, "Adv", flashFrames > 0 && flashBtn == 3);

        c.rounded (7, 108, 765, stepGridBottom - 108, 7, panel);
        c.text (15, 155, "Pitch", secondary);
        c.text (15, 232, "Velocity", secondary);
        const int q = (int) std::lround (value (ParamId::quantize));
        for (int i = 0; i < 8; ++i)
        {
            const int x = laneLeft + i * laneW, cx = x + laneW / 2;
            const bool selected = picked == i, enabled = i < len;
            const bool live = playing () && enabled && step == i;
            const Ink surface = selected ? sp16::selection : (enabled ? tile : shade);
            const Ink signal = live ? lime : (enabled ? lilac : muted);
            const Ink valueInk = enabled || selected ? white : muted;
            c.rounded (x + 2, 111, laneW - 4, stepGridBottom - 3 - 111, 5, surface);
            char number[] = { '0', (char) ('1' + i), 0 };
            if (selected || live)
                c.rounded (cx - 18, 113, 36, 17, 4, live ? lime : lilac);
            c.center (x, 117, laneW, number, selected || live ? base : secondary);
            for (int gy = pitchZero - pitchTravel; gy <= pitchZero + pitchTravel; gy += pitchTravel)
                c.box (x + 10, gy, laneW - 20, 1, gy == pitchZero ? rail : rule);
            const float semis = quantizedSemitones (value (ParamId::pitch1 + i), q);
            const int py = pitchZero - (int) std::lround (semis * pitchTravel / 60.f);
            c.box (cx - 10, std::min (pitchZero, py), 20, std::abs (py - pitchZero), selected ? violet : rail);
            c.rounded (cx - 15, py - 2, 30, 4, 2, signal);
            char pitch[24];
            textOf (ParamId::pitch1 + i, pitch, sizeof pitch);
            c.center (x, 192, laneW, pitch, valueInk, Control);
            c.box (x + 7, 212, laneW - 14, 1, rule);
            const float vel = std::clamp (value (ParamId::velocity1 + i), 0.f, 1.f);
            const int vh = (int) std::lround (vel * velocityTravel);
            c.rounded (cx - 15, velocityBottom - velocityTravel, 30, velocityTravel, 3, shade);
            if (vh > 0)
            {
                c.rounded (cx - 15, velocityBottom - vh, 30, vh, 3, live ? lime : (enabled ? violet : rail));
                c.box (cx - 11, velocityBottom - vh, 22, std::min (vh, 2), signal);
            }
            char pct[8];
            std::snprintf (pct, sizeof pct, "%d%%", (int) std::lround (vel * 100));
            c.center (x, velocityBottom + 3, laneW, pct, selected ? white : secondary);
        }

        // The footer spans the host's six encoder columns, independently of the eight step lanes.
        auto group = [&](int first, int end, const char* label, Ink accent) {
            constexpr int column = width / SIXTEEN_SCREEN_V1_KNOB_COUNT;
            constexpr int y = stepGridBottom + 2;
            const int left = first * column + column / 2, right = end * column - column / 2;
            const int gap = (right - left - Canvas::measure (label, Label)) / 2 - 6;
            c.center (left, y, right - left, label, accent);
            // Only the outer encoders of each group get a downward end.
            for (int side : {1, -1})
            {
                const int tip = side == 1 ? left : right;
                c.box (side == 1 ? tip + 5 : tip - gap, y + 4, gap - 4, 1, accent);
                c.line (tip + side * 5, y + 4, tip, height - 1, 1.15f, accent);
            }
        };
        group (0, 2, "STEP", lilac);
        group (2, SIXTEEN_SCREEN_V1_KNOB_COUNT, "PATCH", lime);
    }

    static void button (Canvas& c, int x, int w, const char* label, bool lit)
    {
        using namespace sp16;
        c.rounded (x, 79, w, 25, 5, lit ? lime : tile);
        c.center (x, 86, w, label, lit ? base : white);
    }

    void waves (Canvas& c) const
    {
        using namespace sp16;
        constexpr int x = 564, y = 183;
        c.rounded (x, y, 208, 96, 7, panel);
        c.box (x + 103, y + 10, 1, 76, rule);
        for (int i = 0; i < 2; ++i)
        {
            const int lx = x + 11 + i * 100;
            const bool tri = value (i == 0 ? ParamId::vco1Wave : ParamId::vco2Wave) >= 0.5f;
            const Ink col = i == 1 && value (ParamId::fmAmt) > 0.05f ? lime : lilac;
            c.text (lx, y + 9, i == 0 ? "VCO 1" : "VCO 2", secondary);
            if (i == 1 && value (ParamId::hardSync) >= 0.5f)
                c.right (x + 199, y + 9, "SYNC", lime);
            c.box (lx, y + 45, 84, 1, rule);
            const int high = y + 32, low = y + 58;
            for (int k = 0; k < 3; ++k)
            {
                const int start = lx + 28 * k;
                if (tri)
                {
                    c.line (start, low, start + 14, high, 1.8f, col);
                    c.line (start + 14, high, start + 28, low, 1.8f, col);
                }
                else
                {
                    c.box (start, high, 14, 2, col);
                    c.box (start + 13, high, 2, low - high + 2, col);
                    c.box (start + 14, low, 14, 2, col);
                    if (k < 2) c.box (start + 27, high, 2, low - high + 2, col);
                }
            }
            char hz[24];
            textOf (i == 0 ? ParamId::vco1Freq : ParamId::vco2Freq, hz, sizeof hz);
            c.text (lx, y + 72, hz, white, Control);
        }
    }

    void meters (Canvas& c) const
    {
        using namespace sp16;
        constexpr const char* names[] = { "VCO 1", "Noise", "VCO 2" };
        constexpr uint32_t ids[] = { ParamId::vco1Level, ParamId::noiseLevel, ParamId::vco2Level };
        constexpr Ink colours[] = { lilac, lime, secondary };
        c.rounded (564, 183, 208, 96, 7, panel);
        c.text (574, 192, "Levels", white, Control);
        for (int i = 0; i < 3; ++i)
        {
            const int y = 216 + i * 20;
            c.text (574, y, names[i], secondary);
            const int lit = (int) std::lround (std::clamp (value (ids[i]), 0.f, 1.f) * 19.f);
            for (int n = 0; n < 19; ++n)
                c.rounded (630 + n * 7, y + 2, 5, 7, 1, n < lit ? colours[i] : rail);
        }
    }

    void body (Canvas& c) const
    {
        if (tab == Steps)
        {
            steps (c);
            return;
        }
        mini (c);
        bankBox (c, 0);
        if (twoBanks ()) bankBox (c, 1);
        if (tab == Vco) waves (c);
        if (tab == Mix)
            meters (c);
    }
};
} // namespace anvil
