// Anvil: an 8-step analog-style percussion synthesizer as a CLAP plug-in, made for the Akai MPC Sample.
// This file is the CLAP side: the factory, ports, parameters, state, presets and the process call, which cuts the
// block at each event so every change lands on its frame. The sound and the sequencer are in engine.h.
#include "engine.h"
#include "params.h"
#include "presets.h"
#include "screen.h"
#include "screen_sp16.h"
#ifndef ANVIL_SP16 // the MPC's page and pad map: not in the SP-16 build
#include "melodee_screen.h"
#include "mpc_host.h"
#endif

#include <clap/clap.h>
#include <sixteen/transpose.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace anvil
{
namespace
{
const char* const features[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_DRUM,
                                 CLAP_PLUGIN_FEATURE_STEREO, nullptr };

const clap_plugin_descriptor descriptor {
    CLAP_VERSION, "com.hdslave.anvil", "hdslave Anvil", "hdslave", "", "", "", ANVIL_VERSION,
    "Two VCOs with FM and sync, noise, a ladder filter and three decay envelopes, played by its own 8-step sequencer "
    "in time with the host",
    features,
};

#ifndef ANVIL_SP16
// The pads as Melodee reads them from a plug-in's library (a drum map): with this, a plug-in track on Anvil plays its
// pads as notes 36-51 (pads A01-A16) whatever the track's octave, key or scale, names them on the Keys page, and its
// - / + move the pad bank (B 52-67, C 68-83, D 84-99): step pads an octave up a bank (padOf, params.h), keys played
// chromatically (Run off, Notes: Pitch) at their own pitch. Pads 9 to 16 play steps 1 to 8 again. Kept in the binary
// by padsJson() below.
[[gnu::used]] const char padMapJson[] =
    "{\"pad_layout\":\"drums\",\"name\":\"hdslave Anvil\",\"levels\":{"
    "\"p1\":{\"name\":\"Step 1\",\"note\":36},\"p2\":{\"name\":\"Step 2\",\"note\":37},"
    "\"p3\":{\"name\":\"Step 3\",\"note\":38},\"p4\":{\"name\":\"Step 4\",\"note\":39},"
    "\"p5\":{\"name\":\"Step 5\",\"note\":40},\"p6\":{\"name\":\"Step 6\",\"note\":41},"
    "\"p7\":{\"name\":\"Step 7\",\"note\":42},\"p8\":{\"name\":\"Step 8\",\"note\":43},"
    "\"p9\":{\"name\":\"Step 1\",\"note\":44},\"p10\":{\"name\":\"Step 2\",\"note\":45},"
    "\"p11\":{\"name\":\"Step 3\",\"note\":46},\"p12\":{\"name\":\"Step 4\",\"note\":47},"
    "\"p13\":{\"name\":\"Step 5\",\"note\":48},\"p14\":{\"name\":\"Step 6\",\"note\":49},"
    "\"p15\":{\"name\":\"Step 7\",\"note\":50},\"p16\":{\"name\":\"Step 8\",\"note\":51}}}";
const char* padsJson()
{
    const char* volatile json = padMapJson;
    return json;
}
#endif

struct Plugin
{
    clap_plugin clap {};
    const clap_host* host = nullptr;
    // Every parameter's value. The audio thread writes it from events; the main thread reads it, and writes it when
    // a state is loaded. The engine notices those at the next block.
    std::atomic<float> values[paramCount];
    std::atomic<bool> mainChanged { false }; // the main thread wrote values (a state, a preset, a flush): look at them
    // A load (setAll) writes its values while this count is odd, and makes it even after them. A block takes the values
    // only from an even count that did not move while it read them: the whole load or none of it, whatever else set
    // mainChanged. `loadTaken` (the audio side's; the main thread's while not active) is the count last taken: a newer
    // one settles every glide.
    std::atomic<uint32_t> loadCount { 0 };
    uint32_t loadTaken = 0;
    float applied[paramCount] {};
    Engine engine;
    std::atomic<bool> active { false }; // written on the main thread, read wherever a flush lands
    // The steps' Pitch texts read by Quantize: when it moves, the host is asked (from the main thread) to read the
    // texts again.
    std::atomic<bool> textStale { false };
    const clap_host_params* hostParams = nullptr;
    const clap_host_remote_controls* hostRemote = nullptr;
    const clap_host_timer_support* hostTimer = nullptr;
    // clap.state's mark_dirty. A host may save only a state marked dirty, and may not count the SP-16 page's own value
    // reports as a change of state, so a page edit is marked once its gesture ends (sp16Unsaved: main thread only).
    const clap_host_state* hostState = nullptr;
    bool sp16Unsaved = false;
#ifndef ANVIL_SP16
    // Melodee's screen (melodee_screen.h).
    const melodee_screen_host_t* hostScreen = nullptr;
    PageKeys keys;
#endif
    // The sp16plugins screen (org.sixteen.screen/2 and /1).
    const sixteen_host_screen_t* hostScreen16 = nullptr;
    std::atomic<bool> redraw16Asked { false };
    clap_id screenTimerId = CLAP_INVALID_ID;
    uint32_t openGestureParam = hdui::noParam; // main thread only: open CLAP parameter gesture from ScreenSp16 drag
    enum class ScreenEvKind : uint8_t { GestureBegin, ParamValue, GestureEnd, Superseded }; // the last: a value the host has set since, not told
    struct ScreenEvent
    {
        ScreenEvKind kind;
        uint32_t id;
        float value;
    };
    static constexpr uint32_t kScreenQueueSize = 256;
    ScreenEvent screenQueue[kScreenQueueSize] {};
    std::atomic<uint32_t> screenQueueWrite { 0 }, screenQueueRead { 0 };
    StepState stepState;
#ifndef ANVIL_SP16
    Screen screen { values, stepState };
#endif
    ScreenSp16 screen16 { values, stepState };
    std::atomic<uint64_t> outgoing { 0 }, presses { 0 };
    std::atomic<int> audition { -1 };
    // Press age is counted in audio frames, never wall time: framesDone is the frames processed since activate
    // (the audio thread counts them; the page stamps a press with the count), so a host asleep between the press
    // and its next block ages it not at all.
    std::atomic<int64_t> framesDone { 0 }, pressFrame { -1 };
    double sampleRate = 48000.0; // activate's rate, held as Engine::prepare holds it: a press's half second in frames
    bool valuesMoved = false; // the host moved a value in this block (audio thread): the page is painted again
    int shownStep = -1;
    uint32_t shownHits = 0;
    bool shownRunning = false;
#ifndef ANVIL_SP16
    // The page animates while the song plays, and for screenRestMs after it is opened, touched or a pot moves; left
    // alone while stopped it rests (asks for no next paint), and Play, a hit, a value or any input wakes it. Main
    // thread only (paint and input), like the page itself.
    uint64_t screenBusyMs = 0;
    bool screenTouched = true;
    int16_t shownPots[3] { -2, -2, -2 };
#endif
};

Plugin& of (const clap_plugin* p) { return *static_cast<Plugin*> (p->plugin_data); }

TextContext contextOf (const Plugin& p)
{
    TextContext c;
    c.quantize = p.values[paramIndex (ParamId::quantize)].load (std::memory_order_relaxed);
    return c;
}

// A value that another's text depends on moved (any thread): the texts are read again from the main thread.
void textMoved (Plugin& p, uint32_t id)
{
    if (id != ParamId::quantize)
        return;
    if (! p.textStale.exchange (true, std::memory_order_acq_rel) && p.host != nullptr && p.host->request_callback != nullptr)
        p.host->request_callback (p.host); // once until the main thread has read them again
}

// Coalesced redraw request for org.sixteen.screen/2 (SPEC 9.1). Fences ensure neither side misses a change on ARM.
void askRedraw16 (Plugin& p)
{
    std::atomic_thread_fence (std::memory_order_seq_cst);
    if (p.hostScreen16 != nullptr && ! p.redraw16Asked.exchange (true, std::memory_order_relaxed))
        p.hostScreen16->request_redraw (p.host);
}

void clearRedraw16 (Plugin& p)
{
    p.redraw16Asked.store (false, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_seq_cst);
}

// Something either page shows moved: whichever the host has open is painted again.
void askRedraws (Plugin& p)
{
#ifndef ANVIL_SP16
    if (p.hostScreen != nullptr)
        p.hostScreen->redraw (p.host, 0);
#endif
    askRedraw16 (p);
}

void pushScreenEvent (Plugin& p, Plugin::ScreenEvKind kind, uint32_t id, float value = 0.0f)
{
    const uint32_t w = p.screenQueueWrite.load (std::memory_order_relaxed);
    if (w - p.screenQueueRead.load (std::memory_order_acquire) < Plugin::kScreenQueueSize)
    {
        p.screenQueue[w % Plugin::kScreenQueueSize] = { kind, id, value };
        p.screenQueueWrite.store (w + 1, std::memory_order_release);
    }
}

// A report the host refused waits for its next process() or flush: ask for one, since a host may not run a sleeping
// instrument. (hdslaveOS and Melodee take every event and never flush; a desktop host's queue may be full.)
void askToReport (Plugin& p)
{
    if (p.active)
    {
        if (p.host != nullptr && p.host->request_process != nullptr)
            p.host->request_process (p.host);
    }
    else if (p.hostParams != nullptr && p.hostParams->request_flush != nullptr)
        p.hostParams->request_flush (p.host);
}

// The rows the host sets in `in`, a bit each: not the buttons', whose waiting bit is a release, not a value.
__attribute__ ((noinline)) uint64_t hostRows (const clap_input_events* in)
{
    uint64_t rows = 0;
    const uint32_t count = in->size (in);
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto* e = in->get (in, i);
        if (e->space_id != CLAP_CORE_EVENT_SPACE_ID || e->type != CLAP_EVENT_PARAM_VALUE)
            continue;
        const int row = paramIndex (reinterpret_cast<const clap_event_param_value*> (e)->param_id);
        if (row >= 0 && paramTable[row].kind != Kind::button)
            rows |= 1ull << row;
    }
    return rows;
}

// The values the screen's page set, told to the host (so its own copy, its automation and its knobs follow), and a
// button's release the host refused before (outgoing holds both, a bit a row: the current value goes, a button's 0).
// What the host refuses waits for the next call, which is asked for. With no queue at all (a flush may come without
// one) everything waits and nothing is asked: a host that answered with another such flush would loop.
// `in`: the host's own events of this call. A value it sets there is newer than one a page set before the call: the
// engine ends on the host's, so the page's is not told (an SP-16 page's gesture still is). Told, the host's copy (its
// knob, its readout) stayed on the page's older value.
void tellHost (Plugin& p, const clap_output_events* out, const clap_input_events* in, uint32_t time)
{
    // Taken before the host's rows are left out of it: a page edit made from here on is the next call's.
    uint64_t waiting = p.outgoing.load (std::memory_order_relaxed) != 0 ? p.outgoing.exchange (0, std::memory_order_acquire) : 0;
    uint32_t r = p.screenQueueRead.load (std::memory_order_relaxed);
    const uint32_t w = p.screenQueueWrite.load (std::memory_order_acquire);
    if (r == w && waiting == 0)
        return;
    if (in != nullptr)
    {
        const uint64_t theirs = hostRows (in);
        waiting &= ~theirs;
        for (uint32_t i = r; theirs != 0 && i != w; ++i)
        {
            auto& ev = p.screenQueue[i % Plugin::kScreenQueueSize]; // this side's until screenQueueRead passes it
            const int row = ev.kind == Plugin::ScreenEvKind::ParamValue ? paramIndex (ev.id) : -1;
            if (row >= 0 && ((theirs >> row) & 1u) != 0)
                ev.kind = Plugin::ScreenEvKind::Superseded;
        }
    }
    if (out == nullptr)
    {
        p.outgoing.fetch_or (waiting, std::memory_order_relaxed);
        return;
    }
    bool refused = false;
    // ScreenSp16 SPSC queue: paired gestures and values in exact order (SPEC 6.7).
    for (; r != w; ++r)
    {
        const auto& ev = p.screenQueue[r % Plugin::kScreenQueueSize];
        bool ok = true;
        if (ev.kind == Plugin::ScreenEvKind::ParamValue)
        {
            clap_event_param_value e {};
            e.header = { sizeof (e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
            e.param_id = ev.id;
            e.note_id = e.port_index = e.channel = e.key = -1;
            e.value = ev.value;
            ok = out->try_push (out, &e.header);
        }
        else if (ev.kind != Plugin::ScreenEvKind::Superseded)
        {
            clap_event_param_gesture g {};
            g.header = { sizeof (g), time, CLAP_CORE_EVENT_SPACE_ID,
                         ev.kind == Plugin::ScreenEvKind::GestureBegin ? (uint16_t) CLAP_EVENT_PARAM_GESTURE_BEGIN
                                                                       : (uint16_t) CLAP_EVENT_PARAM_GESTURE_END,
                         0 };
            g.param_id = ev.id;
            ok = out->try_push (out, &g.header);
        }
        if (! ok)
        {
            refused = true; // the rest waits, in order
            break;
        }
    }
    p.screenQueueRead.store (r, std::memory_order_release);

    for (uint32_t i = 0; waiting != 0; ++i, waiting >>= 1)
    {
        if ((waiting & 1u) == 0)
            continue;
        clap_event_param_value e {};
        e.header = { sizeof (e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        e.param_id = paramTable[i].id;
        e.note_id = e.port_index = e.channel = e.key = -1;
        e.value = paramTable[i].kind == Kind::button ? 0.0 : p.values[i].load (std::memory_order_relaxed);
        if (! out->try_push (out, &e.header))
        {
            p.outgoing.fetch_or (1ull << i, std::memory_order_relaxed); // again next time
            refused = true;
        }
    }
    if (refused)
        askToReport (p);
}

// Parameters --------------------------------------------------------------------------------------------------

uint32_t paramsCount (const clap_plugin*) { return paramCount; }

bool paramsInfo (const clap_plugin*, uint32_t index, clap_param_info* info)
{
    if (index >= paramCount)
        return false;
    const auto& p = paramTable[index];
    *info = {};
    info->id = p.id;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | (p.kind != Kind::continuous ? (uint32_t) CLAP_PARAM_IS_STEPPED : 0u)
                | (p.kind == Kind::choice || p.kind == Kind::button ? (uint32_t) CLAP_PARAM_IS_ENUM : 0u);
    std::snprintf (info->name, sizeof (info->name), "%s", p.name);
    std::snprintf (info->module, sizeof (info->module), "%s", p.module);
    info->min_value = p.min;
    info->max_value = p.max;
    info->default_value = p.def;
    return true;
}

bool paramsValue (const clap_plugin* plugin, clap_id id, double* value)
{
    const int index = paramIndex (id);
    if (index < 0)
        return false;
    *value = of (plugin).values[index].load (std::memory_order_relaxed);
    return true;
}

bool paramsToText (const clap_plugin* plugin, clap_id id, double value, char* text, uint32_t size)
{
    const int index = paramIndex (id);
    if (index < 0 || size == 0)
        return false;
    formatParam (paramTable[index], (float) value, text, size, contextOf (of (plugin)));
    return true;
}

bool paramsFromText (const clap_plugin*, clap_id id, const char* text, double* value)
{
    const int index = paramIndex (id);
    if (index < 0)
        return false;
    float v = 0.0f;
    if (! parseParam (paramTable[index], text, v))
        return false;
    *value = v;
    return true;
}

// One event: parameter values go to the engine at once; notes trigger it. A button's release is sent back stamped no
// later than `lastFrame` (an event stamped past the block is applied at its end).
void handle (Plugin& p, const clap_event_header* e, const clap_output_events* out, uint32_t lastFrame)
{
    if (e->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;
    switch (e->type)
    {
        case CLAP_EVENT_PARAM_VALUE:
        {
            const auto* v = reinterpret_cast<const clap_event_param_value*> (e);
            const int index = paramIndex (v->param_id);
            if (index < 0)
                break;
            const auto& info = paramTable[index];
            const float value = clampParam (info, (float) v->value);
            if (info.kind == Kind::button)
            {
                // A press acts once; the button then reports itself released. A release the host refuses (or that
                // has no queue to go to) waits in outgoing for the next process() or flush, which is asked for: the
                // retry sends 0 and never presses again.
                if (value >= 0.5f)
                {
                    p.engine.press (info.id);
                    clap_event_param_value back {};
                    back.header = { sizeof (back), std::min (e->time, lastFrame), CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
                    back.param_id = info.id;
                    back.note_id = back.port_index = back.channel = back.key = -1;
                    back.value = 0.0;
                    if (out == nullptr || ! out->try_push (out, &back.header))
                    {
                        p.outgoing.fetch_or (1ull << index, std::memory_order_release);
                        if (out != nullptr || p.active) // never a flush asked from inside a flush with no queue
                            askToReport (p);
                    }
                }
                p.values[index].store (0.0f, std::memory_order_relaxed);
                p.applied[index] = 0.0f;
                break;
            }
            const bool moved = p.applied[index] != value;
            p.values[index].store (value, std::memory_order_relaxed);
            p.applied[index] = value;
            p.engine.set (info.id, value);
            if (moved)
                textMoved (p, info.id), p.valuesMoved = true;
            break;
        }
        case CLAP_EVENT_NOTE_ON:
        {
            // Run on (or Notes: Steps): the step the key names; Run off with Notes: Pitch: the key's pitch.
            const auto* n = reinterpret_cast<const clap_event_note*> (e);
            if (n->port_index == 0 && n->key >= 0 && n->key < 128)
                p.engine.note (n->key, (float) n->velocity, n->channel, n->note_id);
            break;
        }
        case CLAP_EVENT_NOTE_CHOKE:
        {
            const auto* n = reinterpret_cast<const clap_event_note*> (e);
            if (n->port_index == 0 || n->port_index == -1)
                p.engine.choke (n->key, n->channel, n->note_id);
            break;
        }
        case CLAP_EVENT_MIDI:
        {
            // Note-ons; and MIDI's All Sound Off (CC 120 at 0, on any channel), which stops whatever sounds. Anvil maps
            // no controller to a parameter: Reset All Controllers (121) and All Notes Off (123) have nothing to do (no
            // note is held, no pedal), and no CC moves a value.
            const auto* m = reinterpret_cast<const clap_event_midi*> (e);
            if ((m->data[0] & 0xf0) == 0x90 && m->data[2] > 0)
                p.engine.note (m->data[1] & 0x7f, (float) (m->data[2] & 0x7f) / 127.0f, m->data[0] & 0x0f);
            else if ((m->data[0] & 0xf0) == 0xb0 && (m->data[1] & 0x7f) == 120 && (m->data[2] & 0x7f) == 0)
                p.engine.choke (-1);
            break;
        }
        default: break;
    }
}

void paramsFlush (const clap_plugin* plugin, const clap_input_events* in, const clap_output_events* out)
{
    auto& p = of (plugin);
    const uint32_t count = in != nullptr ? in->size (in) : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto* e = in->get (in, i);
        // Active, a flush comes on the audio thread in place of a process call: the engine takes it as it would
        // there (buttons too).
        if (p.active)
        {
            if (e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->type == CLAP_EVENT_PARAM_VALUE)
            {
                handle (p, e, out, 0);
                askRedraws (p);
            }
            continue;
        }
        // Not active, the engine is not running: only values are kept (buttons do nothing).
        if (e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* v = reinterpret_cast<const clap_event_param_value*> (e);
            const int index = paramIndex (v->param_id);
            if (index >= 0 && paramTable[index].kind == Kind::button)
            {
                // A press does nothing here, but the button still reports itself released, as it does when active,
                // so the host's copy does not stay pressed: tellHost below sends it (or keeps it, refused).
                if (clampParam (paramTable[index], (float) v->value) >= 0.5f)
                    p.outgoing.fetch_or (1ull << index, std::memory_order_release);
            }
            else if (index >= 0)
            {
                p.values[index].store (clampParam (paramTable[index], (float) v->value), std::memory_order_relaxed);
                p.mainChanged.store (true, std::memory_order_release);
                textMoved (p, v->param_id);
                askRedraws (p);
            }
        }
    }
    tellHost (p, out, in, 0);
}

const clap_plugin_params paramsExtension { paramsCount, paramsInfo, paramsValue, paramsToText, paramsFromText, paramsFlush };

// State: "ANVL", a version, the number of values, then (id, value) pairs; unknown ids are skipped, missing ones keep
// their defaults, so a state saved by another version still loads.
constexpr char stateTag[4] = { 'A', 'N', 'V', 'L' };
constexpr uint32_t stateVersion = 1;

bool writeAll (const clap_ostream* s, const void* data, uint64_t size)
{
    const auto* at = static_cast<const uint8_t*> (data);
    while (size > 0)
    {
        const int64_t n = s->write (s, at, size);
        if (n <= 0)
            return false;
        at += n;
        size -= (uint64_t) n;
    }
    return true;
}

bool readAll (const clap_istream* s, void* data, uint64_t size)
{
    auto* at = static_cast<uint8_t*> (data);
    while (size > 0)
    {
        const int64_t n = s->read (s, at, size);
        if (n <= 0)
            return false;
        at += n;
        size -= (uint64_t) n;
    }
    return true;
}

// Test builds only (`make` with HDSLAVE_LOAD_HOOK, for tests/host.cpp): a host offering this extension is called at
// each step of a load, and runs a block there, as an audio thread may while the main thread loads. The shipped build
// has no hook.
#ifdef HDSLAVE_LOAD_HOOK
struct LoadHook { void (*point) (const clap_host* host, int step); };
#define LOAD_POINT(p, step) do { const auto* hook_ = (p).host != nullptr ? static_cast<const LoadHook*> ((p).host->get_extension ((p).host, "hdslave.test.load-point")) : nullptr; \
                                 if (hook_ != nullptr) hook_->point ((p).host, step); } while (0)
#else
#define LOAD_POINT(p, step) do {} while (0)
#endif

// Every value at once, from the main thread (a state or a preset loaded).
void setAll (Plugin& p, const float* values)
{
    LOAD_POINT (p, 1);
    const uint32_t count = p.loadCount.load (std::memory_order_relaxed);
    p.loadCount.store (count + 1, std::memory_order_relaxed); // odd: being written
    std::atomic_thread_fence (std::memory_order_release);     // ... before any value is
    for (uint32_t i = 0; i < paramCount; ++i)
    {
        if (paramTable[i].id == ParamId::volume)
            LOAD_POINT (p, 2); // part of them written: those before Volume
        p.values[i].store (values[i], std::memory_order_relaxed);
    }
    LOAD_POINT (p, 3);
    p.loadCount.store (count + 2, std::memory_order_release); // even: whole, and settled by the block that takes it
    LOAD_POINT (p, 4);
    p.mainChanged.store (true, std::memory_order_release);
    if (! p.active) // not processing: the engine takes them now, settled; otherwise at the next block
    {
        for (uint32_t i = 0; i < paramCount; ++i)
            p.applied[i] = values[i], p.engine.set (paramTable[i].id, values[i]);
        p.engine.settle();
        p.loadTaken = count + 2;
    }
    // The texts may read differently now (Quantize), and the screen shows the new values.
    p.textStale.store (true, std::memory_order_release);
    if (p.host != nullptr && p.host->request_callback != nullptr)
        p.host->request_callback (p.host);
    askRedraws (p);
    LOAD_POINT (p, 5);
}

bool stateSave (const clap_plugin* plugin, const clap_ostream* stream)
{
    auto& p = of (plugin);
    uint32_t savedCount = paramCount;
#ifdef ANVIL_SP16
    // Keep the original 54-pair state byte for byte when the new trailing control is off.
    static_assert (paramTable[paramCount - 1].id == ParamId::outputBoost);
    if (p.values[paramCount - 1].load (std::memory_order_relaxed) == 0.f)
        --savedCount;
#endif
    const uint32_t header[2] = { stateVersion, savedCount };
    if (! writeAll (stream, stateTag, 4) || ! writeAll (stream, header, sizeof (header)))
        return false;
    for (uint32_t i = 0; i < savedCount; ++i)
    {
        const struct { uint32_t id; float value; } pair { paramTable[i].id, p.values[i].load (std::memory_order_relaxed) };
        if (! writeAll (stream, &pair, sizeof (pair)))
            return false;
    }
    return true;
}

bool stateLoad (const clap_plugin* plugin, const clap_istream* stream)
{
    auto& p = of (plugin);
    char tag[4] = {};
    uint32_t header[2] = {};
    if (! readAll (stream, tag, 4) || std::memcmp (tag, stateTag, 4) != 0 || ! readAll (stream, header, sizeof (header))
        || header[0] == 0 || header[0] > stateVersion || header[1] > 4096)
        return false; // a state from a newer version is not guessed at
    float loaded[paramCount];
    for (uint32_t i = 0; i < paramCount; ++i)
        loaded[i] = paramTable[i].def;
    for (uint32_t i = 0; i < header[1]; ++i)
    {
        struct { uint32_t id; float value; } pair {};
        if (! readAll (stream, &pair, sizeof (pair)))
            return false;
        const int index = paramIndex (pair.id);
        if (index >= 0 && paramTable[index].kind != Kind::button)
            loaded[index] = clampParam (paramTable[index], pair.value);
    }
    setAll (p, loaded);
    return true;
}

const clap_plugin_state stateExtension { stateSave, stateLoad };

// Presets (presets.h): inside the plug-in, listed by the preset-discovery factory below and loaded by their key.
// A preset sets every value, as a state does; then the host is told the values moved.
bool presetFromLocation (const clap_plugin* plugin, uint32_t kind, const char*, const char* key)
{
    auto& p = of (plugin);
    const Preset* preset = kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN ? findPreset (key) : nullptr;
    const auto* hostPresets = p.host != nullptr && p.host->get_extension != nullptr
                                  ? static_cast<const clap_host_preset_load*> (p.host->get_extension (p.host, CLAP_EXT_PRESET_LOAD))
                                  : nullptr;
    if (preset == nullptr)
    {
        if (hostPresets != nullptr && hostPresets->on_error != nullptr)
            hostPresets->on_error (p.host, kind, nullptr, key, 0, "no such preset");
        return false;
    }
    float values[paramCount];
    presetValuesOf (*preset, values);
    setAll (p, values);
    if (const auto* hostParams = p.host != nullptr && p.host->get_extension != nullptr
                                      ? static_cast<const clap_host_params*> (p.host->get_extension (p.host, CLAP_EXT_PARAMS))
                                      : nullptr)
        if (hostParams->rescan != nullptr)
            hostParams->rescan (p.host, CLAP_PARAM_RESCAN_VALUES);
    if (hostPresets != nullptr && hostPresets->loaded != nullptr)
        hostPresets->loaded (p.host, kind, nullptr, key);
    return true;
}

const clap_plugin_preset_load presetExtension { presetFromLocation };

// Ports: no audio in, one stereo out (the same signal both sides: Melodee plays a mono port on the left only), one
// note input for triggering by hand.
uint32_t audioCount (const clap_plugin*, bool input) { return input ? 0 : 1; }
bool audioGet (const clap_plugin*, uint32_t index, bool input, clap_audio_port_info* info)
{
    if (input || index != 0)
        return false;
    *info = {};
    info->id = 0;
    std::snprintf (info->name, sizeof (info->name), "Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
const clap_plugin_audio_ports audioExtension { audioCount, audioGet };

uint32_t noteCount (const clap_plugin*, bool input) { return input ? 1 : 0; }
bool noteGet (const clap_plugin*, uint32_t index, bool input, clap_note_port_info* info)
{
    if (! input || index != 0)
        return false;
    *info = {};
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf (info->name, sizeof (info->name), "Notes");
    return true;
}
const clap_plugin_note_ports noteExtension { noteCount, noteGet };

// The plug-in -------------------------------------------------------------------------------------------------

bool pluginInit (const clap_plugin* plugin)
{
    auto& p = of (plugin);
#ifndef ANVIL_SP16
    (void) padsJson();
#endif
    // A new Anvil opens on HYPNOTIK (startPreset, 0.9.0); a state or preset loaded next sets every value, so a saved
    // project or an older state sounds as it did (stateLoad fills what a state lacks from the parameters' defaults).
    float start[paramCount];
    presetValuesOf (startPreset, start);
    for (uint32_t i = 0; i < paramCount; ++i)
    {
        p.values[i].store (start[i], std::memory_order_relaxed);
        p.applied[i] = start[i];
        p.engine.set (paramTable[i].id, start[i]);
    }
    p.hostParams = static_cast<const clap_host_params*> (p.host->get_extension (p.host, CLAP_EXT_PARAMS));
    p.hostRemote = static_cast<const clap_host_remote_controls*> (p.host->get_extension (p.host, CLAP_EXT_REMOTE_CONTROLS));
    if (p.hostRemote == nullptr)
        p.hostRemote = static_cast<const clap_host_remote_controls*> (p.host->get_extension (p.host, CLAP_EXT_REMOTE_CONTROLS_COMPAT));
    p.hostTimer = static_cast<const clap_host_timer_support*> (p.host->get_extension (p.host, CLAP_EXT_TIMER_SUPPORT));
    p.hostState = static_cast<const clap_host_state*> (p.host->get_extension (p.host, CLAP_EXT_STATE));
#ifndef ANVIL_SP16
    p.hostScreen = static_cast<const melodee_screen_host_t*> (screenHostOf (p.host));
    p.keys.find (p.host);
#endif
    const auto* scr16 = static_cast<const sixteen_host_screen_t*> (p.host->get_extension (p.host, SIXTEEN_EXT_SCREEN_HOST));
    if (scr16 != nullptr && scr16->struct_size >= sizeof (sixteen_host_screen_t)
        && scr16->version == SIXTEEN_SCREEN_VERSION && scr16->request_redraw != nullptr)
        p.hostScreen16 = scr16;
    return true;
}

void pluginDestroy (const clap_plugin* plugin)
{
    auto* p = &of (plugin);
    if (p->screenTimerId != CLAP_INVALID_ID && p->hostTimer != nullptr && p->hostTimer->unregister_timer != nullptr)
    {
        p->hostTimer->unregister_timer (p->host, p->screenTimerId);
        p->screenTimerId = CLAP_INVALID_ID;
    }
    p->~Plugin();
    ::operator delete (p, std::align_val_t (64));
}

bool pluginActivate (const clap_plugin* plugin, double rate, uint32_t, uint32_t maxFrames)
{
    auto& p = of (plugin);
    p.sampleRate = std::isfinite (rate) && rate > 0.0 ? rate : 48000.0; // as Engine::prepare holds it
    // The frame count restarts here, and with it every press's stamp: no press of the old count fires.
    p.framesDone.store (0, std::memory_order_relaxed);
    p.pressFrame.store (-1, std::memory_order_relaxed);
    p.presses.store (0, std::memory_order_relaxed);
    p.audition.store (-1, std::memory_order_relaxed);
    p.engine.prepare (rate, maxFrames);
    p.active = true;
    return true;
}

void pluginDeactivate (const clap_plugin* plugin)
{
    auto& p = of (plugin);
    // Pending presses/auditions die with the deactivate: a press stamped in rendered frames would
    // otherwise still look fresh at reactivation (no frames render while inactive). Queued screen
    // reports and refused button releases SURVIVE, as they must: they are told at the next flush (the
    // host's copy, e.g. a button seen pressed, must still get its release).
    p.presses.store (0, std::memory_order_relaxed);
    p.audition.store (-1, std::memory_order_relaxed);
    p.pressFrame.store (-1, std::memory_order_relaxed);
    p.active = false;
}
bool pluginStart (const clap_plugin*) { return true; }
void pluginStop (const clap_plugin*) {}
void pluginReset (const clap_plugin* plugin)
{
    auto& p = of (plugin);
    p.presses.store (0, std::memory_order_relaxed);
    p.audition.store (-1, std::memory_order_relaxed);
    p.pressFrame.store (-1, std::memory_order_relaxed);
    p.engine.reset();
}

// Denormals: flush them to zero for the block (the filter and envelopes decay into them), as the FPU had it after.
struct FlushDenormals
{
#if defined(__aarch64__)
    uint64_t saved;
    FlushDenormals() { asm volatile ("mrs %0, fpcr" : "=r"(saved)); asm volatile ("msr fpcr, %0" ::"r"(saved | (1ull << 24))); }
    ~FlushDenormals() { asm volatile ("msr fpcr, %0" ::"r"(saved)); }
#elif defined(__arm__)
    // Cortex-A9: FPSCR.FZ, the same flush-to-zero the 64-bit path asks of FPCR.
    uint32_t saved;
    FlushDenormals() { asm volatile ("vmrs %0, fpscr" : "=r"(saved)); asm volatile ("vmsr fpscr, %0" ::"r"(saved | (1u << 24))); }
    ~FlushDenormals() { asm volatile ("vmsr fpscr, %0" ::"r"(saved)); }
#elif defined(__SSE__)
    unsigned saved;
    FlushDenormals() { saved = __builtin_ia32_stmxcsr(); __builtin_ia32_ldmxcsr (saved | 0x8040); }
    ~FlushDenormals() { __builtin_ia32_ldmxcsr (saved); }
#endif
};

clap_process_status pluginProcess (const clap_plugin* plugin, const clap_process* process)
{
    auto& p = of (plugin);
    FlushDenormals flush;
    const uint32_t frames = process->frames_count;
    if (process->audio_outputs_count < 1 || process->audio_outputs == nullptr
        || process->audio_outputs[0].channel_count < 1 || process->audio_outputs[0].data32 == nullptr
        || process->audio_outputs[0].data32[0] == nullptr
        || (process->audio_outputs[0].channel_count > 1 && process->audio_outputs[0].data32[1] == nullptr))
        return CLAP_PROCESS_ERROR;
    float* left = process->audio_outputs[0].data32[0];
    float* right = process->audio_outputs[0].channel_count > 1 ? process->audio_outputs[0].data32[1] : nullptr;
    const int64_t blockStart = p.framesDone.load (std::memory_order_relaxed);

    // Values the main thread changed (a state loaded while playing): looked through only when it wrote some. They are
    // taken only if no load was writing while this block read them; otherwise none are, and a later block takes them
    // all. A state or preset loaded over whatever sounds settles them: no glide across the load.
    if (p.mainChanged.exchange (false, std::memory_order_acquire))
    {
        const uint32_t count = p.loadCount.load (std::memory_order_acquire);
        float now[paramCount];
        for (uint32_t i = 0; i < paramCount; ++i)
            now[i] = p.values[i].load (std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_acquire);
        if ((count & 1u) != 0 || p.loadCount.load (std::memory_order_relaxed) != count)
            p.mainChanged.store (true, std::memory_order_relaxed); // a load is being written: none of it yet
        else
        {
            for (uint32_t i = 0; i < paramCount; ++i)
                if (now[i] != p.applied[i] && paramTable[i].kind != Kind::button)
                    p.applied[i] = now[i], p.engine.set (paramTable[i].id, now[i]);
            if (count != p.loadTaken)
                p.loadTaken = count, p.engine.settle();
        }
    }
    // The values the screen's page set are told to the host first, at the frame the engine takes them (and before any
    // event this block sends back, so they stay in time order).
    tellHost (p, process->out_events, process->in_events, 0);

    // Events at the block's first frame come first, the transport after them: a setting the host sends with Play is
    // in place for what Play does (the sequencer's reset at Play, its first step).
    const auto* in = process->in_events;
    const uint32_t count = in != nullptr ? in->size (in) : 0;
    uint32_t next = 0;
    const uint32_t lastFrame = frames > 0 ? frames - 1 : 0;
    for (; next < count && in->get (in, next)->time == 0; ++next)
        handle (p, in->get (in, next), process->out_events, lastFrame);
    // The screen's buttons (Trigger, Advance) and a step it plays, at the block's first frame. Their age counts
    // frames rendered since the page pressed, judged here by the block that takes them — half a second of audio
    // at most, and no clock is read. A host asleep in between rendered none, so a press queued while it slept
    // still plays once at this block however much wall time passed; and since no paint judges it, a page closed
    // since the press (no paint between press and wake) sounds exactly as one left open does.
    if (p.presses.load (std::memory_order_relaxed) != 0 || p.audition.load (std::memory_order_relaxed) >= 0)
    {
        uint64_t rows = p.presses.exchange (0, std::memory_order_acquire);
        const int s = p.audition.exchange (-1, std::memory_order_acquire);
        const int64_t pressed = p.pressFrame.exchange (-1, std::memory_order_acquire);
        if (pressed >= 0 && blockStart - pressed <= (int64_t) (p.sampleRate * 0.5))
        {
            for (uint32_t i = 0; rows != 0; ++i, rows >>= 1)
                if (rows & 1u)
                    p.engine.press (paramTable[i].id);
            if (s >= 0)
                p.engine.playStep (s, 1.0f);
        }
    }

    // The host's transport. Without a song position (Melodee always sends one), the sequence counts its own from
    // Play, so the first step is the one Play lands on.
    if (const auto* t = process->transport)
    {
        const bool playing = (t->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        const bool placed = (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) != 0;
        // The tempo is held to sense (1..1000 BPM): a missing, non-finite or impossible one reads as 120 rather
        // than clocking the sequencer without a frame ever passing.
        double bpm = 120.0;
        if ((t->flags & CLAP_TRANSPORT_HAS_TEMPO) && std::isfinite (t->tempo) && t->tempo > 0.0)
            bpm = std::min (std::max (t->tempo, 1.0), 1000.0);
        const double beats = placed ? (double) t->song_pos_beats / (double) CLAP_BEATTIME_FACTOR : p.engine.ownPosition();
        p.engine.transport (playing, beats, bpm, frames);
    }
    else
        p.engine.transport (false, 0.0, 120.0, frames);

    uint32_t done = 0;
    while (done < frames)
    {
        // Every event due by now, then sound up to the next one.
        while (next < count)
        {
            const auto* e = in->get (in, next);
            if (e->time > done)
                break;
            handle (p, e, process->out_events, lastFrame);
            ++next;
        }
        uint32_t until = frames;
        if (next < count)
            until = std::min<uint32_t> (frames, std::max<uint32_t> (in->get (in, next)->time, done + 1));
        p.engine.render (left + done, right ? right + done : nullptr, until - done);
        done = until;
    }
    for (; next < count; ++next) // events stamped past the block (a host's mistake): applied at its end
        handle (p, in->get (in, next), process->out_events, lastFrame);
    // Publish sequence and hit changes. Both pages read these atomics. Melodee's page asks for another paint;
    // a host without that extension (the six-encoder page polls) still needs the values.
    {
        const int step = p.engine.currentStep();
        const uint32_t hits = p.engine.hitCount();
        const bool running = p.engine.running();
        if (step != p.shownStep || hits != p.shownHits || running != p.shownRunning)
        {
            p.shownStep = step, p.shownHits = hits, p.shownRunning = running;
            p.stepState.step.store (step, std::memory_order_relaxed);
            p.stepState.running.store (running, std::memory_order_relaxed);
            p.stepState.hits.store (hits, std::memory_order_release);
            askRedraws (p);
        }
        else if (p.valuesMoved)
            askRedraws (p);
    }
    p.valuesMoved = false;
    p.framesDone.store (blockStart + (int64_t) frames, std::memory_order_release);
    if (p.engine.needsProcess() && p.host != nullptr && p.host->request_process != nullptr)
        p.host->request_process (p.host);
    return CLAP_PROCESS_CONTINUE;
}

#ifndef ANVIL_SP16
// Melodee's screen ---------------------------------------------------------------------------------------------

constexpr uint64_t screenRestMs = 4000; // stopped and left alone this long, the page rests

hdui::Host hostOf (const melodee_screen_frame_t* f)
{
    hdui::Host h;
    h.nowMs = f->time_ms;
    h.accent = 0xff000000u | (f->colour & 0x00ffffffu);
    h.shift = f->shift != 0;
    h.playing = f->playing != 0;
    for (int k = 0; k < 3; ++k)
        h.pot[k] = f->pots[k], h.engaged[k] = f->pots_live[k] != 0;
    return h;
}

bool screenDraw (const void* plugin, const melodee_screen_frame_t* f)
{
    if (plugin == nullptr || f == nullptr || f->pixels == nullptr
        || f->area != MELODEE_SCREEN_PAGE
        || f->width != (uint32_t) hdui::width || f->height != (uint32_t) hdui::height
        || f->stride < f->width)
        return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    const hdui::Host h = hostOf (f);
    p.screen.update (h.nowMs);
    const bool drew = p.screen.paint (h, f->pixels, (int) f->stride, f->redraw_all != 0);
    p.keys.offer (p.host, p.screen.takes());
    bool busy = p.screenTouched || f->redraw_all != 0 || f->playing != 0;
    for (int k = 0; k < 3; ++k)
        if (f->pots[k] != p.shownPots[k])
            p.shownPots[k] = f->pots[k], busy = true;
    p.screenTouched = false;
    if (busy)
        p.screenBusyMs = h.nowMs;
    // The next pose while something moves (Melodee keeps painting while the idle instrument sleeps); at rest, none.
    if (p.hostScreen != nullptr && (h.nowMs < p.screenBusyMs || h.nowMs - p.screenBusyMs < screenRestMs))
        p.hostScreen->redraw (p.host, 0);
    return drew;
}

// Values and button presses from either page. The host is told now, on this main-thread call, because a host may
// not run the plug-in soon enough to hear them from process() (Melodee does not run a sleeping instrument, and its
// request_flush waits for the next block). The output events still follow for hosts that record them.
void publishEdits (Plugin& p, const hdui::Edits& edits)
{
    bool changed = false, pressed = false;
    for (int i = 0; i < edits.count; ++i)
    {
        const auto& edit = edits.list[i];
        if (edit.press)
            p.pressFrame.store (p.framesDone.load (std::memory_order_relaxed), std::memory_order_release), pressed = true;
        if (edit.press && edit.id >= auditionId && edit.id < auditionId + 8)
        {
            p.audition.store ((int) (edit.id - auditionId), std::memory_order_release);
            continue;
        }
        const int index = paramIndex (edit.id);
        if (index < 0)
            continue;
        if (edit.press)
            p.presses.fetch_or (1ull << index, std::memory_order_release);
        else
        {
            p.values[index].store (clampParam (paramTable[index], edit.value), std::memory_order_relaxed);
            p.outgoing.fetch_or (1ull << index, std::memory_order_release);
            p.mainChanged.store (true, std::memory_order_release);
            textMoved (p, edit.id);
            changed = true;
        }
    }
    if (changed && p.hostParams != nullptr)
    {
        if (p.hostParams->rescan != nullptr)
            p.hostParams->rescan (p.host, CLAP_PARAM_RESCAN_VALUES);
        if (p.hostParams->request_flush != nullptr)
            p.hostParams->request_flush (p.host);
    }
    // A press, or a value the engine should take: ask to be run (a host that put the plug-in to sleep wakes it).
    if ((changed || pressed) && p.host != nullptr && p.host->request_process != nullptr)
        p.host->request_process (p.host);
}

bool screenInput (const void* plugin, const melodee_screen_input_t* e)
{
    if (plugin == nullptr || e == nullptr || e->kind > SAMPLE_SCREEN_ERASE)
        return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    if (e->kind > SAMPLE_SCREEN_STEP && ! p.keys.takes (p.screen.takes(), e->kind))
        return false;
    p.screenTouched = true; // the page animates again from its next paint
    hdui::Edits edits;
    const bool used = p.screen.input ((hdui::Key) e->kind, e->value, e->shift != 0, edits);
    p.keys.offer (p.host, p.screen.takes());
    publishEdits (p, edits);
    if (used && p.hostScreen != nullptr)
        p.hostScreen->redraw (p.host, edits.count != 0 ? MELODEE_SCREEN_RUN : 0);
    return used;
}

void screenControls (const void* plugin, uint32_t ids[3])
{
    if (plugin == nullptr || ids == nullptr)
        return;
    uint32_t chosen[3];
    of (static_cast<const clap_plugin*> (plugin)).screen.knobs (chosen);
    for (int k = 0; k < 3; ++k)
        ids[k] = chosen[k] == hdui::noParam ? MELODEE_SCREEN_NO_CONTROL : chosen[k];
}

const melodee_screen_t screenExtension { screenDraw, screenInput, screenControls };
#endif

// sp16plugins screen (org.sixteen.screen/2 and /1), remote-controls (SPEC 6.2), and optional timer-support.

// A value the SP-16 page changed marks the host's state dirty once, when no drag is open: a drag at its end, any
// other edit at once.
void markSp16Edits (Plugin& p)
{
    if (! p.sp16Unsaved || p.openGestureParam != hdui::noParam)
        return;
    p.sp16Unsaved = false;
    if (p.hostState != nullptr && p.hostState->mark_dirty != nullptr)
        p.hostState->mark_dirty (p.host);
}

void publishSp16Edits (Plugin& p, uint32_t nextDrag, const hdui::Edits& edits)
{
    bool changed = false, pressed = false, gestureChanged = false;
    // If switching directly from one dragged parameter to another, close the previous gesture first.
    if (nextDrag != hdui::noParam && p.openGestureParam != hdui::noParam && p.openGestureParam != nextDrag)
    {
        pushScreenEvent (p, Plugin::ScreenEvKind::GestureEnd, p.openGestureParam);
        p.openGestureParam = hdui::noParam;
        gestureChanged = true;
    }
    // Begin a new drag gesture when a drag starts on a parameter.
    if (nextDrag != hdui::noParam && p.openGestureParam != nextDrag)
    {
        pushScreenEvent (p, Plugin::ScreenEvKind::GestureBegin, nextDrag);
        p.openGestureParam = nextDrag;
        gestureChanged = true;
    }
    for (int i = 0; i < edits.count; ++i)
    {
        const auto& edit = edits.list[i];
        if (edit.press)
            p.pressFrame.store (p.framesDone.load (std::memory_order_relaxed), std::memory_order_release), pressed = true;
        if (edit.press && edit.id >= auditionId && edit.id < auditionId + 8)
        {
            p.audition.store ((int) (edit.id - auditionId), std::memory_order_release);
            continue;
        }
        const int index = paramIndex (edit.id);
        if (index < 0)
            continue;
        if (edit.press)
            p.presses.fetch_or (1ull << index, std::memory_order_release);
        else
        {
            const float clamped = clampParam (paramTable[index], edit.value);
            p.values[index].store (clamped, std::memory_order_relaxed);
            p.mainChanged.store (true, std::memory_order_release);
            textMoved (p, edit.id);
            const bool standalone = p.openGestureParam != edit.id;
            if (standalone)
                pushScreenEvent (p, Plugin::ScreenEvKind::GestureBegin, edit.id);
            pushScreenEvent (p, Plugin::ScreenEvKind::ParamValue, edit.id, clamped);
            if (standalone)
                pushScreenEvent (p, Plugin::ScreenEvKind::GestureEnd, edit.id);
            changed = true;
        }
    }
    // If a drag ended on this same touch event (e.g. UP after a move), close its gesture after the final value.
    if (nextDrag == hdui::noParam && p.openGestureParam != hdui::noParam)
    {
        pushScreenEvent (p, Plugin::ScreenEvKind::GestureEnd, p.openGestureParam);
        p.openGestureParam = hdui::noParam;
        gestureChanged = true;
    }
    if ((changed || gestureChanged) && p.hostParams != nullptr)
    {
        if (changed && p.hostParams->rescan != nullptr)
            p.hostParams->rescan (p.host, CLAP_PARAM_RESCAN_VALUES);
        if (p.hostParams->request_flush != nullptr)
            p.hostParams->request_flush (p.host);
    }
    if ((changed || pressed || gestureChanged) && p.host != nullptr && p.host->request_process != nullptr)
        p.host->request_process (p.host);
    p.sp16Unsaved |= changed;
    markSp16Edits (p);
}

// `asked`: also when the screen's page stays the same (a tap on the tab already shown, SPEC 6.2).
void suggestSp16Page (Plugin& p, uint32_t prevPage, bool asked = false)
{
    const uint32_t nowPage = p.screen16.currentPageId ();
    if ((asked || nowPage != prevPage) && p.hostRemote != nullptr && p.hostRemote->suggest_page != nullptr)
        p.hostRemote->suggest_page (p.host, nowPage);
}

void sixteenCloseCommon (Plugin& p)
{
    p.screen16.close ();
    if (p.openGestureParam != hdui::noParam)
    {
        pushScreenEvent (p, Plugin::ScreenEvKind::GestureEnd, p.openGestureParam);
        p.openGestureParam = hdui::noParam;
        if (p.hostParams != nullptr && p.hostParams->request_flush != nullptr)
            p.hostParams->request_flush (p.host);
        if (p.active && p.host != nullptr && p.host->request_process != nullptr)
            p.host->request_process (p.host);
    }
    markSp16Edits (p); // a drag the closing page ended
}

// clap.remote-controls (SPEC 6.2)
uint32_t remoteControlsCount (const clap_plugin*) { return ScreenSp16::remotePageCount; }
bool remoteControlsGet (const clap_plugin*, uint32_t index, clap_remote_controls_page_t* page)
{
    return ScreenSp16::remotePage (index, page);
}
const clap_plugin_remote_controls_t remoteControlsExtension { remoteControlsCount, remoteControlsGet };

// clap.timer-support: drives the animated masthead under org.sixteen.screen/2 when the host offers timers.
void pluginOnTimer (const clap_plugin* plugin, clap_id timerId)
{
    auto& p = of (plugin);
    if (timerId == p.screenTimerId)
        askRedraw16 (p);
}
const clap_plugin_timer_support_t timerExtension { pluginOnTimer };

// org.sixteen.screen/2 (SPEC 9.1)
bool sixteenV2PreferredSize (const void*, uint16_t* w, uint16_t* h)
{
    if (w == nullptr || h == nullptr)
        return false;
    *w = SIXTEEN_SCREEN_DEFAULT_WIDTH;
    *h = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
    return true;
}

void sixteenV2Open (const void* plugin, uint16_t, uint16_t)
{
    if (plugin == nullptr)
        return;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    p.screen16.open ();
    clearRedraw16 (p);
    if (p.screenTimerId == CLAP_INVALID_ID && p.hostTimer != nullptr && p.hostTimer->register_timer != nullptr)
    {
        clap_id id = CLAP_INVALID_ID;
        if (p.hostTimer->register_timer (p.host, (uint32_t) hdui::torus::frameMs, &id))
            p.screenTimerId = id;
    }
    if (p.hostRemote != nullptr && p.hostRemote->suggest_page != nullptr)
        p.hostRemote->suggest_page (p.host, p.screen16.currentPageId ());
    askRedraw16 (p);
}

void sixteenV2Close (const void* plugin)
{
    if (plugin == nullptr)
        return;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    if (p.screenTimerId != CLAP_INVALID_ID && p.hostTimer != nullptr && p.hostTimer->unregister_timer != nullptr)
    {
        p.hostTimer->unregister_timer (p.host, p.screenTimerId);
        p.screenTimerId = CLAP_INVALID_ID;
    }
    sixteenCloseCommon (p);
}

uint32_t sixteenV2Render (const void* plugin, const sixteen_screen_surface_t* surface, bool force,
                          sixteen_screen_rect_t* dirty, uint32_t maxDirty)
{
    if (plugin == nullptr || surface == nullptr || surface->pixels == nullptr
        || surface->struct_size < offsetof (sixteen_screen_surface_t, now_ms) + sizeof (surface->now_ms)
        || surface->version != SIXTEEN_SCREEN_VERSION || surface->stride < surface->width)
        return 0;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    clearRedraw16 (p);
    return p.screen16.paintV2 (surface->pixels, (int) surface->width, (int) surface->height, (int) surface->stride,
                               surface->now_ms, force, dirty, maxDirty);
}

bool sixteenTouchCommon (const void* plugin, int32_t phase, int32_t x, int32_t y, bool suggest)
{
    if (plugin == nullptr)
        return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    const uint32_t prevPage = p.screen16.currentPageId ();
    const uint32_t prevDrag = p.screen16.draggingParam ();
    hdui::Edits edits;
    const bool used = p.screen16.touch ((int) phase, (int) x, (int) y, edits);
    const uint32_t nextDrag = p.screen16.draggingParam ();
    if (edits.count != 0 || prevDrag != nextDrag)
        publishSp16Edits (p, nextDrag, edits);
    if (suggest)
        suggestSp16Page (p, prevPage, phase == SIXTEEN_TOUCH_DOWN && ScreenSp16::tabAt ((int) x, (int) y) >= 0);
    return used;
}

bool sixteenTurnCommon (const void* plugin, int32_t delta, bool suggest)
{
    if (plugin == nullptr)
        return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    const uint32_t prevPage = p.screen16.currentPageId ();
    const bool used = p.screen16.turn ((int) delta);
    if (suggest)
        suggestSp16Page (p, prevPage);
    return used;
}

bool sixteenPushCommon (const void* plugin, bool suggest)
{
    if (plugin == nullptr)
        return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    const uint32_t prevPage = p.screen16.currentPageId ();
    const uint32_t drag = p.screen16.draggingParam ();
    hdui::Edits edits;
    const bool used = p.screen16.push (edits);
    if (edits.count != 0)
        publishSp16Edits (p, drag, edits);
    if (suggest)
        suggestSp16Page (p, prevPage);
    return used;
}

bool sixteenV2Touch (const void* plugin, int32_t phase, int32_t x, int32_t y) { return sixteenTouchCommon (plugin, phase, x, y, true); }
bool sixteenV2Turn (const void* plugin, int32_t delta) { return sixteenTurnCommon (plugin, delta, true); }
bool sixteenV2Push (const void* plugin) { return sixteenPushCommon (plugin, true); }

const sixteen_plugin_screen_t sixteenV2Extension { sizeof (sixteen_plugin_screen_t),
                                                   SIXTEEN_SCREEN_VERSION,
                                                   sixteenV2PreferredSize,
                                                   sixteenV2Open,
                                                   sixteenV2Close,
                                                   sixteenV2Render,
                                                   sixteenV2Touch,
                                                   sixteenV2Turn,
                                                   sixteenV2Push };

// org.sixteen.screen/1 (SPEC 9.2, frozen: kept beside /2 for v1 hosts)
void sixteenV1Open (const void* plugin)
{
    if (plugin != nullptr)
        of (static_cast<const clap_plugin*> (plugin)).screen16.open ();
}

void sixteenV1Close (const void* plugin)
{
    if (plugin != nullptr)
        sixteenCloseCommon (of (static_cast<const clap_plugin*> (plugin)));
}

bool sixteenV1Render (const void* plugin, const sixteen_screen_surface_v1_t* surface, bool force)
{
    if (plugin == nullptr || surface == nullptr || surface->pixels == nullptr
        || surface->width != SIXTEEN_SCREEN_V1_WIDTH || surface->height != SIXTEEN_SCREEN_V1_HEIGHT
        || surface->stride < surface->width)
        return false;
    return of (static_cast<const clap_plugin*> (plugin)).screen16.paint (surface->pixels, (int) surface->stride, surface->now_ms, force);
}

bool sixteenV1Touch (const void* plugin, int32_t phase, int32_t x, int32_t y) { return sixteenTouchCommon (plugin, phase, x, y, false); }
bool sixteenV1Turn (const void* plugin, int32_t delta) { return sixteenTurnCommon (plugin, delta, false); }
bool sixteenV1Push (const void* plugin) { return sixteenPushCommon (plugin, false); }

bool sixteenV1Knobs (const void* plugin, uint32_t ids[6], char tab[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE])
{
    if (plugin == nullptr || ids == nullptr || tab == nullptr)
        return false;
    return of (static_cast<const clap_plugin*> (plugin)).screen16.knobs (ids, tab);
}

const sixteen_plugin_screen_v1_t sixteenV1Extension { sixteenV1Open,  sixteenV1Close, sixteenV1Render, sixteenV1Touch,
                                                      sixteenV1Turn,  sixteenV1Push,  sixteenV1Knobs };

// org.sixteen.transpose/1 (SPEC 4.10): a key here names a step, or in Notes: Pitch a step's pitch, and the sequence
// needs no key at all. A host that knows this leaves its track transpose out of the keys and sends it here; it is the
// track's, so no state saves it and no load changes it.
void setTranspose (const clap_plugin* plugin, int32_t semitones) { of (plugin).engine.setTranspose (semitones); }
const sixteen_plugin_transpose_t transposeExtension { sizeof (sixteen_plugin_transpose_t), SIXTEEN_TRANSPOSE_VERSION, setTranspose };

const void* pluginExtension (const clap_plugin*, const char* id)
{
#ifndef ANVIL_SP16
    // The Sample Plugin SDK's ID for the same table, for a host that knows only that one.
    if (std::strcmp (id, MELODEE_SCREEN_CLAP) == 0 || std::strcmp (id, SAMPLE_SCREEN_CLAP) == 0) return &screenExtension;
#endif
    if (std::strcmp (id, SIXTEEN_EXT_SCREEN) == 0) return &sixteenV2Extension;
    if (std::strcmp (id, SIXTEEN_EXT_SCREEN_V1) == 0) return &sixteenV1Extension;
    if (std::strcmp (id, SIXTEEN_EXT_TRANSPOSE) == 0) return &transposeExtension;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &paramsExtension;
    if (std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS) == 0 || std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS_COMPAT) == 0)
        return &remoteControlsExtension;
    if (std::strcmp (id, CLAP_EXT_TIMER_SUPPORT) == 0) return &timerExtension;
    if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &stateExtension;
    if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audioExtension;
    if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &noteExtension;
    if (std::strcmp (id, CLAP_EXT_PRESET_LOAD) == 0 || std::strcmp (id, CLAP_EXT_PRESET_LOAD_COMPAT) == 0) return &presetExtension;
    return nullptr;
}

// The host's call back to the main thread (asked for by textMoved): the steps' Pitch texts changed with Quantize.
void pluginMainThread (const clap_plugin* plugin)
{
    auto& p = of (plugin);
    if (p.textStale.exchange (false, std::memory_order_acquire) && p.hostParams != nullptr && p.hostParams->rescan != nullptr)
        p.hostParams->rescan (p.host, CLAP_PARAM_RESCAN_TEXT);
}

// Factory -----------------------------------------------------------------------------------------------------

uint32_t factoryCount (const clap_plugin_factory*) { return 1; }
const clap_plugin_descriptor* factoryDescriptor (const clap_plugin_factory*, uint32_t index) { return index == 0 ? &descriptor : nullptr; }

const clap_plugin* factoryCreate (const clap_plugin_factory*, const clap_host* host, const char* id)
{
    if (host == nullptr || id == nullptr || ! clap_version_is_compatible (host->clap_version) || std::strcmp (id, descriptor.id) != 0)
        return nullptr;
    void* memory = ::operator new (sizeof (Plugin), std::align_val_t (64), std::nothrow);
    if (memory == nullptr)
        return nullptr;
    auto* p = new (memory) Plugin();
    p->host = host;
    p->clap = { &descriptor, p, pluginInit, pluginDestroy, pluginActivate, pluginDeactivate, pluginStart, pluginStop,
                pluginReset, pluginProcess, pluginExtension, pluginMainThread };
    return &p->clap;
}

const clap_plugin_factory factory { factoryCount, factoryDescriptor, factoryCreate };

// Preset discovery: one provider, one location inside the plug-in, the presets of presets.h. Nothing to allocate:
// the provider is a constant.
const clap_preset_discovery_provider_descriptor presetProviderDescriptor { CLAP_VERSION, "com.hdslave.anvil.presets",
                                                                           "hdslave Anvil presets", "hdslave" };

bool providerInit (const clap_preset_discovery_provider* provider)
{
    const auto* indexer = static_cast<const clap_preset_discovery_indexer*> (provider->provider_data);
    const clap_preset_discovery_location location { CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Factory",
                                                    CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr };
    return indexer->declare_location (indexer, &location);
}

void providerDestroy (const clap_preset_discovery_provider* provider) { delete provider; }

bool providerMetadata (const clap_preset_discovery_provider*, uint32_t kind, const char*, const clap_preset_discovery_metadata_receiver* r)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN)
        return false;
    const clap_universal_plugin_id plugin { "clap", descriptor.id };
    for (const auto& preset : presetTable)
    {
        if (! r->begin_preset (r, preset.name, preset.key))
            break;
        r->add_plugin_id (r, &plugin);
        r->set_flags (r, CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
        r->add_creator (r, "hdslave");
    }
    return true;
}

const void* providerExtension (const clap_preset_discovery_provider*, const char*) { return nullptr; }

uint32_t presetFactoryCount (const clap_preset_discovery_factory*) { return 1; }
const clap_preset_discovery_provider_descriptor* presetFactoryDescriptor (const clap_preset_discovery_factory*, uint32_t index)
{
    return index == 0 ? &presetProviderDescriptor : nullptr;
}
const clap_preset_discovery_provider* presetFactoryCreate (const clap_preset_discovery_factory*, const clap_preset_discovery_indexer* indexer,
                                                           const char* id)
{
    if (indexer == nullptr || id == nullptr || std::strcmp (id, presetProviderDescriptor.id) != 0)
        return nullptr;
    // provider_data holds the indexer, which init() declares the location to.
    return new (std::nothrow) clap_preset_discovery_provider { &presetProviderDescriptor, const_cast<clap_preset_discovery_indexer*> (indexer),
                                                               providerInit, providerDestroy, providerMetadata, providerExtension };
}

const clap_preset_discovery_factory presetFactory { presetFactoryCount, presetFactoryDescriptor, presetFactoryCreate };

bool entryInit (const char*) { return true; }
void entryDeinit() {}
const void* entryFactory (const char* id)
{
    if (std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0) return &factory;
    if (std::strcmp (id, CLAP_PRESET_DISCOVERY_FACTORY_ID) == 0 || std::strcmp (id, CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT) == 0)
        return &presetFactory;
    return nullptr;
}
} // namespace
} // namespace anvil

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry { CLAP_VERSION, anvil::entryInit, anvil::entryDeinit, anvil::entryFactory };
