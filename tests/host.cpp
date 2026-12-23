// Loads Anvil.clap as a host does and checks it: description and ports, parameters, state, presets, the sequencer against
// the host's transport (timing to the sample, stop, restart, jumps, a loop that wraps inside a block), the same
// output whatever the block size, the buttons, MIDI triggering, a softer step in a louder one's attack and bounded
// output at extreme settings. Writes demo renders as WAV files into the output folder.
//   host Anvil.clap OUT_FOLDER Anvil-loadhook.clap
// (the third: the plug-in built with HDSLAVE_LOAD_HOOK, for testBlockInsideLoad)
#include "wav.h"
#include "png.h"
#include "../src/melodee_screen.h"
#include "../src/sample_screen.h"
#include <sixteen/screen.h>
#include <sixteen/screen-v1.h>
#include <sixteen/transpose.h>
#include "retired_presets.h"

#include <clap/clap.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <tuple>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace
{
int failures = 0, checks = 0;
#define CHECK(c) do { ++checks; if (! (c)) { ++failures; std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

const clap_plugin_entry* entry = nullptr;
const clap_plugin_factory* factory = nullptr;

// The host side: log, and the two a preset load tells (counted); the plug-in must cope without the rest.
int rescans = 0, textRescans = 0, callbacks = 0, flushes = 0, paints = 0, processRequests = 0, presetsLoaded = 0, presetErrors = 0;
int redraw16Requests = 0, remoteChangedCount = 0;
std::vector<clap_id> suggestedPages;
clap_id nextTimerId = 100;
std::vector<std::pair<clap_id, uint32_t>> registeredTimers;
std::vector<clap_id> unregisteredTimers;
// clap.state's mark_dirty, offered only while testSixteenSaveMarks plays an SP-16 host (freesp16 saves only a state
// marked dirty); every other test runs without it, as before.
bool offerHostState = false;
int stateMarks = 0;
// The hook a test build of the plug-in (HDSLAVE_LOAD_HOOK) calls at each step of a load: `loadPoint` runs there.
std::function<void (int)> loadPoint;
struct LoadHook { void (*point) (const clap_host*, int step); };
const LoadHook loadHook { [] (const clap_host*, int step) { if (loadPoint) loadPoint (step); } };

// A host with the MPC's printed keys to hand over (sample_screen.h), while testPageKeys plays one.
bool mpcHost = false;
uint32_t pageKeys = 0;
const void* hostExtension (const clap_host*, const char* id)
{
    static const sample_screen_host_2_t mpc { [] (const void*, uint32_t) {}, [] (const void*, uint32_t keys) { pageKeys = keys; }, nullptr };
    if (mpcHost && std::strcmp (id, SAMPLE_SCREEN_CLAP_HOST_2) == 0) return &mpc;
    static const clap_host_state hostState { [] (const clap_host*) { ++stateMarks; } };
    if (offerHostState && std::strcmp (id, CLAP_EXT_STATE) == 0) return &hostState;
    if (std::strcmp (id, "hdslave.test.load-point") == 0) return &loadHook;
    static const clap_host_log log { [] (const clap_host*, clap_log_severity s, const char* m) { std::printf ("  [plug-in log %d] %s\n", (int) s, m); } };
    static const clap_host_params params { [] (const clap_host*, clap_param_rescan_flags f) {
                                               rescans += (f & CLAP_PARAM_RESCAN_VALUES) != 0;
                                               textRescans += (f & CLAP_PARAM_RESCAN_TEXT) != 0;
                                           },
                                           [] (const clap_host*, clap_id, clap_param_clear_flags) {}, [] (const clap_host*) { ++flushes; } };
    static const melodee_screen_host_t screen { [] (const void*, uint32_t) { ++paints; } };
    if (std::strcmp (id, MELODEE_SCREEN_CLAP_HOST) == 0) return &screen;
    static const sixteen_host_screen_t screen16 { sizeof (sixteen_host_screen_t), SIXTEEN_SCREEN_VERSION,
                                                  [] (const void*) { ++redraw16Requests; } };
    if (std::strcmp (id, SIXTEEN_EXT_SCREEN_HOST) == 0) return &screen16;
    static const clap_host_remote_controls_t remote {
        [] (const clap_host*) { ++remoteChangedCount; },
        [] (const clap_host*, clap_id pageId) { suggestedPages.push_back (pageId); },
    };
    if (std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS) == 0 || std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS_COMPAT) == 0)
        return &remote;
    static const clap_host_timer_support_t timer {
        [] (const clap_host*, uint32_t periodMs, clap_id* timerId) {
            if (timerId == nullptr) return false;
            *timerId = nextTimerId++;
            registeredTimers.push_back ({ *timerId, periodMs });
            return true;
        },
        [] (const clap_host*, clap_id timerId) {
            unregisteredTimers.push_back (timerId);
            return true;
        },
    };
    if (std::strcmp (id, CLAP_EXT_TIMER_SUPPORT) == 0) return &timer;
    static const clap_host_preset_load presetLoad {
        [] (const clap_host*, uint32_t, const char*, const char*, int32_t, const char*) { ++presetErrors; },
        [] (const clap_host*, uint32_t, const char*, const char*) { ++presetsLoaded; },
    };
    if (std::strcmp (id, CLAP_EXT_LOG) == 0) return &log;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &params;
    if (std::strcmp (id, CLAP_EXT_PRESET_LOAD) == 0) return &presetLoad;
    return nullptr;
}

clap_host host {
    CLAP_VERSION, nullptr, "Anvil test host", "tests", "", "1",
    hostExtension, [] (const clap_host*) {}, [] (const clap_host*) { ++processRequests; }, [] (const clap_host*) { ++callbacks; },
};

// Input events for one process call, in time order.
struct Events
{
    struct Any { union { clap_event_header header; clap_event_param_value param; clap_event_note note; clap_event_midi midi; }; };
    std::vector<Any> list;
    clap_input_events in { this, [] (const clap_input_events* e) { return (uint32_t) static_cast<const Events*> (e->ctx)->list.size(); },
                           [] (const clap_input_events* e, uint32_t i) { return &static_cast<const Events*> (e->ctx)->list[i].header; } };
    void param (uint32_t time, clap_id id, double value)
    {
        Any a {};
        a.param = { { sizeof (clap_event_param_value), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 }, id, nullptr, -1, -1, -1, -1, value };
        list.push_back (a);
    }
    void note (uint32_t time, uint16_t type, int16_t key, double velocity, int32_t id = -1,
               int16_t channel = 0, int16_t port = 0)
    {
        Any a {};
        a.note = { { sizeof (clap_event_note), time, CLAP_CORE_EVENT_SPACE_ID, type, 0 }, id, port, channel, key, velocity };
        list.push_back (a);
    }
    // Raw MIDI, as a host with the MIDI dialect sends it (hdslaveOS forwards CC 120 / 123 this way).
    void midi (uint32_t time, uint8_t status, uint8_t a1, uint8_t a2)
    {
        Any a {};
        a.midi = { { sizeof (clap_event_midi), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 }, 0, { status, a1, a2 } };
        list.push_back (a);
    }
    void sort() { std::stable_sort (list.begin(), list.end(), [] (const Any& a, const Any& b) { return a.header.time < b.header.time; }); }
};

// What the plug-in sends back: parameter values and gestures it changed itself. A host whose queue is full refuses
// a try_push: `refuseAll` refuses every event, `rejectedParam` the values and gestures of one parameter.
struct OutEvents
{
    struct StreamEvent { uint16_t type; clap_id id; double value; uint32_t time; };
    std::vector<std::pair<clap_id, double>> values;
    std::vector<uint32_t> times; // each value's frame in its block
    std::vector<uint32_t> flags; // each value's event flags
    std::vector<StreamEvent> stream;
    clap_id rejectedParam = CLAP_INVALID_ID;
    bool refuseAll = false;
    clap_output_events out { this, [] (const clap_output_events* o, const clap_event_header* h) {
        auto* self = static_cast<OutEvents*> (o->ctx);
        if (self->refuseAll)
            return false;
        if (h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* v = reinterpret_cast<const clap_event_param_value*> (h);
            if (v->param_id == self->rejectedParam)
                return false;
            self->values.push_back ({ v->param_id, v->value });
            self->times.push_back (h->time);
            self->flags.push_back (h->flags);
            self->stream.push_back ({ h->type, v->param_id, v->value, h->time });
        }
        else if (h->space_id == CLAP_CORE_EVENT_SPACE_ID
                 && (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || h->type == CLAP_EVENT_PARAM_GESTURE_END))
        {
            const auto* g = reinterpret_cast<const clap_event_param_gesture*> (h);
            if (g->param_id == self->rejectedParam)
                return false;
            self->stream.push_back ({ h->type, g->param_id, 0.0, h->time });
        }
        return true;
    } };
    long count (clap_id id, double value) const
    {
        return (long) std::count (values.begin(), values.end(), std::pair<clap_id, double> { id, value });
    }
};

// The transport a block hears: Melodee's way, the place at the block's start counted on by its frames.
struct Transport
{
    bool playing = true;
    double bpm = 120.0, beats = 0.0;
};

struct Instance
{
    const clap_plugin* plugin = nullptr;
    const clap_plugin_params* params = nullptr;
    const clap_plugin_state* state = nullptr;
    const clap_plugin_preset_load* presets = nullptr;
    std::map<std::string, clap_id> ids;
    double rate = 48000.0;

    // `opened`: as a host opens a new Anvil, on HYPNOTIK (0.9.0). Otherwise the parameters' own defaults are loaded
    // before activation (loadDefaults), the patch a new Anvil opened on before 0.9.0, which every other test is written
    // for: what the Default preset loaded until 0.9.0 took it out.
    explicit Instance (double sampleRate = 48000.0, uint32_t maxFrames = 4096, bool opened = false) : rate (sampleRate)
    {
        const auto* d = factory->get_plugin_descriptor (factory, 0);
        plugin = factory->create_plugin (factory, &host, d->id);
        CHECK (plugin != nullptr && plugin->init (plugin));
        params = static_cast<const clap_plugin_params*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state*> (plugin->get_extension (plugin, CLAP_EXT_STATE));
        presets = static_cast<const clap_plugin_preset_load*> (plugin->get_extension (plugin, CLAP_EXT_PRESET_LOAD));
        for (uint32_t i = 0; params && i < params->count (plugin); ++i)
        {
            clap_param_info info {};
            params->get_info (plugin, i, &info);
            ids[info.name] = info.id;
        }
        if (! opened)
            CHECK (loadDefaults());
        CHECK (plugin->activate (plugin, rate, 1, maxFrames));
        CHECK (plugin->start_processing (plugin));
    }
    ~Instance()
    {
        plugin->stop_processing (plugin);
        plugin->deactivate (plugin);
        plugin->destroy (plugin);
    }
    clap_id id (const std::string& name)
    {
        const auto it = ids.find (name);
        if (it == ids.end())
        {
            std::printf ("FAIL no parameter named \"%s\"\n", name.c_str());
            ++failures;
            return CLAP_INVALID_ID;
        }
        return it->second;
    }
    // A factory preset by its load key, as a host's preset browser loads it.
    bool loadPreset (const char* key)
    {
        return presets != nullptr && presets->from_location (plugin, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key);
    }
    // Every parameter at its own default: a state that lists none (the plug-in fills what a state leaves out from the
    // defaults), which sets the values exactly as the Default preset did before 0.9.0.
    bool loadDefaults()
    {
        static const uint8_t none[12] = { 'A', 'N', 'V', 'L', 1, 0, 0, 0, 0, 0, 0, 0 };
        size_t at = 0;
        clap_istream is { &at, [] (const clap_istream* s, void* to, uint64_t n) -> int64_t {
            auto* from = static_cast<size_t*> (s->ctx);
            const size_t k = std::min<size_t> ((size_t) n, sizeof (none) - *from);
            std::memcpy (to, none + *from, k);
            *from += k;
            return (int64_t) k;
        } };
        return state != nullptr && state->load (plugin, &is);
    }
    double value (const std::string& name)
    {
        double v = 0.0;
        params->get_value (plugin, id (name), &v);
        return v;
    }
    // The value whose text is `text` (a choice by its name).
    double valueOf (const std::string& name, const std::string& text)
    {
        double v = 0.0;
        CHECK (params->text_to_value (plugin, id (name), text.c_str(), &v));
        return v;
    }

    // Renders `frames` in blocks of `block`, with `events(frame, list)` adding events for the block starting at
    // `frame`; the transport is asked for each block.
    void render (uint32_t frames, uint32_t block, std::vector<float>& left, std::vector<float>& right,
                 const std::function<Transport (uint64_t)>& transport, const std::function<void (uint64_t, uint32_t, Events&)>& events = {},
                 OutEvents* out = nullptr)
    {
        left.assign (frames, 0.0f);
        right.assign (frames, 0.0f);
        OutEvents ignored;
        for (uint64_t at = 0; at < frames; at += block)
        {
            const uint32_t n = (uint32_t) std::min<uint64_t> (block, frames - at);
            const auto t = transport (at);
            clap_event_transport tr {};
            tr.header = { sizeof (clap_event_transport), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
            tr.flags = CLAP_TRANSPORT_HAS_TEMPO | (t.beats >= 0.0 ? CLAP_TRANSPORT_HAS_BEATS_TIMELINE : 0) | (t.playing ? CLAP_TRANSPORT_IS_PLAYING : 0);
            tr.tempo = t.bpm;
            tr.song_pos_beats = (clap_beattime) std::llround (t.beats * (double) CLAP_BEATTIME_FACTOR);
            Events e;
            if (events)
                events (at, n, e);
            e.sort();
            float* outs[2] = { left.data() + at, right.data() + at };
            clap_audio_buffer buffer {};
            buffer.data32 = outs;
            buffer.channel_count = 2;
            clap_process p {};
            p.steady_time = (int64_t) at;
            p.frames_count = n;
            p.transport = &tr;
            p.audio_outputs = &buffer;
            p.audio_outputs_count = 1;
            p.in_events = &e.in;
            p.out_events = out ? &out->out : &ignored.out;
            CHECK (plugin->process (plugin, &p) != CLAP_PROCESS_ERROR);
        }
    }
    void set (Events& e, const std::string& name, double value) { e.param (0, id (name), value); }
    // Parameter changes before anything plays: one silent, stopped block.
    void setup (const std::vector<std::pair<std::string, double>>& values)
    {
        std::vector<float> l, r;
        render (1, 1, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0)
                for (auto& [name, v] : values)
                    set (e, name, v);
        });
    }
};

// Sample positions where a hit starts: where the signal passes `threshold`, in a rise that began after at least
// `gap` samples below `quiet`.
std::vector<long> onsets (const std::vector<float>& x, float threshold = 1e-3f, float quiet = 1e-4f, long gap = 96)
{
    std::vector<long> found;
    long silent = gap;      // samples below quiet so far
    bool armed = true;      // this rise began after a long enough quiet
    bool counted = false;   // and has been counted
    for (long i = 0; i < (long) x.size(); ++i)
    {
        const float a = std::fabs (x[(size_t) i]);
        if (a < quiet)
        {
            ++silent;
            continue;
        }
        if (silent > 0) // a rise starts here
            armed = silent >= gap, counted = false;
        silent = 0;
        if (armed && ! counted && a > threshold)
            found.push_back (i), counted = true;
    }
    return found;
}

Transport playingFrom (double startBeats, double bpm, double rate, uint64_t at)
{
    return { true, bpm, startBeats + (double) at * bpm / 60.0 / rate };
}

// A short, clean hit on every step: square VCO 1 only, no pitch envelope, fast VCA with the shortest decay.
std::vector<std::pair<std::string, double>> clickPatch (Instance& a)
{
    // VCO 1 at its lowest (4.5 Hz): within an attack the square is a steady level, so every hit starts alike.
    return { { "VCO 1 Freq", 0.0 }, { "VCO 1 Level", 1.0 }, { "VCO 2 Level", 0.0 }, { "Noise Level", 0.0 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 EG Amt", 0.0 },
             { "1-2 FM Amt", 0.0 }, { "VCO EG > FM 1-2 Amt", 0.0 }, { "Cutoff", 1.0 }, { "Resonance", 0.0 }, { "VCF EG Amt", 0.0 },
             { "Noise/VCF Mod", 0.0 }, { "VCA EG", a.valueOf ("VCA EG", "Fast") }, { "VCA Decay", 0.0 }, { "Volume", 0.8 },
             { "Clock Div", a.valueOf ("Clock Div", "1/8") } };
}

void testDescription()
{
    CHECK (factory->get_plugin_count (factory) == 1);
    const auto* d = factory->get_plugin_descriptor (factory, 0);
    CHECK (d != nullptr && std::string (d->name) == "hdslave Anvil" && std::string (d->id) == "com.hdslave.anvil");
    bool instrument = false;
    for (const char* const* f = d->features; f && *f; ++f)
        instrument |= std::strcmp (*f, CLAP_PLUGIN_FEATURE_INSTRUMENT) == 0;
    CHECK (instrument);

    Instance a;
    const auto* audio = static_cast<const clap_plugin_audio_ports*> (a.plugin->get_extension (a.plugin, CLAP_EXT_AUDIO_PORTS));
    const auto* notes = static_cast<const clap_plugin_note_ports*> (a.plugin->get_extension (a.plugin, CLAP_EXT_NOTE_PORTS));
    CHECK (audio && audio->count (a.plugin, true) == 0 && audio->count (a.plugin, false) == 1);
    clap_audio_port_info port {};
    CHECK (audio && audio->get (a.plugin, 0, false, &port) && port.channel_count == 2);
    CHECK (notes && notes->count (a.plugin, true) == 1 && notes->count (a.plugin, false) == 0);
}

void testParameters()
{
    Instance a;
    const uint32_t count = a.params->count (a.plugin);
#ifdef ANVIL_SP16
    CHECK (count == 55 && a.id ("Output Boost") == 54);
    CHECK (a.valueOf ("Output Boost", "+6.0 dB") == 6.0);
    CHECK (a.valueOf ("Output Boost", "30 dB") == 12.0);
    CHECK (a.valueOf ("Output Boost", "-3 dB") == 0.0);
#else
    CHECK (count == 54 && a.ids.count ("Output Boost") == 0);
#endif
    std::map<clap_id, int> seen;
    for (uint32_t i = 0; i < count; ++i)
    {
        clap_param_info info {};
        CHECK (a.params->get_info (a.plugin, i, &info));
        CHECK (++seen[info.id] == 1);
        CHECK (info.min_value <= info.default_value && info.default_value <= info.max_value);
        double v = 0.0;
        CHECK (a.params->get_value (a.plugin, info.id, &v) && v == info.default_value);
        char text[64] = {};
        CHECK (a.params->value_to_text (a.plugin, info.id, v, text, sizeof (text)) && text[0] != 0);
        double back = -1e9;
        CHECK (a.params->text_to_value (a.plugin, info.id, text, &back));
        // Text round trips to the same value, within the display's precision.
        CHECK (std::fabs (back - v) <= 0.02 * (info.max_value - info.min_value) + 1e-9);
    }
    for (const char* name : { "VCO Decay", "Seq Pitch Mod", "Hard Sync", "VCO 1 Freq", "VCO 1 EG Amt", "VCO 1 Wave", "VCO 2 Freq",
                              "VCO 2 EG Amt", "VCO 2 Wave", "1-2 FM Amt", "VCO EG > FM 1-2 Amt", "VCO 1 Level", "Noise Level",
                              "VCO 2 Level", "Cutoff", "Resonance", "VCF Mode", "VCF Decay", "VCF EG Amt", "Noise/VCF Mod", "VCA EG",
                              "VCA Decay", "Volume", "Clock Div", "Run", "Trigger", "Advance", "Pitch 1", "Pitch 8", "Velocity 1", "Velocity 8",
                              "Noise Color", "Length", "Swing", "Notes", "Direction", "Chance", "Ratchet", "Vel > Cutoff",
                              "Pitch > Cutoff", "VCF EG > VCO 2", "Quantize" })
        CHECK (a.ids.count (name) == 1);
}

void testState()
{
    std::vector<float> l1, r1, l2, r2;
    Instance a;
    a.setup ({ { "VCO 1 Freq", 0.31 }, { "1-2 FM Amt", 0.4 }, { "VCO EG > FM 1-2 Amt", -0.6 }, { "Pitch 3", 0.7 }, { "Velocity 5", 0.2 },
               { "Hard Sync", 1.0 }, { "VCF Mode", 1.0 } });
    std::vector<uint8_t> saved;
    clap_ostream os { &saved, [] (const clap_ostream* s, const void* d, uint64_t n) -> int64_t {
        auto* v = static_cast<std::vector<uint8_t>*> (s->ctx);
        v->insert (v->end(), (const uint8_t*) d, (const uint8_t*) d + n);
        return (int64_t) n;
    } };
    CHECK (a.state->save (a.plugin, &os));
    Instance b;
    struct Reader { const std::vector<uint8_t>* v; size_t at; } reader { &saved, 0 };
    clap_istream is { &reader, [] (const clap_istream* s, void* to, uint64_t n) -> int64_t {
        auto* r = static_cast<Reader*> (s->ctx);
        const size_t k = std::min<size_t> ((size_t) n, r->v->size() - r->at);
        std::memcpy (to, r->v->data() + r->at, k);
        r->at += k;
        return (int64_t) k;
    } };
    CHECK (b.state->load (b.plugin, &is));
    for (auto& [name, id] : a.ids)
        CHECK (a.value (name) == b.value (name));
    b.setup ({}); // the same one-frame start as a's
    // A state load settles at once, with no glide, while values set by hand glide; both rest a stopped block
    // first (a silent engine takes its knobs as they are there), and from then the sounds are the same to the bit.
    const auto rest = [] (uint64_t) { return Transport { false, 120.0, 0.0 }; };
    a.render (128, 128, l1, r1, rest);
    b.render (128, 128, l2, r2, rest);
    auto t = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
    a.render (48000, 128, l1, r1, t);
    b.render (48000, 128, l2, r2, t);
    CHECK (l1 == l2 && r1 == r2);
    // A truncated or foreign state is refused.
    std::vector<uint8_t> junk { 'J', 'U', 'N', 'K' };
    Reader bad { &junk, 0 };
    clap_istream isBad { &bad, is.read };
    CHECK (! b.state->load (b.plugin, &isBad));
}

// The factory presets: listed by preset discovery as a host's browser reads them, loaded by key through
// preset-load, each setting every value (the demos check each one's values and sound).
struct Listed { std::string name, key; bool ours = false; uint32_t flags = 0; };
std::vector<Listed> listPresets (int& locations)
{
    std::vector<Listed> out;
    locations = -1;
    const auto* f = static_cast<const clap_preset_discovery_factory*> (entry->get_factory (CLAP_PRESET_DISCOVERY_FACTORY_ID));
    CHECK (f != nullptr && entry->get_factory (CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT) == (const void*) f);
    if (f == nullptr || f->count (f) != 1)
        return out;
    const auto* d = f->get_descriptor (f, 0);
    CHECK (d != nullptr && f->get_descriptor (f, 1) == nullptr);
    struct Index
    {
        std::vector<clap_preset_discovery_location> found;
        clap_preset_discovery_indexer indexer {};
    } index;
    index.indexer = { CLAP_VERSION, "tests", "", "", "1", &index,
                      [] (const clap_preset_discovery_indexer*, const clap_preset_discovery_filetype*) { return true; },
                      [] (const clap_preset_discovery_indexer* i, const clap_preset_discovery_location* l) {
                          static_cast<Index*> (i->indexer_data)->found.push_back (*l);
                          return true;
                      },
                      [] (const clap_preset_discovery_indexer*, const clap_preset_discovery_soundpack*) { return true; },
                      [] (const clap_preset_discovery_indexer*, const char*) -> const void* { return nullptr; } };
    CHECK (f->create (f, &index.indexer, "com.example.other") == nullptr);
    const auto* provider = f->create (f, &index.indexer, d->id);
    CHECK (provider != nullptr && provider->init (provider));
    if (provider == nullptr)
        return out;
    locations = (int) index.found.size();
    CHECK (locations == 1 && index.found[0].kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN && index.found[0].location == nullptr);
    struct Receive
    {
        clap_preset_discovery_metadata_receiver r {};
        static std::vector<Listed>& of (const clap_preset_discovery_metadata_receiver* r) { return *static_cast<std::vector<Listed>*> (r->receiver_data); }
    } receive;
    using R = Receive;
    receive.r.receiver_data = &out;
    receive.r.on_error = [] (const clap_preset_discovery_metadata_receiver*, int32_t, const char*) { CHECK (false); };
    receive.r.begin_preset = [] (const clap_preset_discovery_metadata_receiver* r, const char* name, const char* key) {
        R::of (r).push_back ({ name ? name : "", key ? key : "" });
        return true;
    };
    receive.r.add_plugin_id = [] (const clap_preset_discovery_metadata_receiver* r, const clap_universal_plugin_id* id) {
        R::of (r).back().ours = std::string (id->abi) == "clap" && std::string (id->id) == "com.hdslave.anvil";
    };
    receive.r.set_soundpack_id = [] (const clap_preset_discovery_metadata_receiver*, const char*) {};
    receive.r.set_flags = [] (const clap_preset_discovery_metadata_receiver* r, uint32_t flags) { R::of (r).back().flags = flags; };
    receive.r.add_creator = [] (const clap_preset_discovery_metadata_receiver*, const char*) {};
    receive.r.set_description = [] (const clap_preset_discovery_metadata_receiver*, const char*) {};
    receive.r.set_timestamps = [] (const clap_preset_discovery_metadata_receiver*, clap_timestamp, clap_timestamp) {};
    receive.r.add_feature = [] (const clap_preset_discovery_metadata_receiver*, const char*) {};
    receive.r.add_extra_info = [] (const clap_preset_discovery_metadata_receiver*, const char*, const char*) {};
    CHECK (! provider->get_metadata (provider, CLAP_PRESET_DISCOVERY_LOCATION_FILE, "/nowhere.preset", &receive.r));
    CHECK (out.empty());
    CHECK (provider->get_metadata (provider, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, &receive.r));
    provider->destroy (provider);
    return out;
}

void testPresets()
{
    int locations = 0;
    const auto listed = listPresets (locations);
    std::vector<std::string> names, keys;
    for (const auto& p : listed)
    {
        names.push_back (p.name), keys.push_back (p.key);
        CHECK (p.ours && (p.flags & CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT) != 0);
    }
    // 0.10.0: Acid Steps is called Swing Line, under its old key; the owner's four patches from the MPC at the end.
    CHECK ((names == std::vector<std::string> { "HYPNOTIK", "FM Perc", "Sync Bass", "Swing Line", "Growl Morph", "Ratio Steps",
                                                "Tidal Morph", "Glass Bells", "Metal Hats", "DIGITS", "Gel", "Snapperz",
                                                "Woodblock", "Zinc Hats Alt" }));
    CHECK ((keys == std::vector<std::string> { "hypnotik", "fm-perc", "sync-bass", "acid-steps", "growl-morph", "ratio-steps",
                                               "tidal-morph", "glass-bells", "metal-hats", "digits", "gel", "snapperz",
                                               "woodblock", "zinc-hats" }));

    Instance a;
    CHECK (a.presets != nullptr);
    // Unknown keys and kinds are refused, and the host hears why.
    const int errors = presetErrors;
    CHECK (! a.loadPreset ("no-such-preset") && ! a.loadPreset (nullptr));
    CHECK (! a.presets->from_location (a.plugin, CLAP_PRESET_DISCOVERY_LOCATION_FILE, "/nowhere", "fm-perc"));
    CHECK (presetErrors == errors + 3);
    // 0.9.0 and 0.10.0: the seventeen presets the owner took out are refused too, the host told why, and nothing moves. A
    // project that was saved on one keeps its sound: hdslaveOS restores the state, and keeps only the preset's name.
    a.setup ({ { "Volume", 0.1 }, { "Cutoff", 0.2 } });
    for (const auto& retired : retiredPresets)
    {
        const int before = presetErrors;
        CHECK (! a.loadPreset (retired.key) && presetErrors == before + 1);
        CHECK (std::fabs (a.value ("Volume") - 0.1) < 1.0e-6 && std::fabs (a.value ("Cutoff") - 0.2) < 1.0e-6);
        CHECK (std::find (keys.begin(), keys.end(), retired.key) == keys.end()); // and never given to another preset
    }
    CHECK (retiredPresets.size() == 17);
    // A preset sets everything, whatever was turned before: what it lists, and the rest back to the defaults. The host
    // is told the values moved.
    a.setup ({ { "Volume", 0.1 }, { "Cutoff", 0.2 }, { "Hard Sync", 1.0 }, { "Pitch 4", 0.5 }, { "Clock Div", 7.0 }, { "Notes", 1.0 } });
    const int rescanned = rescans, loaded = presetsLoaded;
    CHECK (a.loadPreset ("fm-perc"));
    CHECK (rescans == rescanned + 1 && presetsLoaded == loaded + 1);
    for (uint32_t i = 0; i < a.params->count (a.plugin); ++i)
    {
        clap_param_info info {};
        a.params->get_info (a.plugin, i, &info);
        double v = -1.0;
        a.params->get_value (a.plugin, info.id, &v);
        const std::string name = info.name;
        if (name == "Volume" || name == "Hard Sync" || name == "Notes")
            CHECK (v == info.default_value);
    }
    CHECK (a.value ("Cutoff") == (double) 0.7f && a.value ("Pitch 4") == (double) -0.3f && a.value ("Clock Div") == a.valueOf ("Clock Div", "1/16"));
    // Loaded while playing: the next block plays it (here, Tidal Morph's 1/4 steps instead of the 1/32 just set).
    std::vector<float> l, r;
    Instance b;
    b.setup ({ { "Clock Div", b.valueOf ("Clock Div", "1/32") } });
    auto t = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
    b.render (128, 128, l, r, t);
    CHECK (b.loadPreset ("tidal-morph") && b.value ("Clock Div") == b.valueOf ("Clock Div", "1/4"));
    b.render (48000, 128, l, r, t);
    bool finite = true;
    for (float s : l)
        finite &= std::isfinite (s);
    CHECK (finite);
}

// 0.9.0: a new Anvil opens on HYPNOTIK, first in the table, the patch its owner saved on the MPC from Anvil 0.8.0.
// These are that save's bytes: Anvil's own state, as hdslaveOS keeps it inside its user preset file.
const char* const hypnotikSaved = "414e564c0100000036000000000000007368913d090000000681d53e0a000000d0221b3f03000000295c0f3f04000000ee7c3f3f050000000000803f060000003333133f07000000703d4a3f080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e000000643b1f3f0f0000008716193f100000000000000011000000f4fd943e120000003e0a173f1300000000000000140000000000000015000000986e123f16000000d1221b3f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000bc74133f1c00000078e9a6be1d000000128340bf1e000000c0ca213e1f0000001804d63e20000000285c0f3f21000000d57869bf220000000000803f230000000000803f240000000000803f250000007368313f260000000000803f270000000000803f280000000000000029000000c1ca613f2a0000009a99193f";

std::vector<uint8_t> fromHex (const char* hex)
{
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] != 0 && hex[i + 1] != 0; i += 2)
        out.push_back ((uint8_t) std::stoi (std::string (hex + i, 2), nullptr, 16));
    return out;
}

std::vector<uint8_t> saveState (Instance& a)
{
    std::vector<uint8_t> saved;
    clap_ostream os { &saved, [] (const clap_ostream* s, const void* d, uint64_t n) -> int64_t {
        auto* v = static_cast<std::vector<uint8_t>*> (s->ctx);
        v->insert (v->end(), (const uint8_t*) d, (const uint8_t*) d + n);
        return (int64_t) n;
    } };
    CHECK (a.state->save (a.plugin, &os));
    return saved;
}

bool loadState (Instance& a, const std::vector<uint8_t>& bytes)
{
    struct Reader { const std::vector<uint8_t>* v; size_t at; } reader { &bytes, 0 };
    clap_istream is { &reader, [] (const clap_istream* s, void* to, uint64_t n) -> int64_t {
        auto* r = static_cast<Reader*> (s->ctx);
        const size_t k = std::min<size_t> ((size_t) n, r->v->size() - r->at);
        std::memcpy (to, r->v->data() + r->at, k);
        r->at += k;
        return (int64_t) k;
    } };
    return a.state->load (a.plugin, &is);
}

#ifndef ANVIL_SP16
// A value set on Melodee's page: the VCO group's 1-2 FM Amt, edited with the wheel (as testScreen does). Its id and
// value.
std::pair<clap_id, double> pageEdit (Instance& a, int wheel)
{
    const auto* screen = static_cast<const melodee_screen_t*> (a.plugin->get_extension (a.plugin, MELODEE_SCREEN_CLAP));
    const std::pair<uint32_t, int> inputs[] = { { MELODEE_SCREEN_STEP, 1 }, { MELODEE_SCREEN_WHEEL, 1 }, { MELODEE_SCREEN_PUSH, 0 },
                                                { MELODEE_SCREEN_WHEEL, wheel } };
    for (const auto& [kind, value] : inputs)
    {
        melodee_screen_input_t e { kind, value, 0 };
        CHECK (screen->input (a.plugin, &e));
    }
    CHECK (std::fabs (a.value ("1-2 FM Amt") - wheel / 128.0) < 1e-6);
    return { a.id ("1-2 FM Amt"), a.value ("1-2 FM Amt") };
}
#else
// A value set on the SP-16 page: VCF's Cutoff, dragged. Its id and value.
std::pair<clap_id, double> pageEdit (Instance& a, int)
{
    const auto* v1 = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
    const double before = a.value ("Cutoff");
    CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 594, 45)); // VCF
    CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 60, 118));
    CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_MOVE, 60, 150));
    CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_UP, 60, 150));
    CHECK (a.value ("Cutoff") < before - 0.05);
    return { a.id ("Cutoff"), a.value ("Cutoff") };
}
#endif

// A block that runs while a state loads, between two of the main thread's steps (as the audio thread may), hears the
// whole load, settled, or none of it: that block and every one after it are the same, to the bit, as with the load
// just before it or just after it. Before 0.11.4 a block after the load published its values but before it asked for
// the settle took them gliding, and the settle came a block late. The hook build runs a block at each step. Then again
// with a value the page set still waiting when the load starts: the block takes the load whole, or that value alone,
// or nothing yet (the value and the load both at the next block); before 0.11.4 the waiting value let a block take the
// loaded values with no settle.
void testBlockInsideLoad (const clap_plugin_factory* hooked)
{
    const auto* shipped = factory;
    factory = hooked;
    const auto stopped = [] (uint64_t) { return Transport { false, 120.0, 0.0 }; };
    std::vector<uint8_t> state; // far from what plays: quiet, open, ringing filter, short
    {
        Instance s;
        s.setup ({ { "Volume", 0.05 }, { "Cutoff", 1.0 }, { "Resonance", 0.8 }, { "VCA Decay", 0.1 } });
        state = saveState (s);
    }
    for (const bool waiting : { false, true })
    {
        // `where` -1: the load, then the blocks; -2: a block, the load, the rest; -3: a block before the page edit
        // too; else a block at that step of the load.
        auto run = [&] (int where, int* steps)
        {
            Instance a;
            std::vector<float> heard, l, r;
            a.render (1024, 128, l, r, stopped, [&] (uint64_t at, uint32_t, Events& e) {
                if (at == 0) a.set (e, "Trigger", 1.0);
            });
            auto block = [&] {
                a.render (128, 128, l, r, stopped);
                heard.insert (heard.end(), l.begin(), l.end());
                heard.insert (heard.end(), r.begin(), r.end());
            };
            if (where == -3)
                block();
            if (waiting)
                pageEdit (a, 64);
            if (where == -2)
                block();
            loadPoint = [&] (int step) {
                if (steps != nullptr) *steps = std::max (*steps, step);
                if (step == where) block();
            };
            CHECK (loadState (a, state));
            loadPoint = nullptr;
            if (where == -1)
                block();
            for (int i = 0; i < 24; ++i)
                block();
            return heard;
        };
        int steps = 0;
        const auto loadFirst = run (-1, &steps), blockFirst = run (-2, nullptr), blockBefore = run (-3, nullptr);
        CHECK (steps == 5);
        CHECK (loadFirst != blockFirst);
        CHECK (waiting == (blockBefore != blockFirst) && loadFirst != blockBefore);
        for (int step = 1; step <= steps; ++step)
        {
            const auto heard = run (step, nullptr);
            const bool whole = heard == loadFirst, none = heard == blockFirst, held = heard == blockBefore;
            if (! whole && ! none && ! held)
                std::printf ("  a block at step %d of %d of a load%s heard part of it\n", step, steps, waiting ? " (a value waiting)" : "");
            CHECK (whole || none || held);
            CHECK (step != 1 || none);
            CHECK (step != steps || whole);
        }
    }
    factory = shipped;
}

// A preset 0.9.0 or 0.10.0 took out, loaded as a state of its released values (tests/retired_presets.h): what loading
// it did, for the tests built on it.
bool loadRetired (Instance& a, const std::string& key)
{
    const RetiredPreset* retired = findRetired (key);
    if (retired == nullptr)
        return false;
    std::vector<uint8_t> bytes { 'A', 'N', 'V', 'L', 1, 0, 0, 0 };
    const auto put = [&] (const void* p) { bytes.insert (bytes.end(), (const uint8_t*) p, (const uint8_t*) p + 4); };
    const uint32_t count = (uint32_t) retired->values.size();
    put (&count);
    for (const auto& [name, v] : retired->values)
    {
        const clap_id id = a.id (name);
        put (&id);
        put (&v);
    }
    return loadState (a, bytes);
}

// 0.10.0: the owner's four patches, saved on the MPC from Anvil 0.9.0 (hdslaveOS user presets on the card, 2026-11-28).
// These are the saved states, Anvil's own bytes as hdslaveOS keeps them inside each user preset file.
const std::pair<const char*, const char*> cardPresets[] = {
    { "digits", "414e564c0100000036000000000000000000000009000000b6f3fd3e0a0000000000803f030000005839b43e04000000406065bd050000000000803f060000006666063f070000004060e53e080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e0000000000803f0f000000b29d2f3f100000000000000011000000643b1f3f120000002cb29d3e1300000000000000140000000000000015000000022b073f16000000d1221b3f3200000000c3f53b33000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000f853233f1c00000096430b3f1d00000084c0ca3e1e00000092ed3c3f1f000000806abc3e20000000a8f1523e21000000285c0f3f220000002c87963e230000000000803f240000000000803f250000000000803f260000000000803f270000000000803f280000000000803f29000000c1ca613f2a0000000000803f" },
    { "gel", "414e564c010000003600000000000000d9ceb73e09000000000000000a000000c09bc43c03000000df4f8d3e04000000cdcc4c3e0500000000000000060000006666e63e070000009a99193f08000000000000000100000000000000020000000000803f2b000000000000000b0000009a99993e0c000000000000000d0000006666663f0e000000b6f3bd3e0f000000cdcc0c3f100000000000000011000000a01a0f3f120000004e62503f1300000000000000140000000000803f150000000000003f160000003333333f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000000000001c000000000000001d0000000000003f1e000000000000001f000000cdccccbe20000000000000002100000000000000220000000000803e230000000000803f240000009a99193f25000000cdcc4c3f260000009a99193f270000000000803f280000009a99193f29000000cdcc4c3f2a0000009a99193f" },
    { "snapperz", "414e564c0100000036000000000000001058393e09000000000000000a0000000000803f0300000000000000040000000000803f050000000000803f060000002b87d63e0700000068912d3f080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e0000000000803f0f0000008716193f100000000000000011000000a01a0f3f120000000000803f1300000000000000140000000000000015000000ba490c3f16000000d1221b3f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000f85363be1c000000d0cc4c3e1d0000006e12033f1e0000006ce73b3f1f000000fa7e2a3f2000000086eb113f2100000020db793e22000000806abc3e230000000000803f240000004e62303f250000001058193f26000000560ead3e270000000000803f28000000cdcc2c3f29000000f6281c3f2a0000004260e53e" },
    { "woodblock", "414e564c0100000036000000000000000000000009000000560e0d3f0a0000000000803f03000000e926313f0400000060e5d0bd050000000000803f06000000cff7d33e0700000030dda43e080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e0000000c020b3f0f0000008716193f1000000000000000110000006f12833e120000008295433f130000000000000014000000000000001500000031080c3f16000000d1221b3f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000bc74133f1c00000096430b3f1d0000006e12033f1e0000006ce73b3f1f000000fa7e2a3f2000000086eb113f2100000020db793e22000000806abc3e230000000000803f240000004e62303f250000001058193f26000000560ead3e270000000000803f28000000cdcc2c3f29000000f6281c3f2a0000004260e53e" },
};

void testCardPresets()
{
    for (const auto& [key, hex] : cardPresets)
    {
        const std::vector<uint8_t> mpc = fromHex (hex);
        CHECK (mpc.size() == 12 + 54 * 8);
        Instance preset, loaded;
        CHECK (preset.loadPreset (key));
        CHECK (loadState (loaded, mpc));
        // Every value is the MPC's, to the bit, and the preset saves exactly the MPC's bytes.
        for (auto& [name, id] : preset.ids)
            CHECK (preset.value (name) == loaded.value (name));
        CHECK (saveState (preset) == mpc);
    }
}

void testOpening()
{
    const std::vector<uint8_t> mpc = fromHex (hypnotikSaved);
    CHECK (mpc.size() == 12 + 54 * 8);
    Instance opened (48000.0, 4096, true), preset, loaded, panel;
    CHECK (preset.loadPreset ("hypnotik"));
    CHECK (loadState (loaded, mpc));
    // Every value is the MPC's, to the bit: the new Anvil's, the preset's and the saved state's; and a new Anvil saves
    // exactly the MPC's bytes.
    for (auto& [name, id] : opened.ids)
        CHECK (opened.value (name) == preset.value (name) && opened.value (name) == loaded.value (name));
    CHECK (saveState (opened) == mpc && saveState (preset) == mpc);
    CHECK (opened.value ("Clock Div") == opened.valueOf ("Clock Div", "1/16") && opened.value ("Seq Pitch Mod") == opened.valueOf ("Seq Pitch Mod", "VCO 2"));
    // The parameters' own defaults stay the panel's: the host's reset of a knob, and what a preset or a state leaves
    // out (the patch the Default preset loaded until 0.9.0 took it out).
    int moved = 0;
    for (uint32_t i = 0; i < opened.params->count (opened.plugin); ++i)
    {
        clap_param_info info {};
        opened.params->get_info (opened.plugin, i, &info);
        double v = -1.0;
        CHECK (panel.params->get_value (panel.plugin, info.id, &v) && v == info.default_value);
        moved += opened.value (info.name) != info.default_value;
    }
    CHECK (moved == 32);
    // An older state that lacks parameters fills them from the defaults, not from HYPNOTIK: a state of Volume alone.
    std::vector<uint8_t> volumeOnly { 'A', 'N', 'V', 'L', 1, 0, 0, 0, 1, 0, 0, 0 };
    const clap_id volume = opened.id ("Volume");
    const float half = 0.5f;
    for (int i = 0; i < 4; ++i)
        volumeOnly.push_back ((uint8_t) (volume >> (8 * i)));
    volumeOnly.resize (volumeOnly.size() + 4);
    std::memcpy (volumeOnly.data() + volumeOnly.size() - 4, &half, 4);
    Instance older (48000.0, 4096, true);
    CHECK (loadState (older, volumeOnly));
    for (uint32_t i = 0; i < older.params->count (older.plugin); ++i)
    {
        clap_param_info info {};
        older.params->get_info (older.plugin, i, &info);
        CHECK (older.value (info.name) == (info.id == volume ? 0.5 : info.default_value));
    }
    // A saved project's full state, loaded as hdslaveOS loads one (activate, then the state), sounds the same into a
    // new Anvil (HYPNOTIK) as into one at the defaults, to the bit: Run off and Quantize, Seq Pitch Mod and Clock Div away
    // from HYPNOTIK's, so the load moves what the opening patch set.
    Instance source;
    source.setup ({ { "Run", 0.0 }, { "Quantize", 3.0 }, { "Seq Pitch Mod", 0.0 }, { "Clock Div", 3.0 }, { "Pitch 2", 0.4 },
                    { "VCO 1 Level", 0.9 }, { "Notes", 1.0 } });
    const std::vector<uint8_t> project = saveState (source);
    for (const int variant : { 0, 1, 2, 3 }) // Run off and on, each from a stopped block and playing at once
    {
        const double run = variant & 1;
        const bool playingAtOnce = variant >= 2;
        std::vector<uint8_t> bytes = project;
        if (run > 0.5) // the same state with Run on
        {
            Instance on;
            on.setup ({ { "Quantize", 3.0 }, { "Seq Pitch Mod", 0.0 }, { "Clock Div", 3.0 }, { "Pitch 2", 0.4 }, { "VCO 1 Level", 0.9 },
                        { "Notes", 1.0 } });
            bytes = saveState (on);
        }
        Instance intoNew (48000.0, 4096, true), intoDefault;
        CHECK (loadState (intoNew, bytes) && loadState (intoDefault, bytes));
        for (auto& [name, id] : intoNew.ids)
            CHECK (intoNew.value (name) == intoDefault.value (name));
        std::vector<float> l1, r1, l2, r2;
        const auto events = [] (uint64_t at, uint32_t, Events& e) {
            if (at == 23936) // a pad mid-way (Notes: Steps), on a block's first frame
                e.note (0, CLAP_EVENT_NOTE_ON, 37, 1.0);
        };
        const auto still = [] (uint64_t) { return Transport { false, 120.0, 0.0 }; };
        const auto play = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
        if (! playingAtOnce)
        {
            intoNew.render (128, 128, l1, r1, still);
            intoDefault.render (128, 128, l2, r2, still);
            CHECK (l1 == l2 && r1 == r2);
        }
        intoNew.render (48000, 128, l1, r1, play, events);
        intoDefault.render (48000, 128, l2, r2, play, events);
        float loud = 0.0f;
        for (float x : l1)
            loud = std::max (loud, std::fabs (x));
        CHECK (l1 == l2 && r1 == r2 && loud > 0.01f);
    }
    // The sound: a new Anvil plays as the preset and the MPC's state do, to the bit, and not as the defaults.
    std::vector<float> l[4], r[4];
    Instance* all[4] = { &opened, &preset, &loaded, &panel };
    const auto rest = [] (uint64_t) { return Transport { false, 120.0, 0.0 }; };
    const auto t = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
    for (int i = 0; i < 4; ++i)
    {
        all[i]->setup ({});
        all[i]->render (128, 128, l[i], r[i], rest);
        all[i]->render (96000, 128, l[i], r[i], t);
    }
    float peak = 0.0f;
    for (float x : l[0])
        peak = std::max (peak, std::fabs (x));
    CHECK (l[0] == l[1] && r[0] == r[1] && l[0] == l[2] && r[0] == r[2] && peak > 0.05f && l[0] != l[3]);
}

void testTiming()
{
    // 120 BPM, eighth-note steps: a step every 12,000 frames at 48 kHz; the first sounds at frame 0 of Play.
    std::vector<float> l, r;
    Instance a;
    a.setup (clickPatch (a));
    a.render (48000 * 4, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
    auto hits = onsets (l);
    if (std::getenv ("ANVIL_DEBUG"))
    {
        std::printf ("debug: %zu hits:", hits.size());
        for (size_t i = 0; i < hits.size() && i < 20; ++i) std::printf (" %ld", hits[i]);
        float peak = 0; long last = -1; for (long i = 0; i < (long) l.size(); ++i) { if (std::fabs (l[i]) > peak) peak = std::fabs (l[i]); if (std::fabs (l[i]) > 1e-4f) last = i; }
        std::printf ("\ndebug: peak %f; |x|>1e-4 at 0..12000:", peak);
        long runs = 0; for (long i = 1; i < 12000; ++i) if ((std::fabs (l[i]) > 1e-4f) != (std::fabs (l[i - 1]) > 1e-4f)) { if (runs++ < 12) std::printf (" %ld", i); }
        std::printf ("  last loud %ld\n", last);
    }
    CHECK (hits.size() == 16);
    // From the second hit on (the first starts with the filter empty, a few frames slower to rise), to the frame.
    for (size_t i = 1; i < hits.size(); ++i)
        CHECK (std::labs (hits[i] - hits[1] - (long) (i - 1) * 12000) <= 2); // +-2: the square's sign the filter held
    CHECK (! hits.empty() && hits[0] < 48); // within the attack of frame 0
    CHECK (l == r);

    // Sixteenth notes at 90 BPM: 8,000 frames a step.
    Instance b;
    auto patch = clickPatch (b);
    patch.push_back ({ "Clock Div", b.valueOf ("Clock Div", "1/16") });
    b.setup (patch);
    b.render (48000 * 2, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 90.0, 48000.0, at); });
    hits = onsets (l);
    CHECK (hits.size() == 12);
    for (size_t i = 1; i < hits.size(); ++i)
        CHECK (std::labs (hits[i] - hits[1] - (long) (i - 1) * 8000) <= 1);

    // Other rates: 44.1 and 96 kHz keep the musical timing.
    for (double rate : { 44100.0, 96000.0 })
    {
        Instance c (rate);
        c.setup (clickPatch (c));
        c.render ((uint32_t) rate * 2, 128, l, r, [rate] (uint64_t at) { return playingFrom (0.0, 120.0, rate, at); });
        hits = onsets (l, 1e-3f, 1e-4f, (long) (rate / 500));
        if (std::getenv ("ANVIL_DEBUG"))
        {
            std::printf ("debug %.0f:", rate);
            for (long h : hits) std::printf (" %ld", h);
            std::printf ("\n");
        }
        CHECK (hits.size() == 8);
        for (size_t i = 1; i < hits.size(); ++i)
            CHECK (std::labs (hits[i] - hits[1] - (long) std::llround ((i - 1) * rate / 4)) <= 1);
        CHECK (! hits.empty() && hits[0] < (long) (rate / 1000));
    }
}

void testStopRestartJump()
{
    std::vector<float> l, r;
    // Plays 1 s, stops for 1 s, plays again from the top: hits stop with the transport and start again on frame 0 of
    // the second Play.
    Instance a;
    a.setup (clickPatch (a));
    a.render (48000 * 3, 128, l, r, [] (uint64_t at) {
        if (at < 48000) return playingFrom (0.0, 120.0, 48000.0, at);
        if (at < 96000) return Transport { false, 120.0, 2.0 };
        return playingFrom (0.0, 120.0, 48000.0, at - 96000);
    });
    auto hits = onsets (l);
    CHECK (hits.size() == 8);
    for (long h : hits)
        CHECK (h < 48000 || h >= 96000);
    CHECK (hits.size() == 8 && hits[4] - 96000 < 48 && hits[4] >= 96000);

    // A jump into the middle of a step waits for the next step; a jump to just after a step's start (inside one
    // block, as when a loop wraps between two blocks) plays that step at once.
    Instance b;
    b.setup (clickPatch (b));
    constexpr uint64_t jump = 128 * 100; // a block boundary
    b.render (48000 * 2, 128, l, r, [] (uint64_t at) {
        if (at < jump) return playingFrom (0.0, 120.0, 48000.0, at);
        return playingFrom (3.3, 120.0, 48000.0, at - jump); // the next step starts at beat 3.5: 0.2 beat on
    });
    hits = onsets (l);
    const long expected = (long) jump + 4800;
    CHECK (std::find_if (hits.begin(), hits.end(), [&] (long h) { return h >= (long) jump && h < expected - 10; }) == hits.end());
    CHECK (std::find_if (hits.begin(), hits.end(), [&] (long h) { return h >= expected && h < expected + 48; }) != hits.end());

    Instance c;
    c.setup (clickPatch (c));
    constexpr uint64_t wrap = 128 * 40;
    c.render (48000, 128, l, r, [] (uint64_t at) {
        if (at < wrap) return playingFrom (1.0, 120.0, 48000.0, at);
        return playingFrom (100.0 / 24000.0, 120.0, 48000.0, at - wrap); // 100 frames past the top
    });
    hits = onsets (l);
    CHECK (std::find_if (hits.begin(), hits.end(), [&] (long h) { return h >= (long) wrap && h < (long) wrap + 48; }) != hits.end());

    // A host with no song position (beats < 0 here: the flag left out): the sequence counts from Play itself.
    Instance d;
    d.setup (clickPatch (d));
    d.render (48000 * 2, 128, l, r, [] (uint64_t) { return Transport { true, 120.0, -1.0 }; });
    hits = onsets (l);
    CHECK (hits.size() == 8);
    for (size_t i = 1; i < hits.size(); ++i)
        CHECK (std::labs (hits[i] - hits[1] - (long) (i - 1) * 12000) <= 2);
}

// The clocks (0-based) a run's hits fell on, `clockFrames` apart.
std::vector<long> clocksOf (const std::vector<long>& hits, long clockFrames)
{
    std::vector<long> out;
    for (long h : hits)
        out.push_back ((h + clockFrames / 4) / clockFrames);
    return out;
}
double energy (const std::vector<float>& l, long from, long n)
{
    double e = 0.0;
    for (long i = from; i < from + n && i < (long) l.size(); ++i)
        e += (double) l[(size_t) i] * l[(size_t) i];
    return e;
}
// The click patch with every step at full velocity, at sixteenths: each hit alike, so one hit's energy is another's.
std::vector<std::pair<std::string, double>> evenClicks (Instance& a)
{
    auto p = clickPatch (a);
    for (int i = 1; i <= 8; ++i)
        p.push_back ({ "Velocity " + std::to_string (i), 1.0 });
    p.push_back ({ "Clock Div", a.valueOf ("Clock Div", "1/16") });
    return p;
}

void testLoopsAndClockChanges()
{
    std::vector<float> l, r;
    // A 4-beat loop at 110 BPM whose end falls inside a block (frame 104,727.3), the host telling of the wrap only at
    // the next block as Melodee does: the steps run on to the loop's end, which is its start. The downbeat is one
    // hit, not the loop's end and then the loop's start again 105 frames later: its energy is the hit before's.
    constexpr double perFrame = 110.0 / 60.0 / 48000.0, loopEnd = 4.0 / perFrame, step = 0.25 / perFrame;
    {
        Instance a;
        a.setup (evenClicks (a));
        a.render ((uint32_t) loopEnd + 24000, 128, l, r, [] (uint64_t at) { return Transport { true, 110.0, std::fmod ((double) at * perFrame, 4.0) }; });
        const double before = energy (l, (long) (loopEnd - step), 2000), down = energy (l, (long) loopEnd, 2000);
        if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug wrap energy: %.4f then %.4f\n", before, down);
        CHECK (before > 0.0 && down < before * 1.15 && down > before * 0.85);
        const auto hits = onsets (l);
        CHECK (std::count_if (hits.begin(), hits.end(), [&] (long h) { return h > loopEnd - 100 && h < loopEnd + step - 100; }) == 1);
    }
    // A 2-beat loop with Chance 75 %: the step at the loop's end (the 8th clock) stays silent, the downbeat (clock 0)
    // sounds. Told a block late, the downbeat still plays, at most a block late, also when the host's blocks come in
    // parts smaller than that (Melodee plays a plug-in in parts between its steps and tells the place only at its own
    // blocks of 128).
    for (uint32_t part : { 128u, 32u })
    {
        constexpr double loop2 = 2.0 / perFrame;
        Instance a;
        auto p = evenClicks (a);
        p.push_back ({ "Chance", 0.75 });
        a.setup (p);
        a.render ((uint32_t) loop2 + 12000, part, l, r, [] (uint64_t at) {
            const uint64_t block = at / 128 * 128; // Melodee's block: the place at its start, counted on through it
            return Transport { true, 110.0, std::fmod ((double) block * perFrame, 2.0) + (double) (at - block) * perFrame };
        });
        const auto hits = onsets (l);
        const auto down = std::find_if (hits.begin(), hits.end(), [&] (long h) { return h > loop2 - 100; });
        if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug wrap part %u: %ld\n", part, down == hits.end() ? -1L : *down);
        CHECK (down != hits.end() && *down >= (long) loop2 && *down < (long) loop2 + 128 + 60);
    }
    // Drift: a tempo change inside a block (120 to 125 BPM, 64 frames before the next block) moves the host's place a
    // few frames from where the steps counted: the step played 64 frames ago is not played again, the next comes at
    // the new tempo.
    {
        Instance a;
        a.setup (evenClicks (a));
        a.render (48000, 128, l, r, [] (uint64_t at) {
            if (at < 24064) return playingFrom (0.0, 120.0, 48000.0, at);
            return Transport { true, 125.0, 1.0 + (double) (at - 24000) * 125.0 / 60.0 / 48000.0 };
        });
        CHECK (energy (l, 24000, 2000) < energy (l, 18000, 2000) * 1.15);
        const auto hits = onsets (l);
        CHECK (std::find_if (hits.begin(), hits.end(), [] (long h) { return h >= 24000 + 5760 && h < 24000 + 5760 + 48; }) != hits.end());
    }
    // Clock Div changed on a downbeat while playing (1/16 to 1/8 at beat 2): that downbeat still plays.
    {
        Instance a;
        a.setup (evenClicks (a));
        a.render (96000, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); }, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 48000) a.set (e, "Clock Div", a.valueOf ("Clock Div", "1/8"));
        });
        const auto got = clocksOf (onsets (l), 6000);
        if (std::getenv ("ANVIL_DEBUG")) { std::printf ("debug regrid:"); for (long c : got) std::printf (" %ld", c); std::printf ("\n"); }
        CHECK ((got == std::vector<long> { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14 }));
    }
    // A flush while active (the host's way between process calls) takes a button too: Trigger plays, and returns to 0.
    // A press stamped past its block (a host's mistake) is answered inside the block.
    {
        Instance a;
        a.setup (clickPatch (a));
        Events e;
        e.param (0, a.id ("Trigger"), 1.0);
        OutEvents out;
        a.params->flush (a.plugin, &e.in, &out.out);
        CHECK ((out.values == std::vector<std::pair<clap_id, double>> { { a.id ("Trigger"), 0.0 } }));
        OutEvents late;
        a.render (12000, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& ev) {
            if (at == 128 * 50) ev.param (135, a.id ("Trigger"), 1.0);
        }, &late);
        const auto hits = onsets (l);
        CHECK (! hits.empty() && hits[0] < 48);
        CHECK (late.times.size() == 1 && late.times[0] <= 127);
    }
}

// --- The song's place a little off its line ------------------------------------------------------------------------
// hdslaveOS tells the place only at its own 128-frame blocks, worked out from its ticks, and it is not quite a straight
// line from block to block: a swung tick moves it by up to 0.2 tick (0.0021 of a quarter at swing 60), a tick on a
// block's edge and MTC's speed trim by less, and a plug-in two tracks play is run twice a block (its second call told a
// block on, the next block's first call a block back). None of that is a locate: no step may play twice, none be lost.

// One process call: its frames, the place it is told, and where its output goes in the song (from its frame).
struct Call
{
    uint32_t frames;
    double beats;
    uint64_t at;
};

// The calls hdslaveOS makes over `blocks` of its blocks at `bpm` and `rate`: each block told the place `place (frame)`
// at its start, counted on through it. `cut (block)` in 1..127 plays a block in two calls split there (an instrument
// is played in parts, split where a note falls); `twice` runs every block twice (a plug-in two tracks share).
std::vector<Call> hostCalls (uint64_t blocks, double bpm, double rate, const std::function<double (uint64_t)>& place,
                             const std::function<uint32_t (uint64_t)>& cut = {}, bool twice = false)
{
    const double perFrame = bpm / 60.0 / rate;
    std::vector<Call> calls;
    for (uint64_t b = 0; b < blocks; ++b)
    {
        const uint64_t at = b * 128;
        for (int run = 0; run < (twice ? 2 : 1); ++run)
        {
            const double told = place (at) + run * 128 * perFrame;
            const uint32_t s = cut ? cut (b) : 0;
            if (s > 0 && s < 128)
            {
                calls.push_back ({ s, told, at });
                calls.push_back ({ 128 - s, told + s * perFrame, at + s });
            }
            else
                calls.push_back ({ 128, told, at });
        }
    }
    return calls;
}

// Plays the calls, the song playing throughout; each call's output is added where it goes. `events (k, list)` adds
// events to call k.
std::vector<float> playCalls (Instance& a, const std::vector<Call>& calls, double bpm, const std::function<void (size_t, Events&)>& events = {})
{
    std::vector<float> l (calls.empty() ? 0 : calls.back().at + calls.back().frames, 0.0f), cl (128), cr (128);
    OutEvents ignored;
    int64_t steady = 0;
    for (size_t k = 0; k < calls.size(); ++k)
    {
        const auto& c = calls[k];
        Events none;
        if (events)
            events (k, none);
        clap_event_transport tr {};
        tr.header = { sizeof (clap_event_transport), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
        tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_IS_PLAYING;
        tr.tempo = bpm;
        tr.song_pos_beats = (clap_beattime) std::llround (c.beats * (double) CLAP_BEATTIME_FACTOR);
        std::fill (cl.begin(), cl.end(), 0.0f);
        std::fill (cr.begin(), cr.end(), 0.0f);
        float* outs[2] = { cl.data(), cr.data() };
        clap_audio_buffer buffer {};
        buffer.data32 = outs;
        buffer.channel_count = 2;
        clap_process p {};
        p.steady_time = steady;
        p.frames_count = c.frames;
        p.transport = &tr;
        p.audio_outputs = &buffer;
        p.audio_outputs_count = 1;
        p.in_events = &none.in;
        p.out_events = &ignored.out;
        CHECK (a.plugin->process (a.plugin, &p) != CLAP_PROCESS_ERROR);
        steady += c.frames;
        for (uint32_t i = 0; i < c.frames; ++i)
            l[(size_t) (c.at + i)] += cl[i];
    }
    return l;
}

// hdslaveOS's place at a frame with the sequencer's swing (`swing` %): its ticks (96 a quarter) are swing/50 of their
// length in the first sixteenth of each eighth and (100 - swing)/50 in the second, and the place is the next tick's
// number less the frames still to it in plain ticks (EngineHost: song = (tick_now - until_tick / tick_length) / 96).
// So it stands 0.2 tick back at each long tick's start (swing 60), 0.2 on at each short one's; never before the top.
struct SwungPlace
{
    double base;   // frames a plain tick
    double swing;
    std::vector<double> starts { 0.0 }; // each tick's first frame
    size_t from = 0;                    // the tick the last frame asked for was in
    SwungPlace (double bpm, double rate, double swingPercent) : base (rate * 60.0 / bpm / 96.0), swing (swingPercent) {}
    double length (size_t k) const { return (k % 48) < 24 ? base * swing / 50.0 : base * (100.0 - swing) / 50.0; }
    // The first frame of tick k.
    double tickAt (size_t k)
    {
        while (starts.size() <= k + 1)
            starts.push_back (starts.back() + length (starts.size() - 1));
        return starts[k];
    }
    double operator() (uint64_t frame)
    {
        size_t k = tickAt (from) <= (double) frame ? from : 0;
        while (tickAt (k + 1) <= (double) frame)
            ++k;
        from = k;
        return std::max (0.0, ((double) k + 1.0 - (tickAt (k + 1) - (double) frame) / base) / 96.0);
    }
};

// How a run's clocks played: each clock expected at expect[k] (frames), its stretch's energy against a lone hit's. A
// clock played twice holds more (its hit begun again before it died away), a lost one almost none; `worst`: the
// farthest a hit started from its clock. Only the stretches that end inside the song count (the place told near its
// end may bring the next clock in early).
struct Played
{
    int clocks = 0, hits = 0, twice = 0, lost = 0;
    long worst = 0;
};
Played played (const std::vector<float>& l, const std::vector<double>& expect, double lone, double twiceAbove)
{
    Played p;
    const long early = 400; // a stretch starts this far before its clock
    long end = 0;           // where the last stretch counted ends
    for (size_t k = 0; k + 1 < expect.size() && (long) expect[k + 1] - early <= (long) l.size(); ++k)
    {
        const long from = std::max (0L, (long) expect[k] - early);
        end = (long) expect[k + 1] - early;
        const double e = energy (l, from, end - from);
        ++p.clocks;
        p.twice += e > lone * twiceAbove;
        p.lost += e < lone * 0.5;
    }
    for (long h : onsets (l))
    {
        if (h >= end)
            break;
        ++p.hits;
        long nearest = std::numeric_limits<long>::max ();
        for (double x : expect)
            nearest = std::min (nearest, std::labs (h - (long) std::llround (x)));
        p.worst = std::max (p.worst, nearest);
    }
    return p;
}

// The median of the stretches' energies: a lone hit's, from a straight run.
double loneHit (const std::vector<float>& l, const std::vector<double>& expect)
{
    std::vector<double> e;
    for (size_t k = 0; k + 1 < expect.size(); ++k)
        e.push_back (energy (l, std::max (0L, (long) expect[k] - 400), (long) (expect[k + 1] - expect[k])));
    std::nth_element (e.begin(), e.begin() + (long) e.size() / 2, e.end());
    return e.empty() ? 0.0 : e[e.size() / 2];
}

void testPositionJitter()
{
    const double rate = 44100.0;
    const bool debug = std::getenv ("ANVIL_DEBUG") != nullptr;
    // Each tempo's song: 1/32 clicks, every one alike; the clocks of a straight place, where they fall; a lone hit.
    for (double bpm : { 127.0, 40.0 })
    {
        const double perFrame = bpm / 60.0 / rate, grid = 0.125;
        const double beats = bpm > 100.0 ? 64.0 : 24.0;
        const uint64_t blocks = (uint64_t) (beats / perFrame / 128.0);
        const uint64_t frames = blocks * 128;
        std::vector<double> straightAt;
        for (int k = 0; k * grid / perFrame < (double) frames + grid / perFrame; ++k) // one past the song's end
            straightAt.push_back (k * grid / perFrame);
        const long near = (long) (0.003 / perFrame) + 48; // within 0.003 quarter of its clock (the place's own error)
        auto song = [&] (const std::vector<Call>& calls) {
            Instance a (rate);
            a.setup (evenClicks (a));
            a.setup ({ { "Clock Div", a.valueOf ("Clock Div", "1/32") } });
            return playCalls (a, calls, bpm);
        };
        const auto straight = song (hostCalls (blocks, bpm, rate, [&] (uint64_t at) { return (double) at * perFrame; }));
        const double lone = loneHit (straight, straightAt);
        auto check = [&] (const char* name, const std::vector<float>& l, const std::vector<double>& expect, double twiceAbove, long within) {
            const auto p = played (l, expect, lone, twiceAbove);
            if (debug)
                std::printf ("debug jitter %.0f BPM %s: %d clocks, %d hits, %d twice, %d lost, worst %ld frames\n", bpm, name, p.clocks,
                             p.hits, p.twice, p.lost, p.worst);
            CHECK (p.twice == 0 && p.lost == 0);
            CHECK (p.hits == p.clocks);
            CHECK (p.worst <= within);
        };
        check ("straight", straight, straightAt, 1.12, 48);

        // Up to 0.002 quarter off the line, either way, block by block.
        std::mt19937 random (7);
        std::vector<double> off (blocks + 1);
        for (auto& o : off)
            o = std::uniform_real_distribution<double> (-0.002, 0.002) (random);
        auto jittered = [&] (uint64_t at) { return std::max (0.0, (double) at * perFrame + off[at / 128]); };
        check ("off 0.002", song (hostCalls (blocks, bpm, rate, jittered)), straightAt, 1.12, near);
        // The same, each block played in two parts split where a note falls.
        std::vector<uint32_t> cuts (blocks);
        for (auto& c : cuts)
            c = 1 + (uint32_t) (random() % 127);
        check ("off 0.002, in parts", song (hostCalls (blocks, bpm, rate, jittered, [&] (uint64_t b) { return cuts[b]; })), straightAt, 1.12, near);

        // The sequencer's swing at 60 %: the place stands back 0.2 tick at each long tick, on at each short one. The
        // clocks fall where the swung ticks put them.
        SwungPlace swung (bpm, rate, 60.0);
        std::vector<double> swungAt;
        for (size_t k = 0; k < straightAt.size(); ++k)
            swungAt.push_back (swung.tickAt (k * 12));
        check ("swing 60", song (hostCalls (blocks, bpm, rate, [&] (uint64_t at) { return swung (at); })), swungAt, 1.12, near);

        // Run twice a block (two tracks play it): each block's second run is told a block on, the next block's first a
        // block back. Each clock plays once, in the run told its place first (a block early in the song). The runs'
        // outputs overlap here, so a hit is set against the run's own median.
        std::vector<double> earlyAt { 0.0 };
        for (size_t k = 1; k < straightAt.size(); ++k)
            earlyAt.push_back (straightAt[k] - 128.0);
        const auto shared = song (hostCalls (blocks, bpm, rate, [&] (uint64_t at) { return (double) at * perFrame; }, {}, true));
        const double sharedLone = loneHit (shared, earlyAt);
        const auto p = played (shared, earlyAt, sharedLone, 1.4);
        if (debug)
            std::printf ("debug jitter %.0f BPM run twice: %d clocks, %d hits, %d twice, %d lost, worst %ld frames\n", bpm, p.clocks,
                         p.hits, p.twice, p.lost, p.worst);
        CHECK (p.twice == 0 && p.lost == 0 && p.hits == p.clocks && p.worst <= 48);
    }
    // A real locate still counts: the place moved back across a clock by more than a 64th note plays that clock again
    // when the song reaches it; by less, the clock is held. Two beats of 1/32 at 127 BPM, the place moved back 0.03
    // quarter after the clock at beat 1.
    {
        const double bpm = 127.0, perFrame = bpm / 60.0 / rate;
        const uint64_t blocks = (uint64_t) (2.0 / perFrame / 128.0), at = (uint64_t) (1.03 / perFrame / 128.0) * 128;
        for (double by : { 0.05, 0.08 })
        {
            Instance a (rate);
            a.setup (evenClicks (a));
            a.setup ({ { "Clock Div", a.valueOf ("Clock Div", "1/32") } });
            const auto l = playCalls (a, hostCalls (blocks, bpm, rate, [&] (uint64_t f) { return (double) f * perFrame - (f >= at ? by : 0.0); }), bpm);
            const size_t hits = onsets (l).size();
            if (debug)
                std::printf ("debug jitter locate back %.2f: %zu hits\n", by, hits);
            CHECK (hits == (by < 0.0625 ? 16u : 17u));
        }
    }
}

// The edges of a jump. Steps of 1/64 at 127 BPM (44.1 kHz), the song from beat 0 in hdslaveOS's blocks of 128.
void testJumpEdges()
{
    const double rate = 44100.0, bpm = 127.0, perFrame = bpm / 60.0 / rate;
    const bool debug = std::getenv ("ANVIL_DEBUG") != nullptr;
    auto clicks = [&] (Instance& a, std::vector<std::pair<std::string, double>> more = {}) {
        a.setup (evenClicks (a));
        more.push_back ({ "Clock Div", a.valueOf ("Clock Div", "1/64") });
        a.setup (more);
    };
    // A place told exactly a 64th note behind where the last block's frames led is no jump, as hdslaveOS has it (a move
    // of more than a 64th is one): the step played is held, whatever the block before was told. Before, the CLAP
    // rounding of the two places decided, so the same move was a jump after one block and not after another.
    {
        const uint64_t blocks = (uint64_t) (2.0 / perFrame / 128.0), at = (uint64_t) (1.02 / perFrame / 128.0) * 128;
        std::vector<size_t> counts;
        for (double off : { 0.001, -0.001, 0.0013, -0.0007, 0.0002, -0.0019, 0.0, 0.0017 })
        {
            Instance a (rate);
            clicks (a);
            auto place = [&] (uint64_t f) {
                const double before = (double) (at - 128) * perFrame + off; // the block before, told `off` off its line
                if (f < at - 128)
                    return (double) f * perFrame;
                if (f < at)
                    return before;
                return before + (double) (f - at + 128) * perFrame - 1.0 / 16.0;
            };
            counts.push_back (onsets (playCalls (a, hostCalls (blocks, bpm, rate, place), bpm)).size());
            if (debug)
                std::printf ("debug exactly a 64th back after %+.4f: %zu hits\n", off, counts.back());
        }
        CHECK (std::count (counts.begin(), counts.end(), counts[0]) == (long) counts.size());
        CHECK (counts[0] == 31); // the steps to beat 1.94, the song held a 64th behind: none played twice
    }
    // A move on by less than a 64th note that passes two clocks (Swing 75 at 1/64 puts a late clock 1/128 before the
    // next one: a locate on, a MIDI clock catching up) is a jump, as it was: the step the song landed on plays at once,
    // not the two passed on one frame (the louder of them). Here the song's place goes from just before clock 17 (a late
    // one, loud) to 0.002 quarter past clock 18 (soft) at a block's start.
    {
        std::vector<std::pair<std::string, double>> swung { { "Swing", 0.75 } };
        for (int s = 1; s <= 8; ++s)
            swung.push_back ({ "Velocity " + std::to_string (s), s % 2 == 0 ? 1.0 : 0.25 }); // odd clocks loud
        const double c15 = (14 + 1.5) * 0.0625, c16 = 1.0, c17 = (16 + 1.5) * 0.0625, c18 = 1.125;
        const uint64_t at = (uint64_t) (c17 / perFrame / 128.0) * 128, blocks = at / 128 + 40;
        const double landed = c18 + 0.002;
        Instance a (rate);
        clicks (a, swung);
        const auto l = playCalls (a, hostCalls (blocks, bpm, rate, [&] (uint64_t f) {
            return f < at ? (double) f * perFrame : landed + (double) (f - at) * perFrame; }), bpm);
        const double loud = energy (l, (long) (c15 / perFrame), 600), soft = energy (l, (long) (c16 / perFrame), 600);
        const double there = energy (l, (long) at, 600);
        if (debug)
            std::printf ("debug two clocks passed: loud %.4f soft %.4f, at the jump %.4f\n", loud, soft, there);
        CHECK (loud > soft * 4.0);
        CHECK (there > soft * 0.8 && there < soft * 1.25);
    }
    // Clock Div changed while the place is held behind a step that lies on both grids: the new grid counts on from where
    // the steps got to, not from the place told, so that step is not played again. 1/16 to 1/8 at the first block after
    // beat 1 (0.0014 quarter after it), the place told 0.01 behind from that block on (a hold that long, so a step played
    // again comes after the first one's attack, to be heard).
    {
        const uint64_t at = (uint64_t) std::ceil (1.0 / perFrame / 128.0) * 128, blocks = (uint64_t) (3.0 / perFrame / 128.0);
        Instance a (rate);
        a.setup (evenClicks (a));
        const double toEighths = a.valueOf ("Clock Div", "1/8");
        const auto l = playCalls (a, hostCalls (blocks, bpm, rate, [&] (uint64_t f) { return (double) f * perFrame - (f >= at ? 0.01 : 0.0); }), bpm,
                                  [&] (size_t k, Events& e) { if (k == at / 128) a.set (e, "Clock Div", toEighths); });
        std::vector<double> expect;
        for (double b : { 0.0, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 2.5, 3.0 })
            expect.push_back ((b + (b > 1.0 ? 0.01 : 0.0)) / perFrame);
        const auto p = played (l, expect, loneHit (l, expect), 1.12);
        if (debug)
            std::printf ("debug regrid while held: %d clocks, %d hits, %d twice, %d lost\n", p.clocks, p.hits, p.twice, p.lost);
        CHECK (p.clocks == 8 && p.twice == 0 && p.lost == 0 && p.hits == p.clocks);
    }
}

void testBlockSizes()
{
    // The same transport and events heard in blocks of 128, 37 and 1 frames: the same output, to the bit.
    std::vector<float> l128, r128, l, r;
    auto patch = [] (Instance& a) {
        return std::vector<std::pair<std::string, double>> { { "1-2 FM Amt", 0.35 }, { "VCO EG > FM 1-2 Amt", 0.5 }, { "Hard Sync", 1.0 },
                                                             { "Noise/VCF Mod", 0.3 }, { "Resonance", 0.7 }, { "Clock Div", a.valueOf ("Clock Div", "1/16") } };
    };
    auto events = [] (Instance* a) {
        return [a] (uint64_t at, uint32_t n, Events& e) {
            const uint64_t when = 30000; // a cutoff move inside some block
            if (when >= at && when < at + n)
                e.param ((uint32_t) (when - at), a->id ("Cutoff"), 0.3);
        };
    };
    auto t = [] (uint64_t at) { return playingFrom (0.0, 133.0, 48000.0, at); };
    {
        Instance a;
        a.setup (patch (a));
        a.render (48000, 128, l128, r128, t, events (&a));
    }
    for (uint32_t block : { 37u, 1u, 4096u })
    {
        Instance a;
        a.setup (patch (a));
        a.render (48000, block, l, r, t, events (&a));
        CHECK (l == l128 && r == r128);
    }
    // Play landing mid-step (1/8 at 120 BPM: a step every 12000 frames): whether the step just past plays at once is
    // one host block's question (128 frames), whatever block size this host calls with — 60 frames in plays it at
    // every block size, 1000 frames in leaves it at every block size, to the bit.
    for (double past : { 60.0, 1000.0 })
    {
        const auto mid = [past] (uint64_t at) { return playingFrom (past / 24000.0, 120.0, 48000.0, at); };
        std::vector<float> first;
        for (uint32_t block : { 128u, 37u, 1u, 4096u })
        {
            Instance a;
            a.setup (clickPatch (a));
            a.render (48000, block, l, r, mid);
            if (block == 128)
                first = l;
            else
                CHECK (l == first);
        }
        const auto hits = onsets (first);
        if (past == 60.0)
            CHECK (! hits.empty() && hits[0] < 48); // the step just past plays at once
        else
            CHECK (! hits.empty() && hits[0] >= 11000 - 48 && hits[0] < 11000 + 48); // the next step is the first
    }
}

void testButtonsAndNotes()
{
    std::vector<float> l, r;
    // Stopped: Trigger fires the envelopes and returns to 0; a MIDI note does the same.
    Instance a;
    a.setup (clickPatch (a));
    OutEvents out;
    a.render (48000, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
        if (at == 128 * 10) a.set (e, "Trigger", 1.0);
        if (at == 128 * 200) e.note (5, CLAP_EVENT_NOTE_ON, 60, 1.0);
    }, &out);
    auto hits = onsets (l);
    CHECK (hits.size() == 2);
    CHECK (hits.size() == 2 && hits[0] >= 1280 && hits[0] < 1280 + 48 && hits[1] >= 25605 && hits[1] < 25605 + 48);
    CHECK (std::find (out.values.begin(), out.values.end(), std::pair<clap_id, double> { a.id ("Trigger"), 0.0 }) != out.values.end());

    // Run off: the host plays but the sequence holds and stays silent; Advance moves it a step without playing it;
    // Trigger then plays the step it is on.
    Instance b;
    auto patch = clickPatch (b);
    patch.push_back ({ "Run", 0.0 });
    b.setup (patch);
    b.render (48000, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); }, [&] (uint64_t at, uint32_t, Events& e) {
        if (at == 128 * 50) b.set (e, "Advance", 1.0);
        if (at == 128 * 100) b.set (e, "Trigger", 1.0);
    });
    hits = onsets (l);
    CHECK (hits.size() == 1 && hits[0] >= 12800 && hits[0] < 12800 + 48);

    // Run switched on while the host plays: the step it is on plays at once, and the next steps follow the clock.
    Instance c;
    auto held = clickPatch (c);
    held.push_back ({ "Run", 0.0 });
    c.setup (held);
    c.render (48000, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); }, [&] (uint64_t at, uint32_t, Events& e) {
        if (at == 128 * 30) c.set (e, "Run", 1.0);
    });
    hits = onsets (l);
    CHECK (hits.size() == 4 && hits[0] >= 3840 && hits[0] < 3840 + 48);
    CHECK (hits.size() == 4 && std::labs ((hits[1] - 12000) - (hits[0] - 3840)) <= 1 && std::labs ((hits[3] - 36000) - (hits[0] - 3840)) <= 1);
}

// A new instance whose very first block already plays (added while the song runs, or a host whose first call plays)
// plays exactly as one that waited a stopped block first: its defaults are no press of Run, so there is no step at
// once and no second step on the first clock, and the sequence is where the song puts it. Run switched on on a
// clock's own frame (with Play, or later) plays that clock's step, once.
void testFirstPlay()
{
    std::vector<float> l, r, fresh, waited;
    for (double start : { 0.0, 2.3, 4.0 })
    {
        const auto from = [start] (uint64_t at) { return playingFrom (start, 120.0, 48000.0, at); };
        Instance a; // no stopped block: its first block plays
        a.render (48000 * 3, 128, fresh, r, from);
        Instance b; // a stopped block first
        b.render (128, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; });
        b.render (48000 * 3, 128, waited, r, from);
        CHECK (fresh == waited);
        CHECK (onsets (fresh).size() == onsets (waited).size());
    }

    // Run switched on at frame 0 with Play: as if it had been on (one step at frame 0, step 1, the song's). From beat 2.3
    // too, between clocks: the song's place decides, not the held step.
    for (double start : { 0.0, 2.3 })
    {
        const auto from = [start] (uint64_t at) { return playingFrom (start, 120.0, 48000.0, at); };
        Instance a;
        a.setup ({ { "Run", 0.0 } });
        a.render (48000 * 2, 128, fresh, r, from, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0) a.set (e, "Run", 1.0);
        });
        Instance b;
        b.setup ({ { "Run", 1.0 } });
        b.render (48000 * 2, 128, waited, r, from);
        CHECK (fresh == waited);
    }

    // Run switched on on a later clock's frame (1/8 at 120 BPM: clock 1 at frame 12000), held at step 1 till then:
    // that clock plays the step the song has there (step 2, velocity 0.6), once; not step 1 (1.0) and step 2 at once.
    {
        Instance a;
        auto held = clickPatch (a);
        held.push_back ({ "Run", 0.0 });
        a.setup (held);
        a.render (48000, 128, fresh, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); },
                  [&] (uint64_t at, uint32_t, Events& e) {
                      if (at == 12000 - 12000 % 128) e.param (12000 % 128, a.id ("Run"), 1.0);
                  });
        Instance b;
        b.setup (clickPatch (b));
        b.render (48000, 128, waited, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        const auto hits = onsets (fresh);
        CHECK (! hits.empty() && hits[0] >= 12000 && hits[0] < 12000 + 48);
        auto peak = [] (const std::vector<float>& x, long from, long to) {
            float p = 0.0f;
            for (long i = from; i < to; ++i) p = std::max (p, std::fabs (x[(size_t) i]));
            return p;
        };
        // Step 1's hit at frame 0 in the instance that ran from the top is velocity 1.0, step 2's at 12000 is 0.6.
        const float step1 = peak (waited, 0, 6000), step2 = peak (waited, 12000, 18000), got = peak (fresh, 12000, 18000);
        CHECK (step1 > 0.0f && std::fabs (got / step1 - step2 / step1) < 0.05f);
    }
}

void testLengthAndSwing()
{
    std::vector<float> l, r;
    auto peaks = [&] (long stepFrames, int steps) {
        std::vector<float> out;
        for (int k = 0; k < steps; ++k)
        {
            float m = 0.0f;
            for (long i = k * stepFrames; i < (k + 1) * stepFrames; ++i)
                m = std::max (m, std::fabs (l[(size_t) i]));
            out.push_back (m);
        }
        return out;
    };
    // Length 3: the steps' velocities go 1, 2, 3, 1, 2, 3 ...; the other steps (their velocity 0.7) never play.
    {
        Instance a;
        auto patch = clickPatch (a);
        patch.push_back ({ "Length", 3 });
        for (int i = 1; i <= 8; ++i)
            patch.push_back ({ "Velocity " + std::to_string (i), i == 1 ? 1.0 : i == 2 ? 0.45 : i == 3 ? 0.2 : 0.7 });
        a.setup (patch);
        a.render (48000 * 4, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        const auto p = peaks (12000, 16);
        if (std::getenv ("ANVIL_DEBUG")) { std::printf ("debug length peaks:"); for (float v : p) std::printf (" %.4f", v); std::printf ("\n"); }
        bool cycles = true;
        for (int k = 4; k < 16; ++k) // from the second hit on (the first starts with the filter empty)
            cycles &= std::fabs (p[(size_t) k] - p[(size_t) (k - 3)]) < 1e-3f * p[(size_t) (k - 3)] + 1e-6f;
        CHECK (cycles && p[3] > p[4] * 1.5f && p[4] > p[5] * 1.5f);
    }
    // Length 3 and Advance: Advance moves on within the three steps.
    {
        Instance a;
        auto patch = clickPatch (a);
        patch.push_back ({ "Length", 3 });
        patch.push_back ({ "Run", 0.0 });
        for (int i = 1; i <= 8; ++i)
            patch.push_back ({ "Velocity " + std::to_string (i), i == 1 ? 1.0 : i == 2 ? 0.45 : i == 3 ? 0.2 : 0.7 });
        a.setup (patch);
        // Stopped: Trigger plays step 1 (once to warm the filter, once to measure); three Advances later it is
        // step 1 again, and one more Advance step 2.
        a.render (48000 * 3, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0 || at == 128 * 100 || at == 128 * 300 || at == 128 * 500) a.set (e, "Trigger", 1.0);
            if (at == 128 * 200) { e.param (0, a.id ("Advance"), 1.0); e.param (1, a.id ("Advance"), 1.0); e.param (2, a.id ("Advance"), 1.0); }
            if (at == 128 * 400) a.set (e, "Advance", 1.0);
        });
        auto peakAt = [&] (size_t from) { float m = 0.0f; for (size_t i = from; i < from + 6000; ++i) m = std::max (m, std::fabs (l[i])); return m; };
        const float first = peakAt (12800), again = peakAt (38400), second = peakAt (64000);
        if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug advance: %.4f %.4f %.4f\n", first, again, second);
        CHECK (first > 0.01f && std::fabs (first - again) < 0.02f * first && second < first * 0.7f);
    }
    // Swing: the second step of each pair comes late, at the swing's share of the pair (eighths at 120 BPM: a pair is
    // 24,000 frames).
    for (double swing : { 0.66, 0.75 })
    {
        Instance a;
        auto patch = clickPatch (a);
        patch.push_back ({ "Swing", swing });
        a.setup (patch);
        a.render (48000 * 4, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        const auto hits = onsets (l);
        if (std::getenv ("ANVIL_DEBUG")) { std::printf ("debug swing %.2f:", swing); for (long h : hits) std::printf (" %ld", h); std::printf ("\n"); }
        CHECK (hits.size() == 16);
        bool placed = hits.size() == 16;
        auto at = [swing] (size_t i) { return (double) (i / 2) * 24000.0 + ((i & 1) ? 24000.0 * (float) swing : 0.0); };
        for (size_t i = 3; placed && i < hits.size(); ++i) // from the third hit, the first after the filter warmed
            placed = std::labs ((hits[i] - hits[2]) - std::lround (at (i) - at (2))) <= 2;
        CHECK (placed);
    }
    // A jump past an odd step's grid line but before its late clock: that step still comes, at its swung place.
    {
        Instance a;
        auto patch = clickPatch (a);
        patch.push_back ({ "Swing", 0.75 });
        a.setup (patch);
        const uint64_t jump = 128 * 50;
        a.render (48000, 128, l, r, [jump] (uint64_t at) {
            if (at < jump) return playingFrom (0.0, 120.0, 48000.0, at);
            return playingFrom (0.6, 120.0, 48000.0, at - jump); // the step's grid line is 0.5, its late clock 0.75
        });
        const auto hits = onsets (l);
        const long expected = (long) jump + 3600; // 0.15 beat on
        CHECK (std::find_if (hits.begin(), hits.end(), [&] (long h) { return h >= expected - 2 && h <= expected + 48; }) != hits.end());
    }
}

long crossings (const std::vector<float>& x, size_t from, size_t to, float hysteresis);

// Each step's own level (its velocity) tells which step played: the peak of each step's hit.
std::vector<float> stepPeaks (const std::vector<float>& l, long stepFrames, int steps)
{
    std::vector<float> out;
    for (int k = 0; k < steps; ++k)
    {
        float m = 0.0f;
        for (long i = k * stepFrames; i < (k + 1) * stepFrames && i < (long) l.size(); ++i)
            m = std::max (m, std::fabs (l[(size_t) i]));
        out.push_back (m);
    }
    return out;
}

// The step (0-based) whose level a peak is: the nearest of `levels`.
int whichStep (float peak, const std::vector<float>& levels)
{
    int best = 0;
    for (int i = 1; i < (int) levels.size(); ++i)
        if (std::fabs (levels[(size_t) i] - peak) < std::fabs (levels[(size_t) best] - peak))
            best = i;
    return best;
}

void testNotesAndDirection()
{
    std::vector<float> l, r;
    auto patch = [] (Instance& a, int length) {
        auto p = clickPatch (a);
        p.push_back ({ "Length", length });
        for (int i = 1; i <= 8; ++i)
            p.push_back ({ "Velocity " + std::to_string (i), 0.12 * i });
        return p;
    };
    // The steps' levels, from a forward run (from its second hit: the first starts with the filter empty).
    Instance f;
    f.setup (patch (f, 4));
    f.render (48000 * 3, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
    const auto forward = stepPeaks (l, 12000, 12);
    const std::vector<float> levels { forward[4], forward[5], forward[6], forward[7] };
    CHECK (levels[0] < levels[1] && levels[1] < levels[2] && levels[2] < levels[3]);
    // Backward 1 4 3 2, Ping-Pong 1 2 3 4 3 2, Random: the same steps when played again, not in order.
    struct Way { const char* name; std::vector<int> order; };
    for (const Way& way : { Way { "Backward", { 0, 3, 2, 1 } }, Way { "Ping-Pong", { 0, 1, 2, 3, 2, 1 } } })
    {
        Instance a;
        auto p = patch (a, 4);
        p.push_back ({ "Direction", a.valueOf ("Direction", way.name) });
        a.setup (p);
        a.render (48000 * 4, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        const auto peaks = stepPeaks (l, 12000, 16);
        bool ordered = true;
        for (int k = 1; k < 16; ++k)
            ordered &= whichStep (peaks[(size_t) k], levels) == way.order[(size_t) k % way.order.size()];
        CHECK (ordered);
    }
    std::vector<int> once, again;
    for (auto* steps : { &once, &again })
    {
        Instance a;
        auto p = patch (a, 4);
        p.push_back ({ "Direction", a.valueOf ("Direction", "Random") });
        a.setup (p);
        a.render (48000 * 4, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        const auto peaks = stepPeaks (l, 12000, 16);
        for (int k = 1; k < 16; ++k)
            steps->push_back (whichStep (peaks[(size_t) k], levels));
    }
    int inOrder = 0;
    for (size_t k = 1; k < once.size(); ++k)
        inOrder += once[k] == (once[k - 1] + 1) % 4;
    CHECK (once == again && inOrder < 10);
    // Notes: Steps, the transport stopped: notes 36 to 39 play steps 1 to 4, 44 is step 1 again, and a softer note
    // plays its step softer.
    Instance n;
    auto p = patch (n, 8);
    p.push_back ({ "Notes", n.valueOf ("Notes", "Steps") });
    n.setup (p);
    const int keys[] = { 36, 36, 37, 38, 39, 44, 39 };
    const double velocity[] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 0.5 };
    n.render (48000 * 2, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
        for (int i = 0; i < 7; ++i)
            if (at == (uint64_t) i * 12032) e.note (0, CLAP_EVENT_NOTE_ON, (int16_t) keys[i], velocity[i]);
    });
    const auto hit = stepPeaks (l, 12032, 7);
    CHECK (whichStep (hit[1], levels) == 0 && whichStep (hit[2], levels) == 1 && whichStep (hit[3], levels) == 2);
    CHECK (whichStep (hit[4], levels) == 3 && whichStep (hit[5], levels) == 0 && hit[6] < hit[4] * 0.7f);
}

void testChanceAndRatchet()
{
    std::vector<float> l, r, l2, r2;
    auto t = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
    // Chance 0 %: nothing plays; 50 %: about half the steps, the same ones when played again.
    {
        Instance a;
        auto p = clickPatch (a);
        p.push_back ({ "Chance", 0.0 });
        a.setup (p);
        a.render (48000 * 2, 128, l, r, t);
        CHECK (onsets (l).empty());
    }
    std::vector<long> once, again;
    for (auto* hits : { &once, &again })
    {
        Instance a;
        auto p = clickPatch (a);
        p.push_back ({ "Chance", 0.5 });
        a.setup (p);
        a.render (48000 * 8, 128, l, r, t);
        *hits = onsets (l);
    }
    CHECK (once == again && once.size() >= 8 && once.size() <= 24); // of 32 steps
    // Ratchet 3: three hits a step, a third of a step apart (eighths at 120 BPM: 4,000 frames).
    Instance a;
    auto p = clickPatch (a);
    p.push_back ({ "Ratchet", 3 });
    p.push_back ({ "VCA Decay", 0.0 });
    a.setup (p);
    a.render (48000 * 2, 128, l, r, t);
    const auto hits = onsets (l, 1e-3f, 1e-4f, 96);
    CHECK (hits.size() == 24);
    bool spaced = hits.size() == 24;
    for (size_t i = 4; spaced && i < hits.size(); ++i) // from the second step on
        spaced = std::labs ((hits[i] - hits[3]) - (long) (i - 3) * 4000) <= 2;
    CHECK (spaced);
    // Stop, and Run switched off, end a step's Ratchet hits with the sequence: a hit sounding rings out, none follows.
    for (const bool byRun : { false, true })
    {
        Instance b;
        auto q = clickPatch (b);
        q.push_back ({ "Ratchet", 4 });
        q.push_back ({ "VCA Decay", 0.0 });
        b.setup (q);
        constexpr uint64_t stopAt = 106 * 128; // 1,568 frames into the second step (eighths: 12,000 frames; hits 3,000 apart)
        b.render (48000, 128, l, r, [&] (uint64_t at) { return ! byRun && at >= stopAt ? Transport { false, 120.0, 0.0 } : t (at); },
                  [&] (uint64_t at, uint32_t, Events& e) { if (byRun && at == stopAt) e.param (0, b.id ("Run"), 0.0); });
        const auto played = onsets (l, 1e-3f, 1e-4f, 96);
        CHECK (played.size() == 5); // the first step's four and the second's first
        CHECK (! played.empty() && played.back() < (long) stopAt);
    }
}

void testPatchRoutings()
{
    // A darker patch than the click: VCO 1 at 144 Hz through a low cutoff.
    auto render = [] (std::vector<std::pair<std::string, double>> extra) {
        Instance a;
        std::vector<std::pair<std::string, double>> v { { "VCO 1 Level", 1.0 }, { "VCO 2 Level", 0.0 }, { "Noise Level", 0.0 }, { "VCO 1 Freq", 0.5 },
            { "VCO 1 EG Amt", 0.0 }, { "Cutoff", 0.35 }, { "Resonance", 0.0 }, { "VCF EG Amt", 0.0 }, { "VCA Decay", 0.5 }, { "Clock Div", 3.0 },
            { "Velocity 1", 1.0 }, { "Velocity 2", 0.2 }, { "Pitch 1", 0.0 }, { "Pitch 2", 0.0 }, { "Length", 2.0 } };
        v.insert (v.end(), extra.begin(), extra.end());
        a.setup (v);
        std::vector<float> l, r;
        a.render (48000 * 2, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        return l;
    };
    // A routing moves the cutoff as far as turning Cutoff would (the knob spans 10 octaves): one step on repeat
    // (Length 1) with a routing, against no routing and the knob that far up: the same sound from the second step
    // (the first differs: a knob set just before Play is still easing in, where a routing lands on the step).
    auto rmsDiff = [] (const std::vector<float>& a, const std::vector<float>& b) {
        double d = 0, e = 0;
        for (size_t i = 12000; i < a.size(); ++i) d += (double) (a[i] - b[i]) * (a[i] - b[i]), e += (double) b[i] * b[i];
        return std::sqrt (d / (e + 1e-30));
    };
    // Pitch > Cutoff +100 %: Pitch 1 an octave up (0.2 of +-5 octaves) takes the cutoff an octave (0.1) up; -100 % down.
    CHECK (rmsDiff (render ({ { "Length", 1 }, { "Pitch 1", 0.2 }, { "Pitch > Cutoff", 1.0 } }), render ({ { "Length", 1 }, { "Pitch 1", 0.2 }, { "Cutoff", 0.45 } })) < 1e-4);
    CHECK (rmsDiff (render ({ { "Length", 1 }, { "Pitch 1", 0.2 }, { "Pitch > Cutoff", -1.0 } }), render ({ { "Length", 1 }, { "Pitch 1", 0.2 }, { "Cutoff", 0.25 } })) < 1e-4);
    // Vel > Cutoff +100 %: velocity 0.5 takes it 2 octaves up (4 at full velocity).
    CHECK (rmsDiff (render ({ { "Length", 1 }, { "Velocity 1", 0.5 }, { "Vel > Cutoff", 1.0 }, { "Cutoff", 0.25 } }),
                    render ({ { "Length", 1 }, { "Velocity 1", 0.5 }, { "Cutoff", 0.45 } })) < 1e-4);
    // And without them the two steps' cutoffs are the same: the routings at 0 change nothing.
    CHECK (rmsDiff (render ({ { "Vel > Cutoff", 0.0 }, { "Pitch > Cutoff", 0.0 } }), render ({})) == 0.0);
    // VCF EG > VCO 2: VCO 2 alone, a long VCF EG: its pitch high at the hit and falling with the envelope.
    Instance a;
    a.setup ({ { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "VCO 2 Wave", 1.0 }, { "VCO 2 Freq", 0.4 }, { "VCO 2 EG Amt", 0.0 },
               { "Cutoff", 1.0 }, { "Resonance", 0.0 }, { "VCF EG Amt", 0.0 }, { "VCF Decay", 0.6 }, { "VCA EG", 0.0 }, { "VCA Decay", 1.0 },
               { "VCF EG > VCO 2", 0.25 }, { "1-2 FM Amt", 0.0 } });
    std::vector<float> l, r;
    a.render (48000, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
        if (at == 0) a.set (e, "Trigger", 1.0);
    });
    const double early = crossings (l, 0, 2400, 0.002f) / 0.05, late = crossings (l, 38400, 48000, 0.002f) / 0.2;
    CHECK (early > late * 2.0);
}

void testVelocity()
{
    // A soft step after a loud one with a long tail: the tail is not cut (it keeps falling smoothly), and a
    // zero-velocity step adds nothing.
    std::vector<float> l, r;
    Instance a;
    auto patch = clickPatch (a);
    patch.push_back ({ "VCA Decay", 0.8 });
    for (int i = 2; i <= 8; ++i)
        patch.push_back ({ "Velocity " + std::to_string (i), i == 2 ? 0.0 : 0.1 });
    patch.push_back ({ "Velocity 1", 1.0 });
    a.setup (patch);
    a.render (48000, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
    auto rms = [&] (long from, long n) { double s = 0; for (long i = from; i < from + n; ++i) s += (double) l[(size_t) i] * l[(size_t) i]; return std::sqrt (s / n); };
    const double before = rms (12000 - 960, 960), after = rms (12000, 960), later = rms (24000, 960);
    if (std::getenv ("ANVIL_DEBUG"))
        for (long at = 0; at < 48000; at += 2000)
            std::printf ("debug velocity %ld: %.4f\n", at, rms (at, 960));
    CHECK (before > 0.01 && after < before * 1.05 && after > before * 0.5); // step 2 (velocity 0): no dip, no new hit
    CHECK (later < after * 1.05);                                             // step 3 (0.1): below the tail, no rise
}

// A softer step while a louder one is still rising does not cut its attack: the hit sounds to the bit as the louder
// one alone until its peak (the softer step's shorter decay then takes over), and as loud.
void testSofterStepInAttack()
{
    std::vector<float> l, r, alone;
    auto patch = [] (Instance& a, const char* vcaEg) {
        auto p = clickPatch (a);
        p.push_back ({ "VCA EG", a.valueOf ("VCA EG", vcaEg) });
        p.push_back ({ "VCA Decay", 0.5 }); // 316 ms: the level at the peak is the hit's loudest
        return p;
    };
    auto firstDifference = [] (const std::vector<float>& a, const std::vector<float>& b) {
        long i = 0;
        while (i < (long) a.size() && i < (long) b.size() && a[(size_t) i] == b[(size_t) i])
            ++i;
        return i;
    };
    auto loudest = [] (const std::vector<float>& x) {
        float m = 0.0f;
        for (float s : x)
            m = std::max (m, std::fabs (s));
        return m;
    };
    // Notes: Steps, stopped: step 1 at velocity 1, then at 0.4 on the same frame (a host that gives a block's notes
    // all on its first frame) or half a millisecond later (24 frames: the first one's 1 ms attack half done).
    auto notes = [&] (std::vector<std::pair<uint64_t, double>> list, std::vector<float>& out) {
        Instance a;
        auto p = patch (a, "Fast");
        p.push_back ({ "Notes", a.valueOf ("Notes", "Steps") });
        a.setup (p);
        a.render (12000, 128, out, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t n, Events& e) {
            for (auto& [when, velocity] : list)
                if (when >= at && when < at + n)
                    e.note ((uint32_t) (when - at), CLAP_EVENT_NOTE_ON, 36, velocity);
        });
    };
    notes ({ { 1280, 1.0 } }, alone);
    CHECK (firstDifference (alone, std::vector<float> (alone.size(), 0.0f)) >= 1280 && loudest (alone) > 0.3f);
    for (uint64_t later : { 0, 24 })
    {
        notes ({ { 1280, 1.0 }, { 1280 + later, 0.4 } }, l);
        if (std::getenv ("ANVIL_DEBUG"))
            std::printf ("debug softer note %llu frames later: same until %ld, loudest %.4f of %.4f\n", (unsigned long long) later,
                         firstDifference (l, alone), loudest (l), loudest (alone));
        CHECK (firstDifference (l, alone) >= 1280 + 47 && loudest (l) > loudest (alone) * 0.999f);
    }
    // Two steps on one frame, the louder sent first or second (step 1 at 1.0, step 2 at 0.4, pitched up a fifth, Vel >
    // Cutoff on): the louder plays whole, its pitch and cutoff too, whatever order the host sends them in.
    auto pair = [&] (bool louderFirst, bool both, std::vector<float>& out) {
        Instance a;
        auto p = patch (a, "Fast");
        p.push_back ({ "Notes", a.valueOf ("Notes", "Steps") });
        p.push_back ({ "Pitch 2", 7.0 });
        p.push_back ({ "Vel > Cutoff", 0.5 });
        a.setup (p);
        a.render (12000, 128, out, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t n, Events& e) {
            if (1280 < at || 1280 >= at + n)
                return;
            const uint32_t t = (uint32_t) (1280 - at);
            if (louderFirst) e.note (t, CLAP_EVENT_NOTE_ON, 36, 1.0);
            if (both) e.note (t, CLAP_EVENT_NOTE_ON, 37, 0.4);
            if (! louderFirst) e.note (t, CLAP_EVENT_NOTE_ON, 36, 1.0);
        });
    };
    std::vector<float> loudAlone, loudFirst, loudSecond;
    pair (true, false, loudAlone);
    pair (true, true, loudFirst);
    pair (false, true, loudSecond);
    CHECK (loudest (loudAlone) > 0.3f && loudFirst == loudAlone && loudSecond == loudAlone);
    // VCA EG Slow (100 ms to the peak) at 1/32 (62.5 ms a step at 120 BPM): step 1 at velocity 1, step 2 at 0.6 while
    // step 1 still rises. Step 1 reaches its full peak, as with both steps at 1.
    auto steps = [&] (double second, std::vector<float>& out) {
        Instance a;
        auto p = patch (a, "Slow");
        p.push_back ({ "Clock Div", a.valueOf ("Clock Div", "1/32") });
        p.push_back ({ "Length", 2 });
        p.push_back ({ "Velocity 1", 1.0 });
        p.push_back ({ "Velocity 2", second });
        a.setup (p);
        a.render (6000, 128, out, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
    };
    steps (1.0, alone);
    steps (0.6, l);
    if (std::getenv ("ANVIL_DEBUG"))
        std::printf ("debug slow attack, a softer step 2: same until %ld, loudest %.4f of %.4f\n", firstDifference (l, alone), loudest (l), loudest (alone));
    CHECK (firstDifference (l, alone) >= 4750 && loudest (l) > loudest (alone) * 0.999f);
}

// Rising zero crossings (with a little hysteresis) in [from, to): the frequency of a clean wave, times the window.
long crossings (const std::vector<float>& x, size_t from, size_t to, float hysteresis = 0.002f)
{
    long n = 0;
    bool high = x[from] > 0.0f;
    for (size_t i = from; i < to; ++i)
    {
        if (! high && x[i] > hysteresis) high = true, ++n;
        else if (high && x[i] < -hysteresis) high = false;
    }
    return n;
}

void testPitchAndFm()
{
    // One held hit (Trigger with the transport stopped), VCO 1 alone as a triangle through an open filter.
    auto held = [] (Instance& a, std::vector<std::pair<std::string, double>> extra) {
        std::vector<std::pair<std::string, double>> v { { "VCO 1 Level", 1.0 }, { "VCO 2 Level", 0.0 }, { "Noise Level", 0.0 },
            { "VCO 1 Wave", 1.0 }, { "VCO 2 Wave", 1.0 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.0 },
            { "VCO EG > FM 1-2 Amt", 0.0 }, { "Cutoff", 1.0 }, { "Resonance", 0.0 }, { "VCF EG Amt", 0.0 }, { "VCA EG", 0.0 },
            { "VCA Decay", 1.0 }, { "Volume", 0.5 }, { "VCO 1 Freq", 0.5 }, { "VCO 2 Freq", 0.5 } };
        v.insert (v.end(), extra.begin(), extra.end());
        a.setup (v);
        std::vector<float> l, r;
        a.render (48000, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0) a.set (e, "Trigger", 1.0);
        });
        return l;
    };
    auto hz = [] (const std::vector<float>& l, double from, double to) { return crossings (l, (size_t) (from * 48000), (size_t) (to * 48000)) / (to - from); };
    {
        Instance a; // VCO 1 Freq at the middle: 4.5 Hz * 2^5 = 144 Hz
        const double f = hz (held (a, {}), 0.2, 0.7);
        CHECK (std::fabs (f - 144.0) <= 2.0);
    }
    {
        Instance a; // step 1's Pitch at +20 % of +-5 octaves: an octave up, on VCO 1 with Seq Pitch Mod at VCO 1&2
        const double f = hz (held (a, { { "Pitch 1", 0.2 }, { "Seq Pitch Mod", a.valueOf ("Seq Pitch Mod", "VCO 1&2") } }), 0.2, 0.7);
        CHECK (std::fabs (f - 288.0) <= 2.0);
    }
    for (const char* route : { "Off", "VCO 2" })
    {
        Instance a; // not on VCO 1 in either
        const double f = hz (held (a, { { "Pitch 1", 0.2 }, { "Seq Pitch Mod", a.valueOf ("Seq Pitch Mod", route) } }), 0.2, 0.7);
        CHECK (std::fabs (f - 144.0) <= 2.0);
    }
    {
        Instance a; // ...and VCO 2 hears it with VCO 2
        const double f = hz (held (a, { { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "Pitch 1", 0.2 },
                                         { "Seq Pitch Mod", a.valueOf ("Seq Pitch Mod", "VCO 2") } }), 0.2, 0.7);
        CHECK (std::fabs (f - 288.0) <= 2.0);
    }

    // The new knob: VCO EG > FM 1-2 Amt. VCO 2 alone at 144 Hz, VCO 1 at 36 Hz as the modulator, a short VCO EG.
    // Linear FM by a triangle at depth d raises VCO 2's average frequency (it cannot go below 0 Hz).
    const std::vector<std::pair<std::string, double>> fm { { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "VCO 1 Freq", 0.3 },
                                                           { "VCO Decay", 0.6 }, { "VCA EG", 0.0 } };
    auto with = [&] (double amount, double eg) {
        auto v = fm;
        v.push_back ({ "1-2 FM Amt", amount });
        v.push_back ({ "VCO EG > FM 1-2 Amt", eg });
        return v;
    };
    Instance plain, up, down;
    const auto none = held (plain, with (0.0, 0.0));
    const auto rising = held (up, with (0.0, 1.0));    // FM deep at the hit, gone as the VCO EG falls
    const auto falling = held (down, with (1.0, -1.0)); // FM gone at the hit, full as the VCO EG falls
    const double noneEarly = hz (none, 0.0, 0.05), noneLate = hz (none, 0.8, 1.0);
    const double upEarly = hz (rising, 0.0, 0.05), upLate = hz (rising, 0.8, 1.0);
    const double downEarly = hz (falling, 0.0, 0.05), downLate = hz (falling, 0.8, 1.0);
    if (std::getenv ("ANVIL_DEBUG"))
        std::printf ("debug fm: none %.0f/%.0f  up %.0f/%.0f  down %.0f/%.0f\n", noneEarly, noneLate, upEarly, upLate, downEarly, downLate);
    CHECK (std::fabs (noneEarly - 144.0) <= 25.0 && std::fabs (noneLate - 144.0) <= 6.0);
    CHECK (upEarly > noneEarly + 25.0 && upLate < noneLate + 15.0);      // deep FM at the hit, little by the end
    CHECK (downEarly < noneEarly + 15.0 && downLate > noneLate + 25.0);  // none at the hit, deep by the end
}

void testExtremes()
{
    // Random settings, every one in its range: the output stays a number and within full scale.
    std::mt19937 random (7);
    std::vector<float> l, r;
    for (int round = 0; round < 60; ++round)
    {
        Instance a;
        std::vector<std::pair<std::string, double>> values;
        for (uint32_t i = 0; i < a.params->count (a.plugin); ++i)
        {
            clap_param_info info {};
            a.params->get_info (a.plugin, i, &info);
            if (std::string (info.name) == "Trigger" || std::string (info.name) == "Advance")
                continue;
            std::uniform_real_distribution<double> d (info.min_value, info.max_value);
            double v = round < 2 ? (round == 0 ? info.min_value : info.max_value) : d (random);
            if (info.flags & CLAP_PARAM_IS_STEPPED)
                v = std::round (v);
            values.push_back ({ info.name, v });
        }
        a.setup (values);
        a.render (24000, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 170.0, 48000.0, at); });
        bool finite = true;
        float peak = 0.0f;
        for (float s : l)
            finite &= std::isfinite (s), peak = std::max (peak, std::fabs (s));
        CHECK (finite && peak <= 1.0f);
    }
}

void demos (const std::string& folder)
{
    // A few patterns to listen to, 8 s each at 120 BPM: the factory presets. Each preset (loaded by its key) must
    // give exactly the values listed here and the same sound; the files are rendered from the preset.
    struct Demo { const char* file; const char* preset; std::vector<std::pair<std::string, double>> values; };
    Instance probe;
    const double slow = probe.valueOf ("VCA EG", "Slow"), sixteenth = probe.valueOf ("Clock Div", "1/16");
    std::vector<Demo> list {
        // 0.9.0: HYPNOTIK, first in the table (and the patch a new Anvil opens with, testOpening).
        { "demo-hypnotik.wav", "hypnotik", { { "VCO Decay", 0.071 }, { "1-2 FM Amt", 0.417 }, { "VCO EG > FM 1-2 Amt", 0.60599995 }, { "VCO 1 Freq", 0.56 }, { "VCO 1 EG Amt", 0.748 }, { "VCO 1 Wave", 1.0 }, { "VCO 2 Freq", 0.575 }, { "VCO 2 EG Amt", 0.78999996 }, { "VCO 2 Wave", 1.0 }, { "Seq Pitch Mod", 2.0 }, { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "Cutoff", 0.622 }, { "Resonance", 0.598 }, { "VCF Decay", 0.291 }, { "VCF EG Amt", 0.59000003 }, { "VCA Decay", 0.572 }, { "Volume", 0.606 }, { "Clock Div", 5.0 }, { "Pitch 1", 0.576 }, { "Pitch 2", -0.32599998 }, { "Pitch 3", -0.752 }, { "Pitch 4", 0.15799999 }, { "Pitch 5", 0.41799998 }, { "Pitch 6", 0.55999994 }, { "Pitch 7", -0.912 }, { "Pitch 8", 1.0 }, { "Velocity 2", 1.0 }, { "Velocity 3", 0.693 }, { "Velocity 4", 1.0 }, { "Velocity 6", 0.0 }, { "Velocity 7", 0.882 } } },
        { "demo-fm-perc.wav", "fm-perc", { { "1-2 FM Amt", 0.25 }, { "VCO EG > FM 1-2 Amt", 0.7 }, { "VCO Decay", 0.3 }, { "VCO 2 Level", 1.0 },
                                { "VCO 1 Level", 0.0 }, { "Cutoff", 0.7 }, { "Resonance", 0.4 }, { "VCA Decay", 0.35 }, { "Clock Div", sixteenth },
                                { "Pitch 2", 0.4 }, { "Pitch 4", -0.3 }, { "Pitch 6", 0.8 }, { "Velocity 3", 0.3 }, { "Velocity 7", 0.5 } } },
        { "demo-sync-bass.wav", "sync-bass", { { "Hard Sync", 1.0 }, { "VCO 2 EG Amt", 0.6 }, { "VCO 1 Freq", 0.3 }, { "VCO 2 Freq", 0.45 },
                                  { "VCO 1 Level", 0.3 }, { "VCO 2 Level", 0.9 }, { "Cutoff", 0.4 }, { "Resonance", 0.55 }, { "VCF EG Amt", 0.5 },
                                  { "VCA EG", slow }, { "VCA Decay", 0.5 }, { "Clock Div", sixteenth }, { "Pitch 1", 0.0 }, { "Pitch 3", 0.5 },
                                  { "Pitch 5", -0.4 }, { "Pitch 8", 0.25 } } },
        { "demo-acid-steps.wav", "acid-steps", { { "VCO 1 Freq", 0.34 }, { "VCO 2 Freq", 0.342 }, { "VCO 1 Level", 0.7 }, { "VCO 2 Level", 0.6 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 EG Amt", 0.0 }, { "VCO Decay", 0.3 }, { "Cutoff", 0.42 }, { "Resonance", 0.6 }, { "VCF EG Amt", 0.45 }, { "VCF Decay", 0.33 }, { "VCA Decay", 0.42 }, { "Clock Div", 5.0 }, { "Length", 7.0 }, { "Swing", 0.58 }, { "Quantize", 4.0 }, { "Pitch > Cutoff", 0.5 }, { "Vel > Cutoff", 0.4 }, { "Pitch 3", 0.2 }, { "Pitch 4", 0.05 }, { "Pitch 6", 0.117 }, { "Pitch 7", 0.083 }, { "Velocity 2", 0.5 }, { "Velocity 3", 0.8 }, { "Velocity 4", 0.6 }, { "Velocity 5", 1.0 }, { "Velocity 6", 0.4 }, { "Velocity 7", 0.7 } } },
        // 0.8.0: the FM set (Growl Morph and Tidal Morph as 0.9.0 redesigned them).
        { "demo-growl-morph.wav", "growl-morph", { { "Seq Pitch Mod", 2.0 }, { "VCO 1 Freq", 0.3278 }, { "VCO 1 Wave", 1.0 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 1 Level", 0.55 }, { "VCO 2 Freq", 0.4278 }, { "VCO 2 EG Amt", 0.0 }, { "VCO 2 Level", 1.0 }, { "1-2 FM Amt", 0.55 }, { "VCO EG > FM 1-2 Amt", -0.6 }, { "VCO Decay", 0.5 }, { "VCF EG > VCO 2", -0.15 }, { "Cutoff", 0.42 }, { "Resonance", 0.65 }, { "VCF EG Amt", 0.45 }, { "VCF Decay", 0.42 }, { "Vel > Cutoff", 0.35 }, { "Noise/VCF Mod", 0.12 }, { "VCA Decay", 0.5 }, { "Volume", 0.88 }, { "Clock Div", 5.0 }, { "Length", 7.0 }, { "Swing", 0.57 }, { "Pitch 2", 0.2 }, { "Pitch 3", 0.1167 }, { "Pitch 4", 0.3167 }, { "Pitch 5", 0.05 }, { "Pitch 6", 0.25 }, { "Pitch 7", -0.0833 }, { "Velocity 1", 1.0 }, { "Velocity 2", 0.45 }, { "Velocity 3", 0.8 }, { "Velocity 4", 0.35 }, { "Velocity 5", 1.0 }, { "Velocity 6", 0.55 }, { "Velocity 7", 0.7 } } },
        { "demo-ratio-steps.wav", "ratio-steps", { { "Seq Pitch Mod", 2.0 }, { "Quantize", 6.0 }, { "VCO 1 Freq", 0.3861 }, { "VCO 1 Wave", 1.0 }, { "VCO 1 Level", 0.0 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 Freq", 0.3861 }, { "VCO 2 Wave", 1.0 }, { "VCO 2 Level", 1.0 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.5 }, { "VCO EG > FM 1-2 Amt", 0.45 }, { "VCO Decay", 0.4 }, { "Cutoff", 0.78 }, { "Resonance", 0.2 }, { "VCF EG Amt", 0.2 }, { "VCA Decay", 0.45 }, { "Volume", 0.8 }, { "Clock Div", 5.0 }, { "Pitch 2", 0.1167 }, { "Pitch 3", 0.2 }, { "Pitch 4", 0.3167 }, { "Pitch 5", 0.4 }, { "Pitch 6", 0.3167 }, { "Pitch 7", 0.2 }, { "Pitch 8", 0.1167 }, { "Velocity 2", 0.7 }, { "Velocity 3", 0.85 }, { "Velocity 4", 0.7 }, { "Velocity 6", 0.7 }, { "Velocity 7", 0.85 }, { "Velocity 8", 0.7 } } },
        { "demo-tidal-morph.wav", "tidal-morph", { { "Seq Pitch Mod", 2.0 }, { "VCO 1 Freq", 0.3861 }, { "VCO 1 Wave", 1.0 }, { "VCO 1 Level", 0.55 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 Freq", 0.3861 }, { "VCO 2 Level", 0.85 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.6 }, { "VCO EG > FM 1-2 Amt", -0.45 }, { "VCO Decay", 0.62 }, { "VCF EG > VCO 2", -0.14 }, { "Cutoff", 0.55 }, { "Resonance", 0.62 }, { "VCF Decay", 0.62 }, { "VCF EG Amt", -0.5 }, { "Vel > Cutoff", 0.6 }, { "Noise Color", 1.0 }, { "Noise Level", 0.22 }, { "Noise/VCF Mod", 0.1 }, { "VCA EG", 1.0 }, { "VCA Decay", 0.8 }, { "Volume", 0.72 }, { "Clock Div", 1.0 }, { "Length", 7.0 }, { "Direction", 2.0 }, { "Pitch 2", 0.117 }, { "Pitch 3", 0.2017 }, { "Pitch 4", 0.065 }, { "Pitch 5", 0.3167 }, { "Pitch 6", 0.15 }, { "Pitch 7", 0.4 }, { "Velocity 1", 0.3 }, { "Velocity 2", 0.45 }, { "Velocity 3", 0.6 }, { "Velocity 4", 0.75 }, { "Velocity 5", 0.9 }, { "Velocity 6", 1.0 }, { "Velocity 7", 0.95 } } },
        { "demo-glass-bells.wav", "glass-bells", { { "Quantize", 4.0 }, { "VCO 1 Freq", 0.5361 }, { "VCO 1 Wave", 1.0 }, { "VCO 1 Level", 0.0 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 Freq", 0.5861 }, { "VCO 2 Wave", 1.0 }, { "VCO 2 Level", 1.0 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.2 }, { "VCO EG > FM 1-2 Amt", 0.6 }, { "VCO Decay", 0.45 }, { "Cutoff", 0.85 }, { "Resonance", 0.1 }, { "VCF EG Amt", 0.0 }, { "VCA Decay", 0.62 }, { "Volume", 0.55 }, { "Clock Div", 5.0 }, { "Swing", 0.55 }, { "Pitch 2", 0.05 }, { "Pitch 3", 0.1167 }, { "Pitch 4", 0.1667 }, { "Pitch 5", 0.2 }, { "Pitch 6", 0.1667 }, { "Pitch 7", 0.1167 }, { "Pitch 8", 0.25 }, { "Velocity 4", 0.55 }, { "Velocity 5", 0.95 }, { "Velocity 7", 0.75 }, { "Velocity 8", 0.7 } } },
        { "demo-metal-hats.wav", "metal-hats", { { "Seq Pitch Mod", 2.0 }, { "VCO 1 Freq", 0.7796 }, { "VCO 1 Level", 0.3 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 Freq", 0.8352 }, { "VCO 2 Level", 1.0 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.85 }, { "VCO Decay", 0.2 }, { "Noise Level", 0.35 }, { "VCF Mode", 1.0 }, { "Cutoff", 0.7 }, { "Resonance", 0.3 }, { "VCF EG Amt", 0.1 }, { "VCF Decay", 0.2 }, { "VCA Decay", 0.25 }, { "Volume", 0.8 }, { "Clock Div", 5.0 }, { "Pitch 2", 0.01 }, { "Pitch 3", -0.008 }, { "Pitch 4", 0.015 }, { "Pitch 6", 0.006 }, { "Pitch 7", -0.012 }, { "Pitch 8", 0.02 }, { "Velocity 2", 0.35 }, { "Velocity 3", 0.65 }, { "Velocity 4", 0.35 }, { "Velocity 5", 0.9 }, { "Velocity 6", 0.35 }, { "Velocity 7", 0.65 }, { "Velocity 8", 0.5 } } },
        // 0.10.0: the owner's patches from the MPC.
        { "demo-digits.wav", "digits", { { "VCO Decay", 0.0 }, { "1-2 FM Amt", 0.496 }, { "VCO EG > FM 1-2 Amt", 1.0 }, { "VCO 1 Freq", 0.352 }, { "VCO 1 EG Amt", -0.055999994 }, { "VCO 1 Wave", 1.0 }, { "VCO 2 Freq", 0.525 }, { "VCO 2 EG Amt", 0.44799995 }, { "VCO 2 Wave", 1.0 }, { "Seq Pitch Mod", 2.0 }, { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "Cutoff", 1.0 }, { "Resonance", 0.686 }, { "VCF Decay", 0.622 }, { "VCF EG Amt", 0.30799997 }, { "VCA Decay", 0.528 }, { "Volume", 0.606 }, { "Vel > Cutoff", 0.0075000525 }, { "Clock Div", 5.0 }, { "Pitch 1", 0.638 }, { "Pitch 2", 0.544 }, { "Pitch 3", 0.39600003 }, { "Pitch 4", 0.73800004 }, { "Pitch 5", 0.36800003 }, { "Pitch 6", 0.20599997 }, { "Pitch 7", 0.55999994 }, { "Pitch 8", 0.29400003 }, { "Velocity 2", 1.0 }, { "Velocity 3", 1.0 }, { "Velocity 4", 1.0 }, { "Velocity 6", 1.0 }, { "Velocity 7", 0.882 }, { "Velocity 8", 1.0 } } },
        { "demo-gel.wav", "gel", { { "VCO Decay", 0.359 }, { "VCO EG > FM 1-2 Amt", 0.024000049 }, { "VCO 1 Freq", 0.276 }, { "VCO 2 Freq", 0.45 }, { "VCO 2 EG Amt", 0.6 }, { "Hard Sync", 1.0 }, { "VCO 1 Level", 0.3 }, { "VCO 2 Level", 0.9 }, { "Cutoff", 0.371 }, { "Resonance", 0.55 }, { "VCF Decay", 0.559 }, { "VCF EG Amt", 0.814 }, { "VCA EG", 1.0 }, { "VCA Decay", 0.5 }, { "Clock Div", 5.0 }, { "Pitch 3", 0.5 }, { "Pitch 5", -0.4 }, { "Pitch 8", 0.25 } } },
        { "demo-snapperz.wav", "snapperz", { { "VCO Decay", 0.181 }, { "VCO EG > FM 1-2 Amt", 1.0 }, { "VCO 1 Freq", 0.0 }, { "VCO 1 EG Amt", 1.0 }, { "VCO 1 Wave", 1.0 }, { "VCO 2 Freq", 0.419 }, { "VCO 2 EG Amt", 0.678 }, { "VCO 2 Wave", 1.0 }, { "Seq Pitch Mod", 2.0 }, { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "Cutoff", 1.0 }, { "Resonance", 0.598 }, { "VCF Decay", 0.559 }, { "VCF EG Amt", 1.0 }, { "VCA Decay", 0.548 }, { "Volume", 0.606 }, { "Clock Div", 5.0 }, { "Pitch 1", -0.222 }, { "Pitch 2", 0.20000005 }, { "Pitch 3", 0.51199996 }, { "Pitch 4", 0.73399997 }, { "Pitch 5", 0.666 }, { "Pitch 6", 0.57000005 }, { "Pitch 7", 0.24399996 }, { "Pitch 8", 0.36800003 }, { "Velocity 2", 0.689 }, { "Velocity 3", 0.599 }, { "Velocity 4", 0.338 }, { "Velocity 6", 0.675 }, { "Velocity 7", 0.61 }, { "Velocity 8", 0.448 } } },
        { "demo-woodblock.wav", "woodblock", { { "VCO Decay", 0.0 }, { "1-2 FM Amt", 0.551 }, { "VCO EG > FM 1-2 Amt", 1.0 }, { "VCO 1 Freq", 0.692 }, { "VCO 1 EG Amt", -0.102 }, { "VCO 1 Wave", 1.0 }, { "VCO 2 Freq", 0.414 }, { "VCO 2 EG Amt", 0.32200003 }, { "VCO 2 Wave", 1.0 }, { "Seq Pitch Mod", 2.0 }, { "VCO 1 Level", 0.0 }, { "VCO 2 Level", 1.0 }, { "Cutoff", 0.543 }, { "Resonance", 0.598 }, { "VCF Decay", 0.256 }, { "VCF EG Amt", 0.76400006 }, { "VCA Decay", 0.547 }, { "Volume", 0.606 }, { "Clock Div", 5.0 }, { "Pitch 1", 0.576 }, { "Pitch 2", 0.544 }, { "Pitch 3", 0.51199996 }, { "Pitch 4", 0.73399997 }, { "Pitch 5", 0.666 }, { "Pitch 6", 0.57000005 }, { "Pitch 7", 0.24399996 }, { "Pitch 8", 0.36800003 }, { "Velocity 2", 0.689 }, { "Velocity 3", 0.599 }, { "Velocity 4", 0.338 }, { "Velocity 6", 0.675 }, { "Velocity 7", 0.61 }, { "Velocity 8", 0.448 } } },
        { "demo-zinc-hats.wav", "zinc-hats", { { "Seq Pitch Mod", 2.0 }, { "VCO 1 Freq", 0.5809 }, { "VCO 1 Wave", 1.0 }, { "VCO 1 Level", 0.636 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 Freq", 0.8131 }, { "VCO 2 Level", 1.0 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.5155 }, { "VCO Decay", 0.2 }, { "Noise Level", 0.6138 }, { "VCF Mode", 0.0 }, { "Cutoff", 0.7331 }, { "Resonance", 0.6548 }, { "VCF EG Amt", 0.5539 }, { "VCF Decay", 0.0295 }, { "VCA Decay", 0.2729 }, { "Volume", 0.8 }, { "Clock Div", 5.0 }, { "Pitch 2", 0.01 }, { "Pitch 3", -0.008 }, { "Pitch 4", 0.015 }, { "Pitch 6", 0.006 }, { "Pitch 7", -0.012 }, { "Pitch 8", 0.02 }, { "Velocity 2", 0.35 }, { "Velocity 3", 0.65 }, { "Velocity 4", 0.35 }, { "Velocity 5", 0.9 }, { "Velocity 6", 0.35 }, { "Velocity 7", 0.65 }, { "Velocity 8", 0.5 } } },
    };
    for (auto& demo : list)
    {
        Instance a, b;
        a.setup (demo.values);
        CHECK (b.loadPreset (demo.preset));
        b.setup ({}); // the same one-frame start as a's
        for (auto& [name, id] : a.ids)
            CHECK (a.value (name) == b.value (name));
        std::vector<float> l, r, l2, r2;
        // As in testState: a preset load settles at once and hand-set values glide, so both rest a stopped block.
        const auto rest = [] (uint64_t) { return Transport { false, 120.0, 0.0 }; };
        a.render (128, 128, l, r, rest);
        b.render (128, 128, l2, r2, rest);
        auto t = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
        a.render (48000 * 8, 128, l, r, t);
        b.render (48000 * 8, 128, l2, r2, t);
        CHECK (l == l2 && r == r2);
        if (std::strcmp (demo.preset, "zinc-hats") == 0)
        {
            // The accented first hat reaches 90% of its energy between the 11 and 16 ms marks.
            double energy = 0.0, at11 = 0.0, at16 = 0.0;
            for (int i = 0; i < 6000; ++i) // one sixteenth at 120 bpm, 48 kHz
            {
                energy += l2[i] * l2[i];
                if (i + 1 == 11 * 48) at11 = energy;
                if (i + 1 == 16 * 48) at16 = energy;
            }
            CHECK (at11 < 0.9 * energy && at16 > 0.9 * energy);
        }
        const auto path = folder + "/" + demo.file;
        CHECK (writeWav (path.c_str(), l2, r2, 48000));
    }
}
} // namespace

void testQuantize()
{
    // One held hit (Trigger, the transport stopped), VCO 1 alone as a triangle at 144 Hz through an open filter;
    // step 1's Pitch at 10.8 % of +-5 octaves: 6.48 semitones up.
    auto held = [] (Instance& a, std::vector<std::pair<std::string, double>> extra) {
        std::vector<std::pair<std::string, double>> v { { "VCO 1 Level", 1.0 }, { "VCO 2 Level", 0.0 }, { "Noise Level", 0.0 },
            { "VCO 1 Wave", 1.0 }, { "VCO 1 EG Amt", 0.0 }, { "VCO 2 EG Amt", 0.0 }, { "Cutoff", 1.0 }, { "Resonance", 0.0 },
            { "VCF EG Amt", 0.0 }, { "VCA Decay", 1.0 }, { "Volume", 0.5 }, { "VCO 1 Freq", 0.5 } };
        v.insert (v.end(), extra.begin(), extra.end());
        a.setup (v);
        std::vector<float> l, r;
        a.render (48000, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; }, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0) a.set (e, "Trigger", 1.0);
        });
        return crossings (l, 9600, 33600) / 0.5;
    };
    struct Case { const char* quantize; double pitch, hz; };
    for (const Case& c : { Case { "Off", 0.108, 209.5 }, Case { "Semitones", 0.108, 203.6 }, Case { "Major", 0.108, 215.7 },
                           Case { "Fifths", 0.108, 215.7 }, Case { "Octaves", 0.108, 288.0 }, Case { "Off", -0.108, 99.0 },
                           Case { "Semitones", -0.108, 101.8 }, Case { "Minor Pent", -0.108, 96.1 },
                           Case { "Octaves", -0.108, 72.0 } })
    {
        Instance a;
        const double f = held (a, { { "Pitch 1", c.pitch }, { "Quantize", a.valueOf ("Quantize", c.quantize) } });
        if (std::getenv ("ANVIL_DEBUG"))
            std::printf ("debug quantize %s %+.3f: %.1f Hz (want %.1f)\n", c.quantize, c.pitch, f, c.hz);
        CHECK (std::fabs (f - c.hz) <= 2.0);
    }
    // The steps' Pitch reads as Quantize plays it; a change of Quantize asks the host to read the texts again.
    Instance a;
    char text[64] = {};
    auto pitchText = [&] () { a.params->value_to_text (a.plugin, a.id ("Pitch 1"), 0.108, text, sizeof (text)); return std::string (text); };
    CHECK (pitchText() == "+6.5 st");
    a.plugin->on_main_thread (a.plugin); // as a host does after any earlier request
    const int callbacksBefore = callbacks, textBefore = textRescans;
    a.setup ({ { "Quantize", a.valueOf ("Quantize", "Semitones") } });
    CHECK (pitchText() == "+6 st");
    CHECK (callbacks > callbacksBefore);
    a.plugin->on_main_thread (a.plugin);
    CHECK (textRescans == textBefore + 1);
    a.setup ({ { "Quantize", a.valueOf ("Quantize", "Major") } });
    CHECK (pitchText() == "+7 st");
    double back = 0;
    CHECK (a.params->text_to_value (a.plugin, a.id ("Pitch 1"), "+7 st", &back) && std::fabs (back - 7.0 / 60.0) < 1e-6);
}

#ifndef ANVIL_SP16
// Melodee's screen: the page draws, answers the wheel, Push and Minus / Plus, names K1-K3, sends what it changes to
// the host and the engine, and plays a step. Its pictures go to OUT_FOLDER/screen-*.png for a look.
// ERASE empties the step in hand on STEPS, and is the host's again on every other page.
void testPageKeys()
{
    { Instance without; CHECK (pageKeys == 0); }
    mpcHost = true;
    {
        Instance a;
        const auto* screen = static_cast<const melodee_screen_t*> (a.plugin->get_extension (a.plugin, SAMPLE_SCREEN_CLAP));
        CHECK (screen != nullptr && screen == a.plugin->get_extension (a.plugin, MELODEE_SCREEN_CLAP));
        const auto in = [&] (uint32_t kind, int value) { const melodee_screen_input_t e { kind, value, 0 }; return screen->input (a.plugin, &e); };
        std::vector<uint32_t> pixels (MELODEE_SCREEN_WIDTH * MELODEE_SCREEN_PAGE_HEIGHT, 0);
        melodee_screen_frame_t frame {};
        frame.pixels = pixels.data(), frame.redraw_all = 1;
        frame.width = frame.stride = MELODEE_SCREEN_WIDTH, frame.height = MELODEE_SCREEN_PAGE_HEIGHT;
        a.setup ({ { "Pitch 3", 0.5 }, { "Velocity 3", 0.75 }, { "Velocity 2", 0.5 } });
        CHECK (screen->draw (a.plugin, &frame) && pageKeys == SAMPLE_SCREEN_KEY_ERASE); // the page opens on STEPS
        CHECK (in (SAMPLE_SCREEN_WHEEL, 2) && in (SAMPLE_SCREEN_ERASE, 0));
        CHECK (a.value ("Pitch 3") == 0.0 && a.value ("Velocity 3") == 0.0 && a.value ("Velocity 2") == 0.5);
        CHECK (! in (SAMPLE_SCREEN_MUTE, 0));
        CHECK (in (SAMPLE_SCREEN_STEP, 1) && pageKeys == 0 && ! in (SAMPLE_SCREEN_ERASE, 0));
        CHECK (in (SAMPLE_SCREEN_STEP, -1) && pageKeys == SAMPLE_SCREEN_KEY_ERASE);
    }
    mpcHost = false, pageKeys = 0;
}

void testScreen (const std::string& folder)
{
    Instance a;
    const auto* screen = static_cast<const melodee_screen_t*> (a.plugin->get_extension (a.plugin, MELODEE_SCREEN_CLAP));
    CHECK (screen != nullptr);
    if (screen == nullptr)
        return;
    std::vector<uint32_t> pixels (MELODEE_SCREEN_WIDTH * MELODEE_SCREEN_PAGE_HEIGHT, 0);
    melodee_screen_frame_t frame {};
    frame.pixels = pixels.data();
    frame.width = MELODEE_SCREEN_WIDTH, frame.height = MELODEE_SCREEN_PAGE_HEIGHT, frame.stride = MELODEE_SCREEN_WIDTH;
    frame.area = MELODEE_SCREEN_PAGE;
    frame.colour = 0x00ff8a3du;
    for (int k = 0; k < 3; ++k)
        frame.pots[k] = -1, frame.pots_live[k] = 1;
    uint64_t now = 1000;
    auto paint = [&] (bool whole = false) { frame.redraw_all = whole ? 1u : 0u, frame.time_ms = now; return screen->draw (a.plugin, &frame); };
    auto shot = [&] (const char* name) { paint (true); CHECK (writePng ((folder + "/screen-" + name + ".png").c_str(), pixels.data(), 320, 218, 320, 2)); };
    auto in = [&] (uint32_t kind, int value, bool shift = false) { melodee_screen_input_t e { kind, value, shift ? 1u : 0u }; return screen->input (a.plugin, &e); };
    auto knobs = [&] () { std::vector<uint32_t> ids (3); screen->controls (a.plugin, ids.data()); return ids; };
    auto play = [&] (uint32_t frames, bool playing, double fromBeats, OutEvents* out = nullptr) {
        std::vector<float> l, r;
        a.render (frames, 128, l, r, [&] (uint64_t at) { return playing ? playingFrom (fromBeats, 120.0, 48000.0, at) : Transport { false, 120.0, 0.0 }; }, {}, out);
        now += frames * 1000 / 48000;
        return l;
    };

    // The wire torus schedules its next pose even before the first audio block.
    int before = paints;
    CHECK (paint (true));
    CHECK (paints > before);
    CHECK (! paint());
    now += 800;
    CHECK (paint());
    now += 2600;
    before = paints;
    CHECK (paint());
    CHECK (paints > before);
    CHECK (! paint());
    // Stopped and left alone for 4 s, the page rests: it asks for no next paint (battery). Opened again, it animates.
    now += 4600;
    before = paints;
    paint();
    CHECK (paints == before);
    paint (true);
    CHECK (paints > before);
    // A value moved from outside the page (a pot, automation, a preset) asks for a paint, which shows it.
    before = paints;
    a.setup ({ { "Cutoff", 0.3 } });
    CHECK (paints > before);
    CHECK (paint());
    before = paints;
    CHECK (a.loadPreset ("fm-perc"));
    CHECK (paints > before);
    before = paints;
    CHECK (a.loadDefaults()); // a state loaded asks for one too, and puts back the defaults the rest is written for
    CHECK (paints > before);
    // STEPS: K1-K3 are step 1's Pitch and Velocity and the Cutoff; the wheel picks step 3.
    CHECK ((knobs() == std::vector<clap_id> { a.id ("Pitch 1"), a.id ("Velocity 1"), a.id ("Cutoff") }));
    CHECK (in (MELODEE_SCREEN_WHEEL, 2));
    CHECK ((knobs() == std::vector<clap_id> { a.id ("Pitch 3"), a.id ("Velocity 3"), a.id ("Cutoff") }));
    // Push plays step 3 (stopped, nothing else would sound), and asks the host to run the plug-in. A press's age
    // counts frames rendered, never wall time: a host asleep between the press and its next block rendered none,
    // so the press still plays once at that block however long it slept — and no paint retires it, so whether the
    // page stayed open, or closed at once with no paint between press and wake, cannot change what sounds.
    auto quiet = play (4800, false, 0.0);
    CHECK (std::all_of (quiet.begin(), quiet.end(), [] (float v) { return v == 0.0f; }));
    const int processBefore = processRequests;
    CHECK (in (MELODEE_SCREEN_PUSH, 0));
    CHECK (processRequests > processBefore);
    std::this_thread::sleep_for (std::chrono::milliseconds (600));
    paint(); // the page paints on while the plug-in sleeps: a paint used to retire the waiting press; it must not
    auto hit = play (4800, false, 0.0);
    CHECK (std::any_of (hit.begin(), hit.end(), [] (float v) { return std::fabs (v) > 1e-3f; }));
    play (48000, false, 0.0); // the hit rings out
    CHECK (in (MELODEE_SCREEN_PUSH, 0));
    std::this_thread::sleep_for (std::chrono::milliseconds (600)); // press, page closed (no paint), then the wake:
    hit = play (4800, false, 0.0);                                  // the same sound as with the page open
    CHECK (std::any_of (hit.begin(), hit.end(), [] (float v) { return std::fabs (v) > 1e-3f; }));
    play (48000, false, 0.0);
    // A press queued across a deactivation is gone: the frame count restarts at activate, and no press of the
    // old count fires on the new one.
    CHECK (in (MELODEE_SCREEN_PUSH, 0));
    a.plugin->deactivate (a.plugin);
    CHECK (a.plugin->activate (a.plugin, 48000.0, 1, 4096));
    quiet = play (4800, false, 0.0);
    CHECK (std::all_of (quiet.begin(), quiet.end(), [] (float v) { return v == 0.0f; }));
    CHECK (in (MELODEE_SCREEN_PUSH, 0));
    hit = play (4800, false, 0.0);
    CHECK (std::any_of (hit.begin(), hit.end(), [] (float v) { return std::fabs (v) > 1e-3f; }));
    // Playing: the page asks to be painted as the steps go by, and lights the step playing.
    a.setup ({ { "Pitch 2", 0.3 }, { "Pitch 4", -0.25 }, { "Pitch 6", 0.15 }, { "Velocity 3", 0.4 }, { "Quantize", a.valueOf ("Quantize", "Minor") },
               { "Length", 7 } });
    const int paintsBefore = paints;
    play (48000 + 6000, true, 0.0);
    CHECK (paints > paintsBefore + 4);
    frame.playing = 1;
    const int paintsAsked = paints;
    CHECK (paint());
    CHECK (paints > paintsAsked); // the page schedules its next pose
    shot ("steps");
    // VCO: Plus moves to the next group; K1-K3 follow the cursor; Push edits, the wheel changes 1-2 FM Amt, the
    // host hears it after the next block, the engine plays it.
    CHECK (in (MELODEE_SCREEN_STEP, 1));
    CHECK ((knobs() == std::vector<uint32_t> { a.id ("VCO Decay"), a.id ("1-2 FM Amt"), a.id ("VCO EG > FM 1-2 Amt") }));
    CHECK (in (MELODEE_SCREEN_WHEEL, 1));
    CHECK (in (MELODEE_SCREEN_PUSH, 0));
    const int flushesBefore = flushes, rescansBefore = rescans;
    CHECK (in (MELODEE_SCREEN_WHEEL, 16));
    CHECK (flushes > flushesBefore);
    CHECK (rescans > rescansBefore); // the host reads the value again at once, run or not
    CHECK (std::fabs (a.value ("1-2 FM Amt") - 16.0 / 128.0) < 1e-6);
    OutEvents told;
    play (128, true, 2.25, &told);
    CHECK (std::any_of (told.values.begin(), told.values.end(), [&] (auto& v) { return v.first == a.id ("1-2 FM Amt") && std::fabs (v.second - 0.125) < 1e-6; }));
    frame.pots[1] = 90, frame.pots_live[1] = 0; // K2 has yet to meet its value: the card shows where to move it
    shot ("vco-editing");
    frame.pots[1] = -1, frame.pots_live[1] = 1;
    CHECK (in (MELODEE_SCREEN_PUSH, 0)); // leave editing
    // VCF, then SEQ: Trigger is a button (no pot); Push on it plays the step the sequence is on.
    CHECK (in (MELODEE_SCREEN_STEP, 1) && in (MELODEE_SCREEN_STEP, 1));
    shot ("vcf");
    for (int i = 0; i < 4; ++i)
        in (MELODEE_SCREEN_STEP, 1);
    CHECK (! in (MELODEE_SCREEN_STEP, 1)); // the last group
    CHECK (in (MELODEE_SCREEN_WHEEL, 9));
    CHECK ((knobs() == std::vector<uint32_t> { MELODEE_SCREEN_NO_CONTROL, MELODEE_SCREEN_NO_CONTROL, MELODEE_SCREEN_NO_CONTROL })); // Trigger, Advance: buttons
    shot ("seq");
    a.setup ({ { "VCA Decay", 1.0 } });
    play (24000, false, 0.0);
    CHECK (in (MELODEE_SCREEN_PUSH, 0));
    hit = play (4800, false, 0.0);
    CHECK (std::any_of (hit.begin(), hit.end(), [] (float v) { return std::fabs (v) > 1e-3f; }));
    // Editing a choice: Quantize, a step a detent; Shift shows the controls.
    CHECK (in (MELODEE_SCREEN_WHEEL, -3));
    CHECK ((knobs()[0] == a.id ("Quantize")));
    in (MELODEE_SCREEN_PUSH, 0);
    in (MELODEE_SCREEN_WHEEL, -1); // Minor (set above) to Major
    CHECK (a.value ("Quantize") == a.valueOf ("Quantize", "Major"));
    in (MELODEE_SCREEN_PUSH, 0);
    frame.shift = 1;
    shot ("shift");
    frame.shift = 0;
}
#else
// The MPC's page is not in the SP-16 build: it is offered under neither of its names, and the host's half of it is
// never called.
void testScreen (const std::string&)
{
    Instance a;
    for (const char* id : { MELODEE_SCREEN_CLAP, "sample.screen/1" })
        CHECK (a.plugin->get_extension (a.plugin, id) == nullptr);
    a.setup ({ { "Cutoff", 0.3 } });
    CHECK (a.loadPreset ("hypnotik") && paints == 0);
}
#endif

// 0.6: the pads (0.7: step pads read as pad slot and bank, padOf). With Run on (the switch, the transport playing or not) a note plays the step
// its key names (36-43 steps 1-8, 44-51 steps 1-8 again ...) as the sequencer plays that step, without moving the
// sequence; with Run off, Notes: Pitch (the default) plays the voice at the key's pitch, Notes: Steps the steps.
namespace
{
// A pitched voice to tell the steps by: VCO 1's triangle alone at 144 Hz through an open filter, a 10 s VCA decay, each
// step its own Pitch and Velocity (unquantized, steps 1-8 are 144, 203.6, 288, 101.8, 171.2, 242.2, 72, 342.4 Hz).
const double padPitch[8] = { 0.0, 0.1, 0.2, -0.1, 0.05, 0.15, -0.2, 0.25 };
const double padVelocity[8] = { 1.0, 0.6, 0.8, 0.7, 0.9, 0.5, 0.75, 0.65 };
double padHz (int s) { return 144.0 * std::exp2 (padPitch[s] * 5.0); }
using Values = std::vector<std::pair<std::string, double>>;
Values padPatch (Instance& a, const Values& extra = {})
{
    Values v { { "VCO 1 Level", 1.0 }, { "VCO 2 Level", 0.0 }, { "Noise Level", 0.0 }, { "VCO 1 Wave", 1.0 }, { "VCO 2 Wave", 1.0 },
               { "VCO 1 EG Amt", 0.0 }, { "VCO 2 EG Amt", 0.0 }, { "1-2 FM Amt", 0.0 }, { "VCO EG > FM 1-2 Amt", 0.0 }, { "Cutoff", 1.0 },
               { "Resonance", 0.0 }, { "VCF EG Amt", 0.0 }, { "VCA EG", a.valueOf ("VCA EG", "Fast") }, { "VCA Decay", 1.0 },
               { "Volume", 0.5 }, { "VCO 1 Freq", 0.5 }, { "VCO 2 Freq", 0.5 } };
    for (int s = 0; s < 8; ++s)
        v.push_back ({ "Pitch " + std::to_string (s + 1), padPitch[s] }), v.push_back ({ "Velocity " + std::to_string (s + 1), padVelocity[s] });
    v.insert (v.end(), extra.begin(), extra.end());
    return v;
}
// The routes a step's pitch and velocity take, Quantize, and Chance 0 (the sequence itself would sound no step).
Values padRoutes (Instance& a)
{
    return { { "Cutoff", 0.55 }, { "Pitch > Cutoff", 0.5 }, { "Vel > Cutoff", 0.4 }, { "VCF EG Amt", 0.2 }, { "VCF EG > VCO 2", 0.3 },
             { "VCO 2 Level", 0.5 }, { "Quantize", a.valueOf ("Quantize", "Minor") }, { "Chance", 0.0 } };
}
Values operator+ (Values a, const Values& b) { a.insert (a.end(), b.begin(), b.end()); return a; }

// Events at absolute frames, each sent in the block that holds its frame (in list order on one frame).
using Act = std::function<void (Instance&, Events&, uint32_t)>;
using Timeline = std::vector<std::pair<uint64_t, Act>>;
Act noteOn (int key, double velocity) { return [=] (Instance&, Events& e, uint32_t t) { e.note (t, CLAP_EVENT_NOTE_ON, (int16_t) key, velocity); }; }
Act noteOff (int key) { return [=] (Instance&, Events& e, uint32_t t) { e.note (t, CLAP_EVENT_NOTE_OFF, (int16_t) key, 0.0); }; }
Act value (const char* name, double v) { return [=] (Instance& a, Events& e, uint32_t t) { e.param (t, a.id (name), v); }; }
Act midi (uint8_t status, uint8_t a1, uint8_t a2) { return [=] (Instance&, Events& e, uint32_t t) { e.midi (t, status, a1, a2); }; }
// hdslaveOS's silence: CC 120 and 123 at 0 on every channel, and the chokes its CLAP instance makes of them.
Act storm (int key)
{
    return [=] (Instance&, Events& e, uint32_t t) {
        for (uint8_t ch = 0; ch < 16; ++ch)
            e.midi (t, (uint8_t) (0xb0 | ch), 120, 0), e.midi (t, (uint8_t) (0xb0 | ch), 123, 0);
        e.note (t, CLAP_EVENT_NOTE_CHOKE, (int16_t) key, 0.0);
        e.note (t, CLAP_EVENT_NOTE_OFF, (int16_t) key, 0.0);
    };
}
// The sequencer playing step `s` itself: Advance s times from step 1 (on frames 0, 1 ...), then Trigger at `frame`.
Timeline stepByPanel (int s, uint64_t frame)
{
    Timeline t;
    for (int k = 0; k < s; ++k)
        t.push_back ({ (uint64_t) k, value ("Advance", 1.0) });
    t.push_back ({ frame, value ("Trigger", 1.0) });
    return t;
}
std::vector<float> run (Instance& a, uint32_t frames, bool playing, const Timeline& events, uint32_t block = 128, double bpm = 120.0)
{
    std::vector<float> l, r;
    a.render (frames, block, l, r, [=] (uint64_t at) { return playing ? playingFrom (0.0, bpm, 48000.0, at) : Transport { false, bpm, 0.0 }; },
              [&] (uint64_t at, uint32_t n, Events& e) {
                  for (auto& [when, act] : events)
                      if (when >= at && when < at + n)
                          act (a, e, (uint32_t) (when - at));
              });
    CHECK (l == r);
    return l;
}
// The frequency heard in [from, from + length) (0.4 s unless told).
double hzAt (const std::vector<float>& l, size_t from, size_t length = 19200) { return crossings (l, from, from + length) / (length / 48000.0); }
bool near (double hz, double want) { return std::fabs (hz - want) <= std::max (4.0, want * 0.02); }
float loudest (const std::vector<float>& x) { float m = 0.0f; for (float v : x) m = std::max (m, std::fabs (v)); return m; }
} // namespace

#ifdef ANVIL_SP16
void testOutputBoost()
{
    Instance a;
    CHECK (a.value ("Output Boost") == 0.0);
    const auto clean = saveState (a);
    a.setup ({{"Output Boost", 7.5}});
    const auto saved = saveState (a);
    CHECK (saved.size () == clean.size () + 8);
    CHECK (loadState (a, clean) && a.value ("Output Boost") == 0.0);
    CHECK (loadState (a, saved) && a.value ("Output Boost") == 7.5);
    CHECK (a.loadPreset ("hypnotik") && a.value ("Output Boost") == 0.0);

    // A quiet hit gets the requested gain. A loud one bends into the original soft ceiling.
    auto peak = [] (double level, double db) {
        Instance hit;
        hit.setup (padPatch (hit, {{"Volume", level}, {"Output Boost", db}}));
        return loudest (run (hit, 8192, false, {{128, noteOn (36, 1.0)}}, 64));
    };
    const float quiet = peak (0.1, 0.0);
    CHECK (quiet > 0.f && std::abs (peak (0.1, 6.0) / quiet - 1.99526f) < 0.002f);
    CHECK (std::abs (peak (0.1, 12.0) / quiet - 3.98107f) < 0.005f);
    CHECK (peak (0.0, 12.0) == 0.f);
    const float hot = peak (1.0, 12.0);
    CHECK (hot > 0.95f && hot <= 0.980001f);
    const Timeline sweep {{0, noteOn (36, 1.0)}, {513, value ("Output Boost", 12.0)}, {3521, value ("Output Boost", 0.0)}};
    std::vector<float> reference;
    for (uint32_t block : {64u, 1u, 37u, 128u, 4096u})
    {
        Instance voice;
        voice.setup (padPatch (voice));
        const auto output = run (voice, 8192, false, sweep, block);
        CHECK (loudest (output) <= 0.980001f);
        if (reference.empty ()) reference = output;
        else CHECK (output == reference);
    }
}
#endif

void testPads()
{
    // The choice's names: Notes is Pitch (the default) or Steps; its old name Trigger still reads as Pitch.
    {
        Instance a;
        char text[64] = {};
        CHECK (a.params->value_to_text (a.plugin, a.id ("Notes"), 0.0, text, sizeof (text)) && std::string (text) == "Pitch");
        CHECK (a.params->value_to_text (a.plugin, a.id ("Notes"), 1.0, text, sizeof (text)) && std::string (text) == "Steps");
        CHECK (a.value ("Notes") == 0.0 && a.value ("Run") == 1.0);
        double v = -1.0;
        CHECK (a.params->text_to_value (a.plugin, a.id ("Notes"), "Trigger", &v) && v == 0.0);
        CHECK (a.valueOf ("Notes", "Pitch") == 0.0 && a.valueOf ("Notes", "Steps") == 1.0);
    }
    // Run on, the transport stopped: each of notes 36 to 51 (pads 1 to 16) plays the step it names (pads 9-16 are
    // steps 1-8 again), as the panel's Trigger plays it on that step: to the bit, its quantized pitch, its velocity,
    // the routes, though Chance 0 would never sound it. Notes: Pitch or Steps, the same. A softer pad, softer.
    for (double notes : { 0.0, 1.0 })
        for (int key = 36; key <= 51; ++key)
        {
            const int s = (key - 36) % 8;
            Instance pad, panel;
            pad.setup (padPatch (pad, padRoutes (pad) + Values { { "Notes", notes } }));
            panel.setup (padPatch (panel, padRoutes (panel) + Values { { "Notes", notes } }));
            const auto got = run (pad, 24000, false, { { 1280, noteOn (key, 1.0) } });
            const auto want = run (panel, 24000, false, stepByPanel (s, 1280));
            CHECK (loudest (want) > 0.05f && got == want);
        }
    {
        Instance pad, panel;
        pad.setup (padPatch (pad, padRoutes (pad)));
        panel.setup (padPatch (panel, padRoutes (panel) + Values { { "Velocity 6", padVelocity[5] * 0.5 } }));
        CHECK (run (pad, 24000, false, { { 1280, noteOn (41, 0.5) } }) == run (panel, 24000, false, stepByPanel (5, 1280)));
    }
    // The pitch heard, Quantize Off: each pad its step's. The sequence did not move: Trigger then plays step 1, at its
    // own pitch (a previewed pitch holds only till a step replaces it), and Advance step 2.
    {
        Instance a;
        a.setup (padPatch (a));
        const auto l = run (a, 48000 * 6, false, { { 0, noteOn (39, 1.0) }, { 24000, noteOn (42, 1.0) }, { 48000, noteOn (50, 1.0) },
                                                    { 72000, noteOn (43, 0.8) }, { 96000, value ("Trigger", 1.0) }, { 120000, noteOn (37, 1.0) },
                                                    { 144000, value ("Advance", 1.0) }, { 168000, value ("Trigger", 1.0) } });
        const int expect[] = { 3, 6, 6, 7, 0, 1, -1, 1 };
        for (int i = 0; i < 8; ++i)
            if (expect[i] >= 0)
            {
                const double hz = hzAt (l, (size_t) i * 24000 + 1000);
                if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug pad %d: %.1f Hz (step %d: %.1f)\n", i, hz, expect[i] + 1, padHz (expect[i]));
                CHECK (near (hz, padHz (expect[i])));
            }
    }
    // While the host plays (1/4 steps: 24,000 frames): a pad between two steps plays its step at once; the sequence goes
    // on as it would have (step 2 next, then 3), each at its own pitch.
    {
        Instance a, b;
        a.setup (padPatch (a, { { "Clock Div", a.valueOf ("Clock Div", "1/4") } }));
        b.setup (padPatch (b, { { "Clock Div", b.valueOf ("Clock Div", "1/4") } }));
        const auto with = run (a, 72000, true, { { 5888, noteOn (39, 1.0) } }); // pad 4, in step 1 (a block's first frame)
        const auto without = run (b, 72000, true, {});
        CHECK (near (hzAt (without, 7000, 14400), padHz (0)) && near (hzAt (with, 7000, 14400), padHz (3)));
        CHECK (near (hzAt (with, 25000), padHz (1)) && near (hzAt (with, 49000), padHz (2)));
        CHECK (near (hzAt (with, 25000), hzAt (without, 25000)) && near (hzAt (with, 49000), hzAt (without, 49000)));
    }
    // A pad on Play's frame (all of a block's MIDI comes on its first frame): the louder of the pad's step and step 1
    // plays, whole; on a tie the later, the sequence's. Softer or tied, it is as if no pad was hit, to the bit; louder,
    // its step sounds on the downbeat and the sequence goes on with step 2.
    for (double fourth : { 0.3, 1.0 })
    {
        Instance a, b;
        a.setup (padPatch (a, { { "Clock Div", a.valueOf ("Clock Div", "1/4") }, { "Velocity 4", fourth } }));
        b.setup (padPatch (b, { { "Clock Div", b.valueOf ("Clock Div", "1/4") }, { "Velocity 4", fourth } }));
        CHECK (run (a, 48000, true, { { 0, noteOn (39, 1.0) } }) == run (b, 48000, true, {}));
    }
    {
        Instance a;
        a.setup (padPatch (a, { { "Clock Div", a.valueOf ("Clock Div", "1/4") }, { "Velocity 1", 0.5 }, { "Velocity 4", 1.0 } }));
        const auto l = run (a, 72000, true, { { 0, noteOn (39, 1.0) } });
        CHECK (near (hzAt (l, 1000), padHz (3)) && near (hzAt (l, 25000), padHz (1)) && near (hzAt (l, 49000), padHz (2)));
    }
    // Two pads on one frame: the louder step plays, whole, whichever the host sends first; on a tie the later.
    for (bool tie : { false, true })
        for (bool fiveFirst : { false, true })
        {
            Instance pad, panel;
            const Values v { { "Velocity 2", tie ? 0.8 : padVelocity[1] }, { "Velocity 5", tie ? 0.8 : padVelocity[4] } };
            pad.setup (padPatch (pad, padRoutes (pad) + v));
            panel.setup (padPatch (panel, padRoutes (panel) + v));
            const int later = fiveFirst ? 1 : 4, wins = tie ? later : 4;
            const auto got = run (pad, 24000, false, { { 1280, noteOn (fiveFirst ? 40 : 37, 1.0) }, { 1280, noteOn (fiveFirst ? 37 : 40, 1.0) } });
            CHECK (got == run (panel, 24000, false, stepByPanel (wins, 1280)));
        }
    // A re-pressed pad, as hdslaveOS sends it: on, on, off. On one frame: one hit. Pressed again later: it plays again;
    // the note-off changes nothing.
    {
        Instance pad, panel;
        pad.setup (padPatch (pad));
        panel.setup (padPatch (panel));
        CHECK (run (pad, 24000, false, { { 1280, noteOn (38, 1.0) }, { 1280, noteOn (38, 1.0) }, { 1280, noteOff (38) } })
               == run (panel, 24000, false, stepByPanel (2, 1280)));
        Instance a, b;
        a.setup (clickPatch (a));
        b.setup (clickPatch (b));
        const auto offs = run (a, 48000, false, { { 1280, noteOn (38, 1.0) }, { 12800, noteOn (38, 1.0) }, { 25600, noteOff (38) } });
        const auto none = run (b, 48000, false, { { 1280, noteOn (38, 1.0) }, { 12800, noteOn (38, 1.0) } });
        const auto hits = onsets (offs);
        CHECK (offs == none && hits.size() == 2 && hits[0] >= 1280 && hits[0] < 1280 + 48 && hits[1] >= 12800 && hits[1] < 12800 + 48);
    }
    // MIDI's own note-on (a host with the MIDI dialect) plays the same; velocity 0 is a note-off, and a note-off stops
    // nothing (a hit rings out). A storm with nothing sounding plays nothing and moves no value.
    {
        Instance a, b, c;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        c.setup (padPatch (c));
        const auto clapNote = run (a, 48000, false, { { 1280, noteOn (38, 1.0) } });
        const auto midiNote = run (b, 48000, false, { { 1280, midi (0x90, 38, 127) }, { 12800, midi (0x90, 40, 0) },
                                                      { 25600, noteOff (38) } });
        CHECK (midiNote == clapNote);
        double values = 0.0;
        for (auto& [name, id] : c.ids)
            values += c.value (name);
        const auto quiet = run (c, 12800, false, { { 0, storm (38) }, { 128, midi (0x90, 38, 0) } });
        double after = 0.0;
        for (auto& [name, id] : c.ids)
            after += c.value (name);
        CHECK (loudest (quiet) == 0.0f && after == values);
    }
    // Run off, Notes: Pitch (the default): chromatic. Pad 1's key (36) plays the Freq knobs as they are; each key a
    // semitone, not snapped by Quantize (Major here: 37 would snap to 36 or 38).
    // The pad banks change none of it (0.7): bank B's pad 1 (key 52) plays 16 semitones above pad 1, C's (68) 32, D's
    // (84) 48, every key its own pitch as before 0.7.
    for (auto [key, hz] : { std::pair<int, double> { 36, 144.0 }, { 48, 288.0 }, { 60, 576.0 }, { 37, 152.6 }, { 72, 1152.0 }, { 24, 72.0 },
                            { 52, 144.0 * std::exp2 (16.0 / 12.0) }, { 68, 144.0 * std::exp2 (32.0 / 12.0) }, { 84, 144.0 * std::exp2 (4.0) } })
    {
        Instance a;
        a.setup (padPatch (a, { { "Run", 0.0 }, { "Quantize", a.valueOf ( "Quantize", "Major") } }));
        const double got = hzAt (run (a, 24000, false, { { 0, noteOn (key, 1.0) } }), 2000);
        if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug key %d: %.1f Hz (want %.1f)\n", key, got, hz);
        CHECK (near (got, hz));
    }
    // ...and the pitch stays within a step's (-5 octaves: key 96 is as far up as a Pitch knob goes; higher keys play
    // as 96, to the bit).
    {
        Instance a, b, c;
        a.setup (padPatch (a, { { "Run", 0.0 } }));
        b.setup (padPatch (b, { { "Run", 0.0 } }));
        c.setup (padPatch (c, { { "Run", 0.0 } }));
        CHECK (near (hzAt (run (a, 24000, false, { { 0, noteOn (96, 1.0) } }), 2000), 4608.0));
        CHECK (run (b, 24000, false, { { 0, noteOn (110, 1.0) } }) == run (c, 24000, false, { { 0, noteOn (96, 1.0) } }));
    }
    // ...the key as a step of its own: the same, to the bit, as Trigger on a step whose Pitch is the key's distance
    // from pad 1's key (36) and whose Velocity is the note's (Quantize Off there), through every route.
    for (auto [key, velocity] : { std::pair<int, double> { 72, 1.0 }, { 48, 0.5 }, { 37, 0.8 }, { 52, 0.9 }, { 84, 1.0 } })
    {
        Instance pad, panel;
        const Values routes { { "Run", 0.0 }, { "Seq Pitch Mod", pad.valueOf ("Seq Pitch Mod", "VCO 2") }, { "VCO 1 Level", 0.5 } };
        pad.setup (padPatch (pad, padRoutes (pad) + routes + Values { { "Quantize", pad.valueOf ("Quantize", "Major") } }));
        panel.setup (padPatch (panel, padRoutes (panel) + routes
                                     + Values { { "Quantize", 0.0 }, { "Pitch 1", (key - 36) / 60.0 }, { "Velocity 1", velocity } }));
        const auto got = run (pad, 24000, false, { { 1280, noteOn (key, velocity) } });
        CHECK (loudest (got) > 0.05f && got == run (panel, 24000, false, stepByPanel (0, 1280)));
    }
    // ...and the sequence stays where it is: Trigger plays step 1, at its pitch; Advance while a key rings moves the
    // pitch to step 2's (quantized again: Major makes its 6 semitones 7).
    {
        Instance a;
        a.setup (padPatch (a, { { "Run", 0.0 } }));
        const auto l = run (a, 72000, false, { { 0, noteOn (72, 1.0) }, { 24000, value ("Trigger", 1.0) } });
        CHECK (near (hzAt (l, 2000), 1152.0) && near (hzAt (l, 26000), padHz (0)));
        Instance b;
        b.setup (padPatch (b, { { "Run", 0.0 }, { "Quantize", b.valueOf ("Quantize", "Major") } }));
        const auto m = run (b, 48000, false, { { 0, noteOn (48, 1.0) }, { 24000, value ("Advance", 1.0) } });
        CHECK (near (hzAt (m, 2000), 288.0) && near (hzAt (m, 26000), 144.0 * std::exp2 (7.0 / 12.0)));
    }
    // Run off, Notes: Steps: the pads play the steps, as before 0.6 (Pad Kit's way: its eight drums on the pads alone).
    {
        Instance pad, panel;
        pad.setup (padPatch (pad, { { "Run", 0.0 }, { "Notes", 1.0 } }));
        panel.setup (padPatch (panel, { { "Run", 0.0 }, { "Notes", 1.0 } }));
        CHECK (run (pad, 24000, false, { { 1280, noteOn (46, 1.0) } }) == run (panel, 24000, false, stepByPanel (2, 1280)));
        Instance kit, kitPanel;
        CHECK (loadRetired (kit, "pad-kit") && loadRetired (kitPanel, "pad-kit")); // retired in 0.10.0: its released values
        kit.setup ({ { "Run", 0.0 } });
        kitPanel.setup ({ { "Run", 0.0 } });
        const auto drum = run (kit, 24000, false, { { 1280, noteOn (41, 1.0) } });
        CHECK (loudest (drum) > 0.05f && drum == run (kitPanel, 24000, false, stepByPanel (5, 1280)));
    }
    // Two keys on one frame with Run off: the louder plays, whole; on a tie the later.
    for (bool tie : { false, true })
        for (bool highFirst : { false, true })
        {
            Instance pad, alone;
            pad.setup (padPatch (pad, { { "Run", 0.0 } }));
            alone.setup (padPatch (alone, { { "Run", 0.0 } }));
            const double soft = tie ? 1.0 : 0.5;
            const auto got = run (pad, 24000, false, { { 1280, highFirst ? noteOn (72, 1.0) : noteOn (48, soft) },
                                                       { 1280, highFirst ? noteOn (48, soft) : noteOn (72, 1.0) } });
            const int wins = tie ? (highFirst ? 48 : 72) : 72;
            CHECK (got == run (alone, 24000, false, { { 1280, noteOn (wins, wins == 72 ? 1.0 : soft) } }));
        }
    // 0.7, the pad banks (hdslaveOS's - / + on a track with Anvil's drum map move them, 16 keys a bank): Run on, a pad
    // of any bank plays its bank-A pad's step, an octave up a bank (B 52-67, C 68-83, D 84-99: +1 to +3, keys above D
    // as D; below A an octave down a bank, at most two), after Quantize, never another step and never silence. Keys 52,
    // 68 and 84 play step 1 as key 36 does; key 60 (bank B's pad 9) step 1 too; key 20 (the bank below A's pad 1) step 1
    // an octave down.
    for (bool quantized : { false, true })
        for (auto [key, step, octaves] : { std::tuple<int, int, int> { 52, 0, 1 }, { 68, 0, 2 }, { 84, 0, 3 }, { 60, 0, 1 }, { 20, 0, -1 },
                                           { 54, 2, 1 }, { 67, 7, 1 }, { 100, 0, 3 }, { 92, 0, 3 }, { 4, 0, -2 } })
        {
            Instance a, b;
            const Values q { { "Quantize", quantized ? a.valueOf ("Quantize", "Octaves") : 0.0 } };
            a.setup (padPatch (a, q));
            b.setup (padPatch (b, q));
            const auto banked = run (a, 24000, false, { { 0, noteOn (key, 1.0) } });
            const auto bankA = run (b, 24000, false, { { 0, noteOn (36 + step, 1.0) } });
            const double want = (quantized ? 144.0 * std::exp2 (std::round (padPitch[step] * 5.0)) : padHz (step)) * std::exp2 (octaves);
            if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug bank key %d: %.1f Hz (want %.1f)\n", key, hzAt (banked, 2000), want);
            CHECK (loudest (banked) > 0.05f && near (hzAt (banked, 2000), want));
            CHECK (near (hzAt (bankA, 2000) * std::exp2 (octaves), hzAt (banked, 2000)));
            // the same hit otherwise: the same velocity's level
            CHECK (std::fabs (loudest (banked) - loudest (bankA)) < 0.02f * loudest (bankA));
        }
    // ...to the bit: a key past the banks is the last bank's pad (100 as D's 84, 127, slot 11 of bank 5, as 95; 3 as
    // 19); and bank D's pads with Notes: Steps and Run off the same as with Run on.
    for (auto [key, as] : { std::pair<int, int> { 100, 84 }, { 127, 95 }, { 3, 19 } })
    {
        Instance a, b;
        a.setup (padPatch (a, padRoutes (a)));
        b.setup (padPatch (b, padRoutes (b)));
        const auto got = run (a, 24000, false, { { 1280, noteOn (key, 1.0) } });
        CHECK (loudest (got) > 0.05f && got == run (b, 24000, false, { { 1280, noteOn (as, 1.0) } }));
    }
    {
        Instance a, b;
        a.setup (padPatch (a, padRoutes (a)));
        b.setup (padPatch (b, padRoutes (b) + Values { { "Run", 0.0 }, { "Notes", 1.0 } }));
        CHECK (run (a, 24000, false, { { 1280, noteOn (90, 0.8) } }) == run (b, 24000, false, { { 1280, noteOn (90, 0.8) } }));
    }
    // ...the bank's octave ends with the hit: Trigger after a bank-B pad plays step 1 at its own pitch, and Advance moves
    // the held pitch to step 2's own.
    {
        Instance a;
        a.setup (padPatch (a));
        const auto l = run (a, 72000, false, { { 0, noteOn (52, 1.0) }, { 24000, value ("Trigger", 1.0) }, { 48000, noteOn (68, 1.0) },
                                                { 50000, value ("Advance", 1.0) } });
        CHECK (near (hzAt (l, 2000), padHz (0) * 2.0) && near (hzAt (l, 26000), padHz (0)) && near (hzAt (l, 52000), padHz (1)));
    }
    // Pad Kit (its drums on the pads with Run off, Notes: Steps): bank B's pad 6 is the same drum, an octave up.
    {
        Instance kit, kitA;
        CHECK (loadRetired (kit, "pad-kit") && loadRetired (kitA, "pad-kit"));
        kit.setup ({ { "Run", 0.0 } });
        kitA.setup ({ { "Run", 0.0 } });
        CHECK (loudest (run (kit, 24000, false, { { 1280, noteOn (57, 1.0) } })) > 0.05f);
        CHECK (run (kit, 24000, false, { { 1280, noteOn (57, 1.0) } }) != run (kitA, 24000, false, { { 1280, noteOn (41, 1.0) } }));
    }
    // The page's Push plays the step picked, whatever Run and Notes are (it is no note).
    {
        Instance a, panel;
        a.setup (padPatch (a, { { "Run", 0.0 } }));
        panel.setup (padPatch (panel, { { "Run", 0.0 } }));
#ifndef ANVIL_SP16
        const auto* screen = static_cast<const melodee_screen_t*> (a.plugin->get_extension (a.plugin, MELODEE_SCREEN_CLAP));
#else
        const auto* screen = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
#endif
        CHECK (screen != nullptr);
        if (screen != nullptr)
        {
#ifndef ANVIL_SP16
            melodee_screen_input_t wheel { MELODEE_SCREEN_WHEEL, 2, 0 }, push { MELODEE_SCREEN_PUSH, 0, 0 };
            CHECK (screen->input (a.plugin, &wheel) && screen->input (a.plugin, &push));
#else
            CHECK (screen->selector_turn (a.plugin, 2) && screen->selector_push (a.plugin));
#endif
            const auto got = run (a, 24000, false, {});
            CHECK (loudest (got) > 0.05f && got == run (panel, 24000, false, { { 0, value ("Advance", 1.0) }, { 0, value ("Advance", 1.0) }, { 0, value ("Trigger", 1.0) } }));
        }
    }
    // The same output in blocks of 128, 37, 1 and 4096 frames, to the bit: pads between and on steps, two on one frame,
    // on/on/off, MIDI pads, a silence storm, Run switched off (keys), Notes: Steps, Run on again.
    {
        const Timeline busy { { 3000, noteOn (38, 0.9) }, { 13000, noteOn (37, 1.0) }, { 13000, noteOn (44, 0.7) }, { 20000, noteOn (40, 1.0) },
                              { 20000, noteOn (40, 1.0) }, { 24000, value ("Cutoff", 0.5) }, { 24000, noteOn (39, 1.0) }, { 26000, noteOff (40) }, { 30001, midi (0x90, 41, 100) }, { 36000, storm (41) },
                              { 42000, noteOn (51, 1.0) }, { 48000, value ("Run", 0.0) }, { 48000, noteOn (72, 1.0) }, { 50017, noteOn (49, 0.4) },
                              { 50017, noteOn (61, 0.8) }, { 60000, value ("Notes", 1.0) }, { 60005, noteOn (45, 1.0) }, { 70000, value ("Run", 1.0) },
                              { 70000, noteOn (36, 1.0) }, { 84001, noteOn (47, 0.6) } };
        std::vector<float> first;
        for (uint32_t block : { 128u, 37u, 1u, 4096u })
        {
            Instance a;
            a.setup (padPatch (a, padRoutes (a) + Values { { "Chance", 0.6 }, { "Ratchet", 2.0 }, { "VCA Decay", 0.4 } }));
            const auto l = run (a, 96000, true, busy, block);
            if (block == 128)
                first = l;
            else
                CHECK (l == first);
        }
        CHECK (loudest (first) > 0.05f);
    }
}

// 0.6.1: a choke, and MIDI's All Sound Off (CC 120 at 0), stop the hit that sounds: a choke of the key that played it,
// or (key -1, and All Sound Off) whatever sounds, on any channel; the hit fades out in 1.5 ms, no click, and the
// Ratchet hits still to come in its step do not play. A note-off, Reset All Controllers (121) and All Notes Off (123)
// stop nothing (no key is held and there is no pedal), and no controller is a parameter. A sequencer hit, Trigger's and
// the page's, has no key: a key's choke leaves it, key -1 and All Sound Off stop it. The sequence's place and Run do
// not move: the next step plays as ever, and a hit after a choke on the same frame plays (it is no second step there).
namespace
{
Act chokeKey (int key)
{
    return [=] (Instance&, Events& e, uint32_t t) {
        e.note (t, CLAP_EVENT_NOTE_CHOKE, (int16_t) key, 0.0, -1, key < 0 ? -1 : 0, key < 0 ? -1 : 0);
    };
}
float peakIn (const std::vector<float>& x, size_t from, size_t to)
{
    float m = 0.0f;
    for (size_t i = from; i < std::min (to, x.size()); ++i) m = std::max (m, std::fabs (x[i]));
    return m;
}
bool sameTo (const std::vector<float>& a, const std::vector<float>& b, size_t n)
{
    return a.size() >= n && b.size() >= n && std::equal (a.begin(), a.begin() + (long) n, b.begin());
}
} // namespace

// The whole plug-in file, for what can be read in it.
std::string fileBytes (const char* path)
{
    std::FILE* f = std::fopen (path, "rb");
    CHECK (f != nullptr);
    std::string bytes;
    if (f == nullptr) return bytes;
    char chunk[65536];
    for (size_t n; (n = std::fread (chunk, 1, sizeof (chunk), f)) > 0;)
        bytes.append (chunk, n);
    std::fclose (f);
    return bytes;
}

#ifndef ANVIL_SP16
// 0.7: the drum map hdslaveOS reads from the library (as its plugin/drum_map.h does: the object holding
// "pad_layout":"drums", each level a name and a note): 16 pads, notes 36 to 51, one each, named by the step they play.
void testDrumMap (const char* path)
{
    const std::string bytes = fileBytes (path);
    const size_t at = bytes.find ("{\"pad_layout\":\"drums\"");
    CHECK (at != std::string::npos && bytes.find ("\"pad_layout\"", at + 2) == std::string::npos);
    if (at == std::string::npos) return;
    const std::string json = bytes.substr (at, bytes.find ('\0', at) - at);
    CHECK (json.find ("\"name\":\"hdslave Anvil\"") != std::string::npos);
    // walk the levels: {"pN":{"name":"...","note":K}, ...}
    const size_t levels = json.find ("\"levels\":{");
    CHECK (levels != std::string::npos);
    if (levels == std::string::npos) return;
    int count = 0, seen[128] = {};
    std::vector<std::string> names;
    for (size_t p = json.find ("\"name\":\"", levels); p != std::string::npos; p = json.find ("\"name\":\"", p + 1))
    {
        const size_t from = p + 8, to = json.find ('"', from);
        const size_t note = json.find ("\"note\":", to);
        CHECK (to != std::string::npos && note != std::string::npos);
        if (to == std::string::npos || note == std::string::npos) return;
        const int key = std::atoi (json.c_str() + note + 7);
        names.push_back (json.substr (from, to - from));
        ++count;
        if (key >= 0 && key < 128) ++seen[key];
    }
    CHECK (count == 16);
    for (int k = 36; k <= 51; ++k)
        CHECK (seen[k] == 1);
    CHECK (names.size() == 16 && names[0] == "Step 1" && names[7] == "Step 8" && names[8] == "Step 1" && names[15] == "Step 8");
    CHECK (json.size() > 2 && json.compare (json.size() - 3, 3, "}}}") == 0);
}
#else
// Neither the MPC's pad map nor the names of its page are in the SP-16 file.
void testDrumMap (const char* path)
{
    const std::string bytes = fileBytes (path);
    CHECK (bytes.find ("com.hdslave.anvil") != std::string::npos);
    for (const char* word : { "pad_layout", "melodee", "sample.screen" })
        CHECK (bytes.find (word) == std::string::npos);
}
#endif

void testChokes()
{
    const uint64_t hit = 1280, cut = 12800, done = cut + 480; // 10 ms after the choke: the 1.5 ms fade is over
    // A key's hit: the choke of that key stops it (silence after the fade), and the sound up to the choke is the same
    // to the bit as without it. A choke of another key, a note-off, Reset All Controllers and All Notes Off stop nothing.
    {
        Instance a, b;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        const auto plain = run (a, 48000, false, { { hit, noteOn (38, 1.0) } });
        const auto choked = run (b, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) } });
        CHECK (peakIn (plain, done, plain.size()) > 0.01f && peakIn (choked, done, choked.size()) < 1e-4f);
        CHECK (sameTo (choked, plain, cut));
        for (auto act : { chokeKey (40), noteOff (38), midi (0xb0, 121, 0), midi (0xb0, 123, 0), midi (0xb0, 120, 64) })
        {
            Instance c, d;
            c.setup (padPatch (c));
            d.setup (padPatch (d));
            CHECK (run (c, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, act } }) == run (d, 48000, false, { { hit, noteOn (38, 1.0) } }));
        }
    }
    // A retrigger replaces the sounding hit. A late choke for the previous ID or another channel must leave it alone.
    {
        auto addressed = [] (uint16_t type, int32_t id, int16_t channel) -> Act {
            return [=] (Instance&, Events& e, uint32_t t) { e.note (t, type, 38, 1.0, id, channel); };
        };
        Instance a, b, c;
        a.setup (padPatch (a)), b.setup (padPatch (b)), c.setup (padPatch (c));
        const Act first = addressed (CLAP_EVENT_NOTE_ON, 17, 2), second = addressed (CLAP_EVENT_NOTE_ON, 18, 2);
        const auto plain = run (a, 48000, false, { { hit, first }, { hit + 64, second } });
        CHECK (run (b, 48000, false, { { hit, first }, { hit + 64, second },
                    { cut, addressed (CLAP_EVENT_NOTE_CHOKE, 17, 2) }, { cut + 64, addressed (CLAP_EVENT_NOTE_CHOKE, 18, 1) } }) == plain);
        const auto choked = run (c, 48000, false, { { hit, first }, { hit + 64, second },
                                 { cut, addressed (CLAP_EVENT_NOTE_CHOKE, 18, 2) } });
        CHECK (peakIn (plain, done, plain.size()) > 0.01f && peakIn (choked, done, choked.size()) < 1e-4f);
    }
    // All Sound Off, on any channel, stops it as a choke of its key does; and key -1, a host's choke of everything.
    {
        Instance a, b;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        const auto midiOff = run (a, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, midi (0xb5, 120, 0) } });
        const auto all = run (b, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (-1) } });
        CHECK (midiOff == all && peakIn (midiOff, done, midiOff.size()) < 1e-4f);
    }
    // A sequencer's hit has no key: a key's choke leaves it (only the keys' hits are held to the silence, as the host
    // makes one choke for each key played); key -1 and All Sound Off stop it.
    {
        Instance a, b;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        const auto plain = run (a, 48000, false, { { hit, value ("Trigger", 1.0) } });
        CHECK (run (b, 48000, false, { { hit, value ("Trigger", 1.0) }, { cut, chokeKey (38) } }) == plain);
        Instance c, d;
        c.setup (padPatch (c));
        d.setup (padPatch (d));
        CHECK (peakIn (run (c, 48000, false, { { hit, value ("Trigger", 1.0) }, { cut, chokeKey (-1) } }), done, 48000) < 1e-4f);
        CHECK (peakIn (run (d, 48000, false, { { hit, value ("Trigger", 1.0) }, { cut, storm (38) } }), done, 48000) < 1e-4f);
    }
    // The Ratchet hits still to come in the step do not play: three a step (the click patch, quarters at 120 BPM: a
    // hit every 4,000 frames), the first step's cut by a choke after its first hit leaves one where it would have three,
    // and the steps after it play as ever.
    {
        Instance a, b;
        for (Instance* x : { &a, &b })
        {
            auto p = clickPatch (*x);
            p.push_back ({ "Ratchet", 3.0 });
            p.push_back ({ "VCA Decay", 0.0 });
            x->setup (p);
        }
        const auto all = onsets (run (a, 24000, true, {}), 1e-3f, 1e-4f, 96);
        const auto one = onsets (run (b, 24000, true, { { 1000, chokeKey (-1) } }), 1e-3f, 1e-4f, 96);
        if (std::getenv ("ANVIL_DEBUG")) std::printf ("debug ratchet: %zu onsets plain, %zu choked\n", all.size(), one.size());
        CHECK (all.size() == 6 && one.size() == 4 && one[0] == all[0]);
        bool spaced = one.size() == 4;
        for (size_t i = 1; spaced && i < one.size(); ++i) // the first step's three are now one (frames 0, 2000, 4000)
            spaced = one[i] == all[i + 2];
        CHECK (spaced);
    }
    // A choke and a hit on one frame: in event order. The choke first, the hit plays; the hit first, the choke fades
    // what it just started (and the hit after it on that frame plays).
    {
        Instance a, b, c;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        c.setup (padPatch (c));
        CHECK (run (a, 24000, false, { { hit, chokeKey (38) }, { hit, noteOn (38, 1.0) } })
               == run (c, 24000, false, { { hit, noteOn (38, 1.0) } }));
        CHECK (peakIn (run (b, 24000, false, { { hit, noteOn (38, 1.0) }, { hit, chokeKey (38) } }), hit + 480, 24000) < 1e-4f);
    }
    // A hit while the fade runs: it plays once the fade is out (a new hit, not a second step); a choke of its key
    // before then stops it before it sounds.
    {
        Instance a, b, c;
        a.setup (padPatch (a)), b.setup (padPatch (b)), c.setup (padPatch (c));
        const auto again = run (a, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) }, { cut + 16, noteOn (40, 1.0) } });
        CHECK (peakIn (again, done, again.size()) > 0.01f);
        CHECK (peakIn (run (b, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) } }), done, 48000) < 1e-4f);
        const auto stopped = run (c, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) }, { cut + 16, noteOn (40, 1.0) },
                                                    { cut + 40, chokeKey (40) } });
        CHECK (peakIn (stopped, cut + 80, stopped.size()) == 0.0f);
    }
    // When the fade is out, nothing of the choked hit is left: to 0.6.6 the 47-tap decimator, before the fade, still
    // held about a dozen frames of it, which then played at full gain (here 0.02 on the pad, 0.15 on noise, 72 to 84
    // frames after the choke). A choke and All Sound Off, a tone and noise.
    {
        const Values noise { { "VCO 1 Level", 0.0 }, { "Noise Level", 1.0 }, { "Volume", 0.8 } };
        for (int patch = 0; patch < 2; ++patch)
            for (int how = 0; how < 2; ++how)
            {
                Instance a;
                a.setup (padPatch (a, patch == 1 ? noise : Values {}));
                const auto out = run (a, 24000, false, { { hit, noteOn (38, 1.0) }, { cut, how == 0 ? chokeKey (38) : midi (0xb0, 120, 0) } });
                CHECK (peakIn (out, cut - 200, cut) > 0.05f);
                if (peakIn (out, cut + 74, cut + 480) >= 1e-4f)
                    std::printf ("  %s, %s: %.4f after the fade\n", patch == 1 ? "noise" : "the pad", how == 0 ? "a choke" : "CC 120",
                                 peakIn (out, cut + 74, cut + 480));
                CHECK (peakIn (out, cut + 74, cut + 480) < 1e-4f);
            }
    }
    // A hit inside a choke's fade waits for the fade's end (1.5 ms at most) and plays whole, from silence, so the gain
    // never steps. To 0.6.5 the fade went on over the new hit and its end set the gain from 0 back to 1 in one sample
    // (a step of 0.10 to 0.18 here, where the hit alone moves at most 0.014 a sample). At 0 frames the choke and the
    // note share a frame, as hdslaveOS sends a block's events.
    {
        Instance x, y;
        x.setup (padPatch (x)), y.setup (padPatch (y));
        auto largestStep = [] (const std::vector<float>& v, size_t from, size_t to) {
            float m = 0.0f;
            for (size_t i = std::max<size_t> (from, 1); i < std::min (to, v.size()); ++i) m = std::max (m, std::fabs (v[i] - v[i - 1]));
            return m;
        };
        const float ringing = largestStep (run (x, 48000, false, { { hit, noteOn (38, 1.0) } }), cut, cut + 400);
        const float alone = largestStep (run (y, 48000, false, { { cut, noteOn (40, 1.0) } }), cut, cut + 400);
        for (uint64_t gap : { 0, 16, 40, 71 })
        {
            Instance a;
            a.setup (padPatch (a));
            const auto out = run (a, 48000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) }, { cut + gap, noteOn (40, 1.0) } });
            const float worst = largestStep (out, cut, cut + 400);
            if (worst >= 2.0f * std::max (ringing, alone))
                std::printf ("  a hit %d frames into a choke's fade: the output steps by %.4f (the ringing hit %.4f, the hit alone %.4f)\n", (int) gap,
                             worst, ringing, alone);
            CHECK (worst < 2.0f * std::max (ringing, alone));
            CHECK (peakIn (out, done, out.size()) > 0.01f);
        }
    }
    // A softer hit than the tail it lands on, with the choke on its frame or inside the fade: the choke still ends the
    // choked hit, and 10 to 20 ms on the level is the soft hit's, as when it is struck alone 72 frames later. 0.6.6
    // turned the fade back up and the soft hit's envelopes kept the louder tail falling: the choked hit rang on.
    {
        const auto rmsIn = [] (const std::vector<float>& v, size_t from, size_t to) {
            double e = 0.0;
            for (size_t i = from; i < to; ++i) e += (double) v[i] * v[i];
            return std::sqrt (e / (double) (to - from));
        };
        Instance x, y;
        x.setup (padPatch (x)), y.setup (padPatch (y));
        const auto loud = run (x, 24000, false, { { hit, noteOn (38, 1.0) } });
        const auto soft = run (y, 24000, false, { { cut + 72, noteOn (40, 0.2) } });
        const double ringing = rmsIn (loud, cut + 480, cut + 960), alone = rmsIn (soft, cut + 480, cut + 960);
        CHECK (alone > 1e-3 && ringing > 3.0 * alone);
        for (uint64_t gap : { 0, 16, 60 })
        {
            Instance a;
            a.setup (padPatch (a));
            const auto out = run (a, 24000, false, { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) }, { cut + gap, noteOn (40, 0.2) } });
            const double level = rmsIn (out, cut + 480, cut + 960);
            if (std::fabs (level - alone) >= 0.1 * alone)
                std::printf ("  a soft hit %d frames into a choke's fade: %.4f where it alone is %.4f (the choked hit %.4f)\n", (int) gap, level,
                             alone, ringing);
            CHECK (std::fabs (level - alone) < 0.1 * alone);
        }
    }
    // A choke when nothing is heard (the VCA closed, the VCO's envelope still running) is done at once: a hit just
    // after it plays whole, as one 200 frames later. 0.6.6 faded over the silence and a hit inside it faded up.
    {
        const Values longVco { { "VCA Decay", 0.0 }, { "VCO Decay", 1.0 }, { "VCO 1 EG Amt", 0.6 } };
        Instance a, b;
        a.setup (padPatch (a, longVco)), b.setup (padPatch (b, longVco));
        const auto soon = run (a, 36000, false, { { 100, noteOn (38, 1.0) }, { 20000, chokeKey (38) }, { 20016, noteOn (40, 1.0) } });
        const auto later = run (b, 36000, false, { { 100, noteOn (38, 1.0) }, { 20000, chokeKey (38) }, { 20216, noteOn (40, 1.0) } });
        CHECK (peakIn (soon, 19000, 20000) == 0.0f && peakIn (soon, 20016, 24000) > 0.01f);
        const bool same = std::equal (soon.begin() + 20016, soon.begin() + 30000, later.begin() + 20216);
        if (! same) std::printf ("  a hit just after a choke of a silent hit is not whole\n");
        CHECK (same);
    }
    // A choke or All Sound Off that reaches Anvil while nothing sounds (hdslaveOS silences every plug-in this way) leaves
    // the next hit as it would be. To 0.6.5 the fade waited, and the next hit, however much later, was faded down for
    // 1.5 ms and then stepped back up.
    {
        const Values shortHit { { "VCA Decay", 0.0 } };
        for (int how = 0; how < 3; ++how)
        {
            Instance a, b;
            a.setup (padPatch (a, shortHit)), b.setup (padPatch (b, shortHit));
            Timeline with { { 24000, noteOn (40, 1.0) } }, without = with;
            if (how == 0) with.push_back ({ 100, midi (0xb0, 120, 0) });
            if (how == 1) with.push_back ({ 100, chokeKey (-1) });
            if (how == 2) // a hit rung out, then All Sound Off
            {
                with.push_back ({ 100, noteOn (38, 1.0) }), without.push_back ({ 100, noteOn (38, 1.0) });
                with.push_back ({ 20000, midi (0xb0, 120, 0) });
            }
            const auto out = run (a, 48000, false, with), ref = run (b, 48000, false, without);
            CHECK (peakIn (ref, 23000, 24000) == 0.0f && peakIn (ref, 24000, 30000) > 0.01f);
            if (out != ref) std::printf ("  case %d: the hit after a silent choke is not the hit as it would be\n", how);
            CHECK (out == ref);
        }
    }
    // The same with a knob turned on the choke's frame and the hit 16 frames later, inside the decimator's length (as
    // the sequencer's step lands in the block after hdslaveOS's silence): nothing sounds, so the knob is taken at once,
    // as without the choke. To 0.6.7's first build the choke emptied the decimator, which then counted as sounding for
    // 25 frames, and the knob eased in under the hit instead (Volume off by up to 0.10).
    {
        const Values shortHit { { "VCA Decay", 0.0 } };
        for (const char* knob : { "Volume", "Resonance", "VCO 2 Level" })
            for (bool rungOut : { false, true }) // never hit, or a hit rung out before
            {
                Instance a, b;
                a.setup (padPatch (a, shortHit)), b.setup (padPatch (b, shortHit));
                Timeline with, without;
                if (rungOut) with.push_back ({ 100, noteOn (38, 1.0) }), without.push_back ({ 100, noteOn (38, 1.0) });
                with.push_back ({ 24000, midi (0xb0, 120, 0) });
                for (Timeline* t : { &with, &without })
                    t->push_back ({ 24000, value (knob, 0.9) }), t->push_back ({ 24016, noteOn (40, 1.0) });
                const auto out = run (a, 48000, false, with), ref = run (b, 48000, false, without);
                CHECK (peakIn (ref, 23000, 24000) == 0.0f && peakIn (ref, 24016, 30000) > 0.01f);
                if (out != ref)
                {
                    double worst = 0.0;
                    for (size_t i = 0; i < out.size(); ++i) worst = std::max (worst, (double) std::fabs (out[i] - ref[i]));
                    std::printf ("  %s turned on a silent choke's frame%s: the hit after it off by up to %.4f\n", knob,
                                 rungOut ? " (a hit rung out)" : "", worst);
                }
                CHECK (out == ref);
            }
    }
    // A hit the sequencer itself played (the host playing, no key ever pressed): All Sound Off and a choke of key -1
    // stop it and the next step plays as ever; a named key's choke leaves it ringing. (The pad patch's 10 s decay
    // rings through the step at frame 12000, so the windows sit inside one step.)
    {
        Instance a, b, c;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        c.setup (padPatch (c));
        const auto stormed = run (a, 24000, true, { { 6000, storm (38) } });
        CHECK (peakIn (stormed, 6480, 11900) < 1e-4f && peakIn (stormed, 12100, 23900) > 0.01f);
        const auto all = run (b, 24000, true, { { 6000, chokeKey (-1) } });
        CHECK (peakIn (all, 6480, 11900) < 1e-4f);
        const auto left = run (c, 24000, true, { { 6000, chokeKey (38) } });
        CHECK (peakIn (left, 6480, 11900) > 0.01f);
    }
    // The same output in blocks of 128, 37, 1 and 4096 frames with chokes, All Sound Off and a hit in a fade.
    {
        const Timeline busy { { hit, noteOn (38, 1.0) }, { cut, chokeKey (38) }, { cut + 16, noteOn (40, 1.0) }, { 20000, midi (0xb3, 120, 0) },
                              { 24000, noteOn (39, 1.0) }, { 30001, value ("Trigger", 1.0) }, { 36000, chokeKey (-1) },
                              { 42000, noteOn (41, 1.0) }, { 42000, storm (41) }, { 48000, noteOn (44, 1.0) } };
        std::vector<float> first;
        for (uint32_t block : { 128u, 37u, 1u, 4096u })
        {
            Instance a;
            a.setup (padPatch (a, padRoutes (a)));
            const auto l = run (a, 72000, false, busy, block);
            if (block == 128)
                first = l;
            else
                CHECK (l == first);
        }
        CHECK (loudest (first) > 0.05f);
    }
}

// org.sixteen.transpose/1 (SPEC 4.10): the host's track transpose moves every hit that starts from then on, whatever
// starts it: the sequence with no key played, a step pad, a key, Trigger, the page. A hit sounding, the Ratchet hits
// left in its step and a hit struck before the change keep their pitch; an off or a choke still names the key sent; the
// value outlives a sound load and a reset, and is no part of a state nor reported.
namespace
{
const sixteen_plugin_transpose_t* transposeOf (Instance& a)
{
    return static_cast<const sixteen_plugin_transpose_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_TRANSPOSE));
}
// Told as a host tells it: on the audio thread, before the block that holds `when`.
Act transposed (int semitones) { return [=] (Instance& a, Events&, uint32_t) { transposeOf (a)->set_transpose (a.plugin, semitones); }; }
double upBy (double semitones) { return std::exp2 (semitones / 12.0); }
} // namespace

void testTranspose()
{
    {
        Instance a;
        const auto* t = transposeOf (a);
        CHECK (t != nullptr && t->struct_size >= sizeof (sixteen_plugin_transpose_t) && t->version == SIXTEEN_TRANSPOSE_VERSION
               && t->set_transpose != nullptr);
        if (t == nullptr || t->set_transpose == nullptr) return;
    }
    // The sequence alone, quarter notes (24,000 frames a step), no key played: told in the middle of step 1, step 1 goes
    // on as it was, to the bit; steps 2 and 3 play an octave up; told again in step 3, step 4 plays 5 semitones down.
    {
        Instance a, b;
        a.setup (padPatch (a, { { "Clock Div", a.valueOf ("Clock Div", "1/4") } }));
        b.setup (padPatch (b, { { "Clock Div", b.valueOf ("Clock Div", "1/4") } }));
        const auto got = run (a, 96000, true, { { 94 * 128, transposed (12) }, { 470 * 128, transposed (-5) } });
        const auto plain = run (b, 96000, true, {});
        CHECK (sameTo (got, plain, 24000));
        CHECK (near (hzAt (got, 1000), padHz (0)) && near (hzAt (got, 25000), padHz (1) * 2.0));
        CHECK (near (hzAt (got, 49000, 10000), padHz (2) * 2.0) && near (hzAt (got, 61000, 10000), padHz (2) * 2.0));
        CHECK (near (hzAt (got, 73000), padHz (3) * upBy (-5)));
    }
    // An octave up is the same hit, to the bit, as the one an octave up already: a step pad as its bank B pad, a key as
    // the key 12 above it; Trigger and the page's Push as that step's pad.
    for (double run_ : { 1.0, 0.0 })
    {
        Instance a, b;
        a.setup (padPatch (a, padRoutes (a) + Values { { "Run", run_ } }));
        b.setup (padPatch (b, padRoutes (b) + Values { { "Run", run_ } }));
        const auto got = run (a, 24000, false, { { 0, transposed (12) }, { 1280, noteOn (36, 1.0) } });
        CHECK (loudest (got) > 0.05f && got == run (b, 24000, false, { { 1280, noteOn (run_ > 0.5 ? 52 : 48, 1.0) } }));
    }
    for (bool page : { false, true })
    {
        Instance a, b;
        a.setup (padPatch (a, padRoutes (a)));
        b.setup (padPatch (b, padRoutes (b)));
        transposeOf (a)->set_transpose (a.plugin, 12);
        if (page)
        {
            const auto* screen = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
            CHECK (screen != nullptr && screen->selector_push (a.plugin));
        }
        const auto got = run (a, 24000, false, page ? Timeline {} : Timeline { { 0, value ("Trigger", 1.0) } });
        CHECK (loudest (got) > 0.05f && got == run (b, 24000, false, { { 0, noteOn (52, 1.0) } }));
    }
    // Both VCOs move by it, whichever Seq Pitch Mod sends the steps' own pitch to (Off sends it to neither), after
    // Quantize; and Pitch > Cutoff follows, as for a step that much higher.
    for (const char* mod : { "VCO 1&2", "Off", "VCO 2" })
        for (bool second : { false, true })
        {
            const auto heard = [&] (int by) {
                Instance a;
                a.setup (padPatch (a, { { "Seq Pitch Mod", a.valueOf ("Seq Pitch Mod", mod) }, { "Quantize", a.valueOf ("Quantize", "Octaves") },
                                        { "VCO 1 Level", second ? 0.0 : 1.0 }, { "VCO 2 Level", second ? 1.0 : 0.0 } }));
                return hzAt (run (a, 24000, false, { { 0, transposed (by) }, { 128, noteOn (37, 1.0) } }), 2000);
            };
            const double at0 = heard (0) < 200.0 ? 144.0 : 288.0; // step 2's half octave is a whole one, where it goes
            for (int by : { 1, 7, -12 })
                CHECK (near (heard (by), at0 * upBy (by)));
        }
    {
        const Values dark { { "Cutoff", 0.35 }, { "Pitch > Cutoff", 1.0 } };
        Instance a, b;
        a.setup (padPatch (a, dark));
        b.setup (padPatch (b, dark + Values { { "VCO 1 Freq", 0.6 }, { "Cutoff", 0.45 } }));
        const auto got = run (a, 24000, false, { { 0, transposed (12) }, { 1280, noteOn (36, 1.0) } });
        const auto want = run (b, 24000, false, { { 1280, noteOn (36, 1.0) } });
        CHECK (loudest (got) > 0.01f && std::fabs (loudest (got) - loudest (want)) < 0.01f * loudest (want));
        CHECK (near (hzAt (got, 2000), hzAt (want, 2000)));
    }
    // Ratchet: a step's hits are one step. Told between them, the step's own go on as they were, to the bit; the next
    // step's all move.
    {
        const auto patch = [] (Instance& a) {
            return padPatch (a, { { "Clock Div", a.valueOf ("Clock Div", "1/4") }, { "Ratchet", 4.0 }, { "VCA Decay", 0.6 } });
        };
        Instance a, b;
        a.setup (patch (a));
        b.setup (patch (b));
        const auto got = run (a, 48000, true, { { 10 * 128, transposed (12) } });
        const auto plain = run (b, 48000, true, {});
        CHECK (sameTo (got, plain, 24000) && got != plain);
        CHECK (near (hzAt (got, 25000, 22000), padHz (1) * 2.0));
    }
    // Advance while a hit rings moves its pitch to the next step's, with the transpose of the moment.
    {
        Instance a;
        a.setup (padPatch (a));
        const auto l = run (a, 72000, false, { { 0, noteOn (36, 1.0) }, { 24064, transposed (12) }, { 48000, value ("Advance", 1.0) } });
        CHECK (near (hzAt (l, 2000), padHz (0)) && near (hzAt (l, 25000), padHz (0)) && near (hzAt (l, 50000), padHz (1) * 2.0));
    }
    // A hit struck inside a choke's fade waits for its end with the transpose it was struck with.
    {
        Instance a, b;
        a.setup (padPatch (a));
        b.setup (padPatch (b));
        const Timeline struck { { 1280, noteOn (38, 1.0) }, { 12800, chokeKey (38) }, { 12804, noteOn (36, 1.0) } };
        auto told = struck;
        told.push_back ({ 12816, transposed (12) });
        const auto got = run (a, 24000, false, told, 16);
        CHECK (peakIn (got, 13000, 24000) > 0.05f && got == run (b, 24000, false, struck, 16));
    }
    // A choke names the key sent, not the pitch heard; an off changes nothing.
    {
        const auto heard = [] (int key) {
            Instance a;
            a.setup (padPatch (a, { { "Run", 0.0 } }));
            const auto l = run (a, 24000, false, { { 0, transposed (7) }, { 1280, noteOn (48, 1.0) }, { 2560, noteOff (48) }, { 12800, chokeKey (key) } });
            CHECK (peakIn (l, 6400, 12800) > 0.05f);
            return peakIn (l, 13400, 24000);
        };
        CHECK (heard (48) < 1e-4f && heard (55) > 0.05f);
    }
    // A sound loaded and a reset keep it (the host's track did not change); a deactivation too, until the host says
    // again. It is no part of a state, no edit and no report.
    {
        offerHostState = true;
        Instance a, b;
        a.setup (padPatch (a));
        const auto before = saveState (a);
        const int marks = stateMarks, rescansBefore = rescans;
        OutEvents out;
        std::vector<float> l, r;
        a.render (256, 128, l, r, [] (uint64_t) { return Transport { false, 120.0, 0.0 }; },
                  [&] (uint64_t at, uint32_t, Events& e) { if (at == 128) transposed (12) (a, e, 0); }, &out);
        CHECK (saveState (a) == before && out.stream.empty() && out.values.empty());
        CHECK (rescans == rescansBefore && stateMarks == marks);
        CHECK (loadState (a, before));
        CHECK (near (hzAt (run (a, 24000, false, { { 0, noteOn (36, 1.0) } }), 2000), 288.0));
        a.plugin->reset (a.plugin);
        CHECK (near (hzAt (run (a, 24000, false, { { 0, noteOn (36, 1.0) } }), 2000), 288.0));
        a.plugin->stop_processing (a.plugin);
        a.plugin->deactivate (a.plugin);
        transposeOf (a)->set_transpose (a.plugin, -12); // inactive, on the main thread
        CHECK (a.plugin->activate (a.plugin, a.rate, 1, 4096) && a.plugin->start_processing (a.plugin));
        CHECK (near (hzAt (run (a, 24000, false, { { 0, noteOn (36, 1.0) } }), 2000), 72.0));
        CHECK (loadState (b, saveState (a)));
        CHECK (near (hzAt (run (b, 24000, false, { { 0, noteOn (36, 1.0) } }), 2000), 144.0)); // another track's Anvil: its own
        offerHostState = false;
    }
    // Back at 0 it is as if it had never been told, to the bit, playing and stopped, in any block size.
    std::vector<float> plain, moved;
    for (uint32_t block : { 128u, 37u, 1u, 4096u })
    {
        const Timeline played { { 9000, noteOn (39, 0.9) }, { 30001, noteOn (44, 1.0) }, { 60000, value ("Run", 0.0) }, { 61000, noteOn (55, 1.0) } };
        auto zero = played, told = played;
        zero.insert (zero.begin(), { { 0, transposed (9) }, { 0, transposed (0) }, { 40960, transposed (0) } });
        told.insert (told.begin(), { { 0, transposed (3) }, { 40960, transposed (-4) } });
        const auto heard = [&] (const Timeline& t) {
            Instance a;
            a.setup (padPatch (a, padRoutes (a) + Values { { "Chance", 0.7 }, { "Ratchet", 3.0 }, { "VCA Decay", 0.4 } }));
            return run (a, 81920, true, t, block);
        };
        if (block == 128)
        {
            plain = heard (played), moved = heard (told);
            CHECK (loudest (plain) > 0.05f && moved != plain);
        }
        CHECK (heard (zero) == plain && heard (told) == moved);
    }
    // Whatever the host sends, the sound stays finite and within its ceiling, and 0 brings the pitch back.
    for (int wild : { std::numeric_limits<int32_t>::min(), -128, 127, std::numeric_limits<int32_t>::max() })
    {
        Instance a;
        a.setup (padPatch (a, padRoutes (a) + Values { { "Chance", 1.0 }, { "VCO 1 EG Amt", 1.0 }, { "VCO 2 EG Amt", 1.0 }, { "Hard Sync", 1.0 } }));
        const auto l = run (a, 48000, true, { { 0, transposed (wild) }, { 5000, noteOn (99, 1.0) }, { 20000, noteOn (4, 1.0) } });
        CHECK (std::all_of (l.begin(), l.end(), [] (float v) { return std::isfinite (v) && std::fabs (v) <= 1.0f; }));
        a.setup (padPatch (a, { { "Pitch > Cutoff", 0.0 }, { "Vel > Cutoff", 0.0 }, { "VCF EG > VCO 2", 0.0 }, { "Hard Sync", 0.0 }, { "Quantize", 0.0 } }));
        CHECK (near (hzAt (run (a, 24000, false, { { 0, transposed (0) }, { 128, noteOn (36, 1.0) } }), 2000), 144.0));
    }
}

// SPEC 5: played again in the middle of a pattern, the sequence takes the step the song has there (song_pos_beats) and
// goes on as a run from the song's top does, whatever it played before the stop: every Direction, a Length that does
// not divide the bar, places inside a step and on one, and several block sizes.
void testRestartInPattern()
{
    constexpr long step = 12000; // 1/8 at 120 BPM
    std::vector<float> l, r;
    const auto patch = [] (Instance& a, int length, const char* direction) {
        auto p = clickPatch (a);
        p.push_back ({ "Length", length });
        p.push_back ({ "Direction", a.valueOf ("Direction", direction) });
        for (int i = 1; i <= 8; ++i)
            p.push_back ({ "Velocity " + std::to_string (i), std::pow (0.7, 8 - i) });
        return p;
    };
    const auto top = [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); };
    Instance f;
    f.setup (patch (f, 8, "Forward"));
    f.render (step * 16, 128, l, r, top);
    const auto forward = stepPeaks (l, step, 16); // from the second round: the first hit starts with the filter empty
    const std::vector<float> levels (forward.begin() + 8, forward.end());
    CHECK (std::is_sorted (levels.begin(), levels.end()));
    for (const char* direction : { "Forward", "Backward", "Ping-Pong", "Random" })
        for (int length : { 8, 5 })
        {
            Instance whole;
            whole.setup (patch (whole, length, direction));
            whole.render (step * 24, 128, l, r, top);
            const auto song = stepPeaks (l, step, 24);
            // The place of the second Play in clocks: where it stopped, on in the pattern, a bar on, a clock itself, and back.
            const struct { double clock; uint32_t block; } plays[] = { { 2.5, 128 }, { 5.3, 37 }, { 12.9, 128 }, { 7.0, 4096 }, { 1.25, 64 } };
            for (const auto& play : plays)
            {
                Instance a;
                a.setup (patch (a, length, direction));
                a.render (step * 5 / 2, play.block, l, r, top); // clocks 0, 1 and 2
                a.render (step, play.block, l, r, [] (uint64_t) { return Transport { false, 120.0, 1.25 }; });
                a.render (step * 8, play.block, l, r, [&] (uint64_t at) { return playingFrom (play.clock * 0.5, 120.0, 48000.0, at); });
                const long first = (long) std::ceil (play.clock); // the first clock due
                const long wait = (long) std::llround (((double) first - play.clock) * step);
                CHECK (std::all_of (l.begin(), l.begin() + wait, [] (float v) { return std::fabs (v) < 1e-4f; }));
                const auto peaks = stepPeaks (std::vector<float> (l.begin() + wait, l.end()), step, 7);
                for (int k = 0; k < 7; ++k)
                    CHECK (whichStep (peaks[(size_t) k], levels) == whichStep (song[(size_t) (first + k)], levels));
            }
        }
}

// 0.6.2: what a hostile or careless host can send — a reset must leave a fresh engine, a state loaded over a ringing
// hit settles in one block, text and states that are not finite or not this version are refused, and no tempo (nor
// the absence of one) can hang the clock.
void testRobustness()
{
    std::vector<float> l, r, fresh;
    const auto stopped = [] (uint64_t) { return Transport { false, 120.0, 0.0 }; };
    // reset() after a loud hit on the very first frame: the next, softer hit on frame 0 is no "second hit of that
    // frame", and sounds exactly as a fresh instance's does.
    {
        Instance a, b;
        a.render (128, 128, l, r, stopped, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0) a.set (e, "Trigger", 1.0);
        });
        a.plugin->reset (a.plugin);
        const auto softer = [&] (Instance& x, uint64_t at, uint32_t, Events& e) {
            if (at == 0) x.set (e, "Velocity 1", 0.4), x.set (e, "Trigger", 1.0);
        };
        a.render (4800, 128, fresh, r, stopped, [&] (uint64_t at, uint32_t n, Events& e) { softer (a, at, n, e); });
        b.render (4800, 128, l, r, stopped, [&] (uint64_t at, uint32_t n, Events& e) { softer (b, at, n, e); });
        CHECK (l == fresh && peakIn (l, 0, l.size()) > 0.01f);
    }
    // A state loaded while a hit rings settles at the next block (no glide across it): Volume 0 there is silence
    // there, once the decimator's own dozen frames are out.
    {
        Instance a, quiet;
        quiet.setup ({ { "Volume", 0.0 } });
        std::vector<uint8_t> saved;
        clap_ostream os { &saved, [] (const clap_ostream* s, const void* d, uint64_t n) -> int64_t {
            auto* v = static_cast<std::vector<uint8_t>*> (s->ctx);
            v->insert (v->end(), (const uint8_t*) d, (const uint8_t*) d + n);
            return (int64_t) n;
        } };
        CHECK (quiet.state->save (quiet.plugin, &os));
        a.render (4800, 128, l, r, stopped, [&] (uint64_t at, uint32_t, Events& e) {
            if (at == 0) a.set (e, "Trigger", 1.0);
        });
        CHECK (peakIn (l, 0, l.size()) > 0.01f); // it rings
        struct Reader { const std::vector<uint8_t>* v; size_t at; } reader { &saved, 0 };
        clap_istream is { &reader, [] (const clap_istream* s, void* to, uint64_t n) -> int64_t {
            auto* rd = static_cast<Reader*> (s->ctx);
            const size_t k = std::min<size_t> ((size_t) n, rd->v->size() - rd->at);
            std::memcpy (to, rd->v->data() + rd->at, k);
            rd->at += k;
            return (int64_t) k;
        } };
        CHECK (a.state->load (a.plugin, &is));
        a.render (128, 128, l, r, stopped);
        CHECK (peakIn (l, 64, 128) == 0.0f);
        // A state from a newer version is refused outright.
        std::vector<uint8_t> future (saved.begin(), saved.begin() + 12);
        future[4] = 2; // version 2, no values
        future[8] = 0;
        Reader again { &future, 0 };
        clap_istream is2 { &again, is.read };
        CHECK (! a.state->load (a.plugin, &is2));
    }
    // Text that is not a finite number is refused, not clamped to the range's end.
    {
        Instance a;
        double v = 0.0;
        for (const char* bad : { "nan", "inf", "-inf", "1e999", "1e308", "-5 Hz" })
            CHECK (! a.params->text_to_value (a.plugin, a.id ("Cutoff"), bad, &v));
        CHECK (a.params->text_to_value (a.plugin, a.id ("Cutoff"), "1.00 kHz", &v));
    }
    // Tempos at and past sense: the clock clamps to 1..1000 BPM, a missing or non-finite one reads as 120, and every
    // block comes back (an infinite tempo once clocked forever without a frame passing).
    for (double bpm : { 0.0, 2000.0, 1.0e308, (double) INFINITY, (double) NAN })
    {
        Instance a;
        a.setup (clickPatch (a));
        a.render (4800, 128, l, r, [bpm] (uint64_t at) { return Transport { true, bpm, (double) at / 24000.0 }; });
        for (float s : l)
            CHECK (std::isfinite (s));
    }
    // An infinite tempo sounds exactly as 120 BPM does.
    {
        Instance a, b;
        a.setup (clickPatch (a));
        b.setup (clickPatch (b));
        a.render (48000, 128, fresh, r, [] (uint64_t at) { return Transport { true, INFINITY, (double) at / 24000.0 }; });
        b.render (48000, 128, l, r, [] (uint64_t at) { return playingFrom (0.0, 120.0, 48000.0, at); });
        CHECK (l == fresh && peakIn (l, 0, l.size()) > 0.01f);
    }
    // A sample rate that is no rate at all (0, NaN): activation holds it to 48 kHz rather than dividing by it —
    // a hit sounds exactly as it does activated at 48 kHz.
    {
        const auto trigger = [] (Instance& x, uint64_t at, uint32_t, Events& e) {
            if (at == 0) x.set (e, "Trigger", 1.0);
        };
        Instance ref;
        ref.render (4800, 128, fresh, r, stopped, [&] (uint64_t at, uint32_t n, Events& e) { trigger (ref, at, n, e); });
        for (double badRate : { 0.0, (double) NAN })
        {
            Instance a (badRate);
            a.render (4800, 128, l, r, stopped, [&] (uint64_t at, uint32_t n, Events& e) { trigger (a, at, n, e); });
            CHECK (l == fresh && peakIn (l, 0, l.size()) > 0.01f);
        }
    }
}

// The six-encoder page (org.sixteen.screen/1): knob banks, tab presses, a step drag, and a picture.
void testSixteenScreen (const std::string& folder)
{
    Instance a;
    const auto* ext = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
    CHECK (ext != nullptr && ext->render != nullptr && ext->knobs != nullptr && ext->touch != nullptr
           && ext->selector_turn != nullptr && ext->selector_push != nullptr);
    if (ext == nullptr)
        return;
    uint32_t ids[6] = {};
    char tab[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE] = {};
    auto bank = [&] { CHECK (ext->knobs (a.plugin, ids, tab)); };
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - STEP 01") == 0);
    CHECK (ids[0] == a.id ("Pitch 1") && ids[1] == a.id ("Velocity 1") && ids[2] == a.id ("Cutoff"));
    CHECK (ids[3] == a.id ("Resonance") && ids[4] == a.id ("VCF Decay") && ids[5] == a.id ("VCA Decay"));
    CHECK (ext->selector_turn (a.plugin, 1));
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - STEP 02") == 0 && ids[0] == a.id ("Pitch 2") && ids[1] == a.id ("Velocity 2"));
    CHECK (ext->selector_turn (a.plugin, -1));

    std::vector<uint32_t> pixels ((size_t) SIXTEEN_SCREEN_V1_WIDTH * SIXTEEN_SCREEN_V1_HEIGHT);
    sixteen_screen_surface_v1_t surf {};
    surf.pixels = pixels.data ();
    surf.width = SIXTEEN_SCREEN_V1_WIDTH;
    surf.height = SIXTEEN_SCREEN_V1_HEIGHT;
    surf.stride = SIXTEEN_SCREEN_V1_WIDTH;
    surf.now_ms = 1000;
    auto shot = [&] (const char* name) {
        surf.now_ms += 40;
        CHECK (ext->render (a.plugin, &surf, true));
        CHECK (writePng ((folder + "/screen-sp16-" + name + ".png").c_str (), pixels.data (), SIXTEEN_SCREEN_V1_WIDTH,
                         SIXTEEN_SCREEN_V1_HEIGHT, SIXTEEN_SCREEN_V1_WIDTH, 1));
    };
    shot ("steps");
    const auto opening = pixels;
    // The guides descend only at the outer two encoders of STEP and PATCH.
    for (int k = 0; k < 6; ++k)
    {
        const int x = k * 130 + 65;
        const auto base = opening.back ();
        CHECK ((opening[284 * surf.stride + x] != base) == (k != 3 && k != 4));
    }
    surf.now_ms += 40;
    CHECK (ext->render (a.plugin, &surf, false));
    bool rightMoves = false, bottomMoves = false, bodyMoves = false;
    for (int y = 0; y < surf.height; ++y)
        for (int x = 0; x < surf.width; ++x)
        {
            const int pos = y * surf.stride + x;
            if (pixels[pos] == opening[pos]) continue;
            if (y >= 76) bodyMoves = true;
            else if (x == surf.width - 1) rightMoves = true;
            else if (y >= 74) bottomMoves = true;
        }
    CHECK (rightMoves && bottomMoves);
    CHECK (! bodyMoves);
    // The cloth travels underneath the six buttons. Their labels and fills stay opaque.
    for (int tabIndex = 0; tabIndex < 6; ++tabIndex)
    {
        bool stable = true;
        for (int y = 30; y < 68; ++y)
        {
            const int left = y * surf.stride + 344 + tabIndex * 72 + 6;
            stable &= std::equal (opening.begin() + left, opening.begin() + left + 56, pixels.begin() + left);
        }
        CHECK (stable);
    }
    CHECK (! ext->render (a.plugin, &surf, false));

    surf.now_ms += 5000; // Leave the transport stopped and the screen untouched.
    CHECK (ext->render (a.plugin, &surf, false));
    surf.now_ms += 40;
    CHECK (ext->render (a.plugin, &surf, false));
    const auto beforeTab = pixels;
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 450, 40)); // VCO
    CHECK (ext->render (a.plugin, &surf, false));
    for (int y = 0; y < 76; ++y)
    {
        const int row = y * surf.stride;
        CHECK (std::equal (beforeTab.begin() + row, beforeTab.begin() + row + 335, pixels.begin() + row));
    }
    surf.now_ms += 40;
    CHECK (ext->render (a.plugin, &surf, false));
    bank ();
    const auto partial = pixels;
    CHECK (ext->render (a.plugin, &surf, true));
    CHECK (partial == pixels);
    CHECK (std::strcmp (tab, "ANVIL - VCO 1/2") == 0);
    CHECK (ids[0] == a.id ("VCO 1 Freq") && ids[2] == a.id ("VCO 1 Wave") && ids[3] == a.id ("VCO 2 Freq") && ids[5] == a.id ("VCO 2 Wave"));
    shot ("vco");
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 450, 40)); // re-tap flips the bank
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - VCO 2/2") == 0 && ids[0] == a.id ("VCO Decay") && ids[4] == a.id ("Hard Sync") && ids[5] == CLAP_INVALID_ID);
    shot ("vco-fm");

    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 522, 40)); // MIX
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - MIX") == 0 && ids[0] == a.id ("VCO 1 Level") && ids[3] == a.id ("Noise Color"));
#ifdef ANVIL_SP16
    CHECK (ids[4] == a.id ("Output Boost") && ids[5] == CLAP_INVALID_ID);
#else
    CHECK (ids[4] == CLAP_INVALID_ID && ids[5] == CLAP_INVALID_ID);
#endif
    shot ("mix");

    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 594, 40)); // VCF
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - VCF") == 0 && ids[0] == a.id ("Cutoff") && ids[5] == a.id ("Noise/VCF Mod"));
    shot ("vcf");
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 666, 40)); // VCA
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - VCA") == 0 && ids[0] == a.id ("VCA EG") && ids[2] == a.id ("Volume") && ids[5] == a.id ("VCF EG > VCO 2"));
    shot ("vca");
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 738, 40)); // SEQ
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - SEQ 1/2") == 0 && ids[0] == a.id ("Clock Div") && ids[5] == a.id ("Ratchet"));
    shot ("seq");
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 738, 40));
    bank ();
    CHECK (std::strcmp (tab, "ANVIL - SEQ 2/2") == 0 && ids[0] == a.id ("Quantize") && ids[2] == a.id ("Run") && ids[3] == CLAP_INVALID_ID);
    shot ("seq-notes");

    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 378, 40)); // back to STEPS
    // Both encoder group labels sit below the editable velocity lanes.
    CHECK (! ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 111, 276));
    CHECK (! ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 280, 276));
    const int before = processRequests;
    // A tap selects without editing. A small drift on the digits cannot peg the parameter.
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 198, 120));
    bank ();
    CHECK (ids[0] == a.id ("Pitch 2") && a.value ("Pitch 2") == 0.0);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 111, 199));
    CHECK (a.value ("Pitch 1") == 0.0);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_MOVE, 114, 191));
    CHECK (a.value ("Pitch 1") == 0.0);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_MOVE, 111, 153));
    CHECK (std::fabs (a.value ("Pitch 1") - 0.2) < 1e-6);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_UP, 198, 199)); // axis and step stay locked
    CHECK (a.value ("Pitch 1") == 0.0 && a.value ("Pitch 2") == 0.0);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 198, 262));
    const double velocity = a.value ("Velocity 2");
    CHECK (velocity > 0.59 && velocity < 0.61);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_MOVE, 108, 262));
    CHECK (std::fabs (a.value ("Velocity 2") - (velocity - 0.5)) < 1e-6);
    CHECK (ext->touch (a.plugin, SIXTEEN_TOUCH_V1_UP, 198, 262));
    CHECK (a.value ("Velocity 2") == velocity && a.value ("Velocity 1") == 1.0);
    CHECK (ext->selector_push (a.plugin));
    CHECK (processRequests > before);

    // The widening contours remain visible from the ring to the first tab as the plate drifts.
    for (int quarter = 0; quarter < 4; ++quarter)
    {
        surf.now_ms += 3200;
        CHECK (ext->render (a.plugin, &surf, false));
        for (int left = 252; left < 332; left += 20)
        {
            int darkest = 255, lightest = 0;
            for (int y = 3; y < 29; ++y)
                for (int x = left; x < left + 20; ++x)
                {
                    const int blue = pixels[y * surf.stride + x] & 255;
                    darkest = std::min (darkest, blue);
                    lightest = std::max (lightest, blue);
                }
            CHECK (lightest - darkest > 12);
        }
    }
}

void testSixteenParameterDrags ()
{
    Instance a;
    const auto* ext = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
    CHECK (ext != nullptr);
    if (! ext) return;
    auto touch = [&](int phase, int x, int y) { return ext->touch (a.plugin, phase, x, y); };
    auto read = [&](clap_id id) {
        double result = 0;
        CHECK (a.params->get_value (a.plugin, id, &result));
        return result;
    };
    uint32_t ids[6];
    char title[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE];
    // The mixer has a shorter second row on the unit. Test every card centre.
    struct Page { int tabX, count, columns, y; };
    const Page pages[] = {{450, 6, 6, 139}, {450, 5, 5, 239},
#ifdef ANVIL_SP16
                          {522, 5, 3, 145},
#else
                          {522, 4, 2, 145},
#endif
                          {594, 6, 3, 145}, {666, 6, 3, 145}, {738, 6, 6, 139}, {738, 3, 3, 239}};
    for (const auto& page : pages)
    {
        CHECK (touch (SIXTEEN_TOUCH_V1_DOWN, page.tabX, 45));
        for (int i = 0; i < page.count; ++i)
        {
            const int across = i < page.columns ? page.columns : page.count - page.columns;
            const int x = 14 + (2 * (i % page.columns) + 1) * 536 / (2 * across);
            const int y = page.y + (i / page.columns) * 83;
            CHECK (touch (SIXTEEN_TOUCH_V1_DOWN, x, y));
            CHECK (ext->knobs (a.plugin, ids, title));
            CHECK (ids[i] != CLAP_INVALID_ID);
            CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 779, y));
            const double high = read (ids[i]);
            CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 0, y));
            CHECK (read (ids[i]) < high);
            CHECK (touch (SIXTEEN_TOUCH_V1_UP, 0, y));
            CHECK (! touch (SIXTEEN_TOUCH_V1_MOVE, x, y));
        }
    }

    CHECK (touch (SIXTEEN_TOUCH_V1_DOWN, 594, 45)); // VCF
    a.setup ({{"Cutoff", 0.5}, {"Resonance", 0.25}});
    const auto cutoff = a.id ("Cutoff"), resonance = a.id ("Resonance");
    CHECK (touch (SIXTEEN_TOUCH_V1_DOWN, 60, 150));
    CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 62, 148));
    CHECK (read (cutoff) == 0.5); // Finger jitter on a tap.
    CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 60, 118));
    CHECK (read (cutoff) == 0.75);
    a.setup ({{"Cutoff", 0.25}}); // A host/encoder edit during the gesture becomes the new starting value.
    CHECK (touch (SIXTEEN_TOUCH_V1_UP, 250, 102));
    CHECK (read (cutoff) == 0.375 && read (resonance) == 0.25);
    CHECK (! touch (SIXTEEN_TOUCH_V1_DOWN, 192, 150)); // Gap between Cutoff and Resonance.
    CHECK (! touch (SIXTEEN_TOUCH_V1_MOVE, 190, 130));

    CHECK (touch (SIXTEEN_TOUCH_V1_DOWN, 450, 45)); // Touch an inactive VCO bank and edit in one gesture.
    touch (SIXTEEN_TOUCH_V1_DOWN, 60, 92); // Select the oscillator bank by its heading.
    CHECK (ext->knobs (a.plugin, ids, title) && ids[0] == a.id ("VCO 1 Freq"));
    a.setup ({{"Hard Sync", 0}});
    CHECK (touch (SIXTEEN_TOUCH_V1_DOWN, 500, 240));
    CHECK (ext->knobs (a.plugin, ids, title) && ids[4] == a.id ("Hard Sync"));
    CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 500, 215) && read (ids[4]) == 0); // Finger jitter on a tap.
    CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 500, 203) && read (ids[4]) == 1);
    CHECK (touch (SIXTEEN_TOUCH_V1_MOVE, 500, 0) && read (ids[4]) == 1);
    CHECK (touch (SIXTEEN_TOUCH_V1_UP, 500, 12) && read (ids[4]) == 0);
}

// sp16plugins SPEC 0.2: clap.remote-controls (15 pages), org.sixteen.screen/2 dirty rectangles,
// suggest_page, request_redraw coalescing, optional clap.timer-support, and paired touch gestures.
void testSixteenScreenV2AndRemoteControls ()
{
    Instance a;
    const auto* remote = static_cast<const clap_plugin_remote_controls_t*> (a.plugin->get_extension (a.plugin, CLAP_EXT_REMOTE_CONTROLS));
    const auto* remoteCompat = static_cast<const clap_plugin_remote_controls_t*> (a.plugin->get_extension (a.plugin, CLAP_EXT_REMOTE_CONTROLS_COMPAT));
    const auto* v2 = static_cast<const sixteen_plugin_screen_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN));
    const auto* v1 = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
    const auto* timer = static_cast<const clap_plugin_timer_support_t*> (a.plugin->get_extension (a.plugin, CLAP_EXT_TIMER_SUPPORT));
    CHECK (remote != nullptr && remote == remoteCompat);
    CHECK (v2 != nullptr && v2->struct_size >= sizeof (sixteen_plugin_screen_t) && v2->version == SIXTEEN_SCREEN_VERSION);
    CHECK (v2 != nullptr && v2->preferred_size != nullptr && v2->on_open != nullptr && v2->on_close != nullptr
           && v2->render != nullptr && v2->touch != nullptr && v2->selector_turn != nullptr && v2->selector_push != nullptr);
    CHECK (v1 != nullptr && timer != nullptr && timer->on_timer != nullptr);
    if (remote == nullptr || v2 == nullptr || v1 == nullptr || timer == nullptr)
        return;

    // 15 remote-controls pages: 8 step pages (0..7) + 7 panel banks (8..14), slots 6..7 unbound.
    CHECK (remote->count (a.plugin) == 15);
    clap_remote_controls_page_t page {};
    CHECK (! remote->get (a.plugin, 15, &page));
    for (uint32_t i = 0; i < 15; ++i)
    {
        std::memset (&page, 0, sizeof (page));
        CHECK (remote->get (a.plugin, i, &page));
        CHECK (page.page_id == i);
        CHECK (page.param_ids[6] == CLAP_INVALID_ID && page.param_ids[7] == CLAP_INVALID_ID);
        if (i < 8)
        {
            char expected[32];
            std::snprintf (expected, sizeof (expected), "STEP %02u", i + 1);
            CHECK (std::strcmp (page.page_name, expected) == 0);
            CHECK (page.param_ids[0] == a.id ("Pitch " + std::to_string (i + 1)));
            CHECK (page.param_ids[1] == a.id ("Velocity " + std::to_string (i + 1)));
            CHECK (page.param_ids[2] == a.id ("Cutoff") && page.param_ids[5] == a.id ("VCA Decay"));
        }
    }
    const char* bankNames[7] = { "VCO 1/2", "VCO 2/2", "MIX", "VCF", "VCA", "SEQ 1/2", "SEQ 2/2" };
#ifdef ANVIL_SP16
    CHECK (remote->get (a.plugin, 10, &page) && page.param_ids[4] == a.id ("Output Boost"));
#endif
    for (uint32_t b = 0; b < 7; ++b)
    {
        CHECK (remote->get (a.plugin, 8 + b, &page));
        CHECK (std::strcmp (page.page_name, bankNames[b]) == 0);
    }

    uint16_t prefW = 0, prefH = 0;
    CHECK (v2->preferred_size (a.plugin, &prefW, &prefH) && prefW == SIXTEEN_SCREEN_DEFAULT_WIDTH && prefH == SIXTEEN_SCREEN_DEFAULT_HEIGHT);

    // on_open registers a 40 ms timer; timer callback requests redraw and coalesces repeats until render().
    const int redrawsBefore = redraw16Requests;
    const size_t timersBefore = registeredTimers.size ();
    const size_t unregBefore = unregisteredTimers.size ();
    suggestedPages.clear ();
    v2->on_open (a.plugin, prefW, prefH);
    CHECK (registeredTimers.size () == timersBefore + 1 && registeredTimers.back ().second == 40);
    CHECK (suggestedPages.size () == 1 && suggestedPages.back () == 0);
    const clap_id tid = registeredTimers.back ().first;

    CHECK (redraw16Requests == redrawsBefore + 1); // opening requests the fresh canvas
    timer->on_timer (a.plugin, tid);
    timer->on_timer (a.plugin, tid);
    CHECK (redraw16Requests == redrawsBefore + 1);

    // Dirty rectangles: full paint returns {0,0,780,285}; idle returns 0; masthead tick only touches y < 76.
    std::vector<uint32_t> pixels ((size_t) prefW * prefH, 0u);
    sixteen_screen_surface_t surf {};
    surf.struct_size = sizeof (surf);
    surf.version = SIXTEEN_SCREEN_VERSION;
    surf.pixels = pixels.data ();
    surf.width = prefW;
    surf.height = prefH;
    surf.stride = prefW;
    surf.now_ms = 2000;

    auto outsideDirtyChanged = [&] (const std::vector<uint32_t>& prev, const sixteen_screen_rect_t* rects, uint32_t count) {
        for (int y = 0; y < prefH; ++y)
            for (int x = 0; x < prefW; ++x)
            {
                if (pixels[(size_t) y * prefW + (size_t) x] == prev[(size_t) y * prefW + (size_t) x])
                    continue;
                bool covered = false;
                for (uint32_t i = 0; i < count; ++i)
                    if (x >= rects[i].x && x < rects[i].x + rects[i].width && y >= rects[i].y && y < rects[i].y + rects[i].height)
                        covered = true;
                if (! covered)
                    return true;
            }
        return false;
    };

    sixteen_screen_rect_t rects[4] = {};
    // Defensive guard: no dirty-rect room paints nothing and returns 0.
    CHECK (v2->render (a.plugin, &surf, true, nullptr, 0) == 0);
    CHECK (std::all_of (pixels.begin (), pixels.end (), [] (uint32_t p) { return p == 0u; }));

    uint32_t n = v2->render (a.plugin, &surf, true, rects, 4);
    CHECK (n == 1 && rects[0].x == 0 && rects[0].y == 0 && rects[0].width == prefW && rects[0].height == prefH);
    // After render(), another timer tick can request_redraw again.
    timer->on_timer (a.plugin, tid);
    CHECK (redraw16Requests == redrawsBefore + 2);

    // Unchanged frame returns 0 dirty rects.
    CHECK (v2->render (a.plugin, &surf, false, rects, 4) == 0);

    // Advance 40 ms: only the masthead band (y = 0..76) reports dirty, and zero pixels outside it change.
    auto prev = pixels;
    surf.now_ms += 40;
    n = v2->render (a.plugin, &surf, false, rects, 4);
    CHECK (n == 1 && rects[0].x == 0 && rects[0].y == 0 && rects[0].width == prefW && rects[0].height <= 77);
    CHECK (! outsideDirtyChanged (prev, rects, n));

    // Page navigation fires hostRemote->suggest_page with matching remote-controls page ids.
    suggestedPages.clear ();
    prev = pixels;
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 450, 40)); // VCO 1/2 (page 8)
    CHECK (suggestedPages.size () == 1 && suggestedPages.back () == 8);
    n = v2->render (a.plugin, &surf, false, rects, 4);
    CHECK (n >= 1 && ! outsideDirtyChanged (prev, rects, n));

    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 450, 40)); // VCO 2/2 (page 9)
    CHECK (suggestedPages.size () == 2 && suggestedPages.back () == 9);

    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 378, 40)); // back to STEPS (page 0)
    CHECK (suggestedPages.size () == 3 && suggestedPages.back () == 0);
    CHECK (v2->selector_turn (a.plugin, 1)); // STEP 02 (page 1)
    CHECK (suggestedPages.size () == 4 && suggestedPages.back () == 1);

    // Paired touch-drag gestures: DOWN, MOVE, UP on VCF Cutoff emits BEGIN, VALUE, END in order.
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 594, 45)); // VCF (page 11)
    CHECK (suggestedPages.size () == 5 && suggestedPages.back () == 11);
    // The encoders may have gone to another page since: a tap on the tab already shown asks for its page again.
    v2->touch (a.plugin, SIXTEEN_TOUCH_UP, 594, 45);
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 594, 45));
    CHECK (suggestedPages.size () == 6 && suggestedPages.back () == 11);
    a.setup ({ { "Cutoff", 0.5 } });
    // Drain any prior output events via flush.
    Events emptyIn;
    OutEvents drain;
    a.params->flush (a.plugin, &emptyIn.in, &drain.out);

    const clap_id cutoff = a.id ("Cutoff");
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 60, 150));
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_MOVE, 60, 118));
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_UP, 60, 118));
    OutEvents dragOut;
    a.params->flush (a.plugin, &emptyIn.in, &dragOut.out);
    CHECK (dragOut.stream.size () == 3);
    if (dragOut.stream.size () == 3)
    {
        CHECK (dragOut.stream[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN && dragOut.stream[0].id == cutoff);
        CHECK (dragOut.stream[1].type == CLAP_EVENT_PARAM_VALUE && dragOut.stream[1].id == cutoff && dragOut.stream[1].value > 0.5);
        CHECK (dragOut.stream[2].type == CLAP_EVENT_PARAM_GESTURE_END && dragOut.stream[2].id == cutoff);
    }

    // A tap on a stepped card may drift 25 pixels: it only picks the card's bank. Further on it is a drag.
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 450, 45)); // VCO
    {
        const double wave = a.value ("VCO 1 Wave");
        const int x = 232, y = 140;
        for (int dy : { -25, -13, 25 })
        {
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, x, y));
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_MOVE, x + 4, y + dy));
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_UP, x, y));
            CHECK (a.value ("VCO 1 Wave") == wave);
        }
        const int up = wave < 1.0 ? -1 : 1; // towards the free side of its range
        CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, x, y));
        CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_MOVE, x, y + up * 38));
        CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_UP, x, y + up * 38));
        CHECK (a.value ("VCO 1 Wave") == wave - up);
        OutEvents reports;
        a.params->flush (a.plugin, &emptyIn.in, &reports.out);
    }

    // The selected step's detail cards share the grid's drag behavior without switching encoder banks.
    for (int x : {594, 666, 738})
    {
        CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, x, 45));
        const auto pageBefore = suggestedPages.back ();
        for (int k = 0; k < 2; ++k)
        {
            const char* name = k == 0 ? "Pitch 2" : "Velocity 2";
            const int cx = k == 0 ? 609 : 709;
            const double initial = a.value (name);
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, cx, 250));
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_MOVE, cx, 244));
            CHECK (a.value (name) == initial);
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_MOVE, cx, 230));
            CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_UP, cx, 230));
            CHECK (a.value (name) > initial && suggestedPages.back () == pageBefore);
            OutEvents reports;
            a.params->flush (a.plugin, &emptyIn.in, &reports.out);
            CHECK (reports.stream.size () == 3 && reports.stream[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN &&
                   reports.stream[1].type == CLAP_EVENT_PARAM_VALUE && reports.stream[1].id == a.id (name) &&
                   reports.stream[2].type == CLAP_EVENT_PARAM_GESTURE_END);
        }
    }
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 594, 45));
    // Closing the screen mid-drag emits GESTURE_END and unregisters the timer.
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_DOWN, 60, 150));
    CHECK (v2->touch (a.plugin, SIXTEEN_TOUCH_MOVE, 60, 130));
    v2->on_close (a.plugin);
    CHECK (unregisteredTimers.size () == unregBefore + 1 && unregisteredTimers.back () == tid);
    OutEvents closeOut;
    a.params->flush (a.plugin, &emptyIn.in, &closeOut.out);
    CHECK (closeOut.stream.size () == 3);
    if (closeOut.stream.size () == 3)
    {
        CHECK (closeOut.stream[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN && closeOut.stream[0].id == cutoff);
        CHECK (closeOut.stream[1].type == CLAP_EVENT_PARAM_VALUE && closeOut.stream[1].id == cutoff);
        CHECK (closeOut.stream[2].type == CLAP_EVENT_PARAM_GESTURE_END && closeOut.stream[2].id == cutoff);
    }

    // Reopening syncs the host's encoder strip to the remembered tab (VCF = page 11).
    suggestedPages.clear ();
    v2->on_open (a.plugin, prefW, prefH);
    CHECK (suggestedPages.size () == 1 && suggestedPages.back () == 11);
    v2->on_close (a.plugin);
}

// An SP-16 host that saves a plug-in's state only once it is marked dirty (freesp16 0.4.1) does not count the page's
// own value reports as a change of state. So an edit on the SP-16 page calls clap.state's mark_dirty: once a drag ends
// (never while the finger moves), once for a tap that sets a step, and once for a drag the closing page ends. Tabs,
// the selector, the buttons (they save nothing), opening and closing the page, a host's own edits and playing mark
// nothing.
void testSixteenSaveMarks()
{
    offerHostState = true;
    {
        Instance a;
        const auto* v2 = static_cast<const sixteen_plugin_screen_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN));
        CHECK (v2 != nullptr);
        if (v2 == nullptr)
        {
            offerHostState = false;
            return;
        }
        auto touch = [&] (int phase, int x, int y) { return v2->touch (a.plugin, phase, x, y); };
        auto tap = [&] (int x, int y) {
            CHECK (touch (SIXTEEN_TOUCH_DOWN, x, y));
            touch (SIXTEEN_TOUCH_UP, x, y);
        };
        auto play = [&] (uint32_t frames, bool playing) {
            std::vector<float> l, r;
            a.render (frames, 128, l, r, [&] (uint64_t at) {
                return playing ? playingFrom (0.0, 120.0, a.rate, at) : Transport { false, 120.0, 0.0 };
            });
        };
        const int start = stateMarks;
        uint16_t w = 0, h = 0;
        CHECK (v2->preferred_size (a.plugin, &w, &h));

        // Opening, the tabs, the selector and closing with no edit: nothing.
        v2->on_open (a.plugin, w, h);
        tap (450, 40); // VCO
        tap (594, 45); // VCF
        tap (378, 40); // STEPS
        CHECK (v2->selector_turn (a.plugin, 1));
        CHECK (v2->selector_turn (a.plugin, -1));
        v2->on_close (a.plugin);
        CHECK (stateMarks == start);

        // A drag on the VCF Cutoff card: nothing while the finger moves, one mark at its release.
        v2->on_open (a.plugin, w, h);
        tap (594, 45);
        const double cutoff = a.value ("Cutoff");
        CHECK (touch (SIXTEEN_TOUCH_DOWN, 60, 150));
        CHECK (touch (SIXTEEN_TOUCH_MOVE, 60, 134));
        CHECK (touch (SIXTEEN_TOUCH_MOVE, 60, 118));
        CHECK (a.value ("Cutoff") > cutoff);
        CHECK (stateMarks == start);
        CHECK (touch (SIXTEEN_TOUCH_UP, 60, 118));
        CHECK (stateMarks == start + 1);

        // Selecting and tapping a readout save nothing. A drag saves once on release.
        tap (378, 40);
        const double pitch2 = a.value ("Pitch 2");
        tap (198, 120);
        tap (198, 199);
        CHECK (a.value ("Pitch 2") == pitch2 && stateMarks == start + 1);
        CHECK (touch (SIXTEEN_TOUCH_DOWN, 198, 159));
        CHECK (touch (SIXTEEN_TOUCH_UP, 244, 159)); // a quick stroke without an intermediate move
        CHECK (a.value ("Pitch 2") > pitch2);
        CHECK (stateMarks == start + 2);
        CHECK (touch (SIXTEEN_TOUCH_DOWN, 111, 140));
        CHECK (touch (SIXTEEN_TOUCH_MOVE, 111, 160));
        CHECK (touch (SIXTEEN_TOUCH_MOVE, 111, 200));
        CHECK (stateMarks == start + 2);
        CHECK (touch (SIXTEEN_TOUCH_UP, 111, 200));
        CHECK (stateMarks == start + 3);

        // AUDITION, TRIGGER and ADVANCE play or move the sequence and save nothing.
        tap (590, 90);
        tap (680, 90);
        tap (740, 90);
        CHECK (stateMarks == start + 3);

        // A host's edit and several thousand frames played or stopped: the host marks its own edits, so nothing here.
        a.setup ({ { "Cutoff", 0.3 } });
        play (48000, true);
        play (9600, false);
        CHECK (stateMarks == start + 3);

        // A drag the closing page ends: one mark, at the close.
        tap (594, 45);
        CHECK (touch (SIXTEEN_TOUCH_DOWN, 60, 150));
        CHECK (touch (SIXTEEN_TOUCH_MOVE, 60, 120));
        CHECK (stateMarks == start + 3);
        v2->on_close (a.plugin);
        CHECK (stateMarks == start + 4);
    }
    offerHostState = false;
}

// --- Reports a host refuses (0.11.3) -------------------------------------------------------------------------------
// hdslaveOS and Melodee take every output event and never flush the parameters. A desktop host may refuse a try_push
// when its queue is full, and flushes an inactive plug-in. What it refused is kept and sent again (the latest value;
// a button's release always 0, with the flags it had), and the plug-in asks to be run again: request_process when
// active, request_flush when inactive. An inactive flush with no output queue asks for nothing.

Transport stoppedAt (uint64_t) { return Transport { false, 120.0, 0.0 }; }

// The click patch with its steps told apart by their level: a Trigger shows which step the sequence is on.
std::vector<std::pair<std::string, double>> leveledSteps (Instance& a)
{
    auto patch = clickPatch (a);
    for (int s = 1; s <= 8; ++s)
        patch.push_back ({ "Velocity " + std::to_string (s), s / 8.0 });
    return patch;
}

// A button's release the host refused, or that had no queue to go to (a flush without one), is sent again at the next
// process() or flush, once, as 0 with the same flags; the plug-in asks to be run. The retry never presses again: the
// output is the same, to the bit, as when the release is taken at once.
void testButtonReleaseRetry()
{
    enum class First { process, flush, noOutput };
    for (const char* name : { "Trigger", "Advance" })
        for (First first : { First::process, First::flush, First::noOutput })
        {
            std::vector<float> heard[2];
            for (int refuse = 0; refuse < 2; ++refuse)
            {
                Instance a;
                a.setup (leveledSteps (a));
                const clap_id button = a.id (name), trigger = a.id ("Trigger");
                OutEvents out;
                if (refuse)
                    out.rejectedParam = button;
                std::vector<float> l, r;
                auto play = [&] (uint32_t frames, const std::function<void (uint64_t, uint32_t, Events&)>& events = {}) {
                    a.render (frames, 128, l, r, stoppedAt, events, &out);
                    heard[refuse].insert (heard[refuse].end(), l.begin(), l.end());
                };
                const int requestsBefore = processRequests;
                if (first == First::process)
                    play (128, [&] (uint64_t, uint32_t, Events& e) { e.param (17, button, 1.0); });
                else
                {
                    Events press;
                    press.param (0, button, 1.0);
                    a.params->flush (a.plugin, &press.in, first == First::noOutput ? nullptr : &out.out);
                }
                if (refuse || first == First::noOutput)
                    CHECK (processRequests > requestsBefore); // the release waits: run again
                play (128); // a block (a refusing host still refuses: the release waits on)
                if (refuse)
                {
                    CHECK (out.count (button, 0.0) == 0);
                    out.rejectedParam = CLAP_INVALID_ID;
                }
                Events none;
                a.params->flush (a.plugin, &none.in, &out.out); // the host has room
                CHECK (out.count (button, 0.0) == 1);
                const uint32_t at = ! refuse && first == First::process ? 17u : 0u;
                for (size_t i = 0; i < out.values.size(); ++i)
                    if (out.values[i] == std::pair<clap_id, double> { button, 0.0 })
                        CHECK (out.flags[i] == 0 && out.times[i] == at); // recordable, as when taken at once
                play (4800);
                play (128, [&] (uint64_t, uint32_t, Events& e) { e.param (0, trigger, 1.0); }); // the step it is on
                play (4800);
                CHECK (out.count (button, 0.0) == (button == trigger ? 2 : 1)); // the retried release went once
                CHECK (a.value (name) == 0.0);
            }
            CHECK (heard[0] == heard[1]);
            CHECK (peakIn (heard[1], 0, heard[1].size()) > 0.01f);
            CHECK (onsets (heard[1]).size() == (std::strcmp (name, "Trigger") == 0 ? 2u : 1u));
        }
}

// A button pressed through a flush while inactive does nothing, then or later (the engine is not running), but
// reports itself released as it does when active, so a host's copy never stays pressed. Refused, the release waits
// for the next flush, which the plug-in asks for. A value below 0.5 is no press, and nothing is reported.
void testInactiveButtonRelease()
{
    for (const char* name : { "Trigger", "Advance" })
        for (bool refuse : { false, true })
        {
            std::vector<float> heard[2];
            for (int pressed = 0; pressed < 2; ++pressed)
            {
                Instance a;
                a.setup (leveledSteps (a));
                const clap_id button = a.id (name), trigger = a.id ("Trigger");
                a.plugin->stop_processing (a.plugin);
                a.plugin->deactivate (a.plugin);
                OutEvents out;
                if (refuse)
                    out.rejectedParam = button;
                Events press, none;
                if (pressed)
                    press.param (0, button, 1.0);
                const int flushesBefore = flushes;
                a.params->flush (a.plugin, &press.in, &out.out);
                if (refuse && pressed)
                    CHECK (flushes > flushesBefore && out.values.empty()); // refused: flush again
                out.rejectedParam = CLAP_INVALID_ID;
                a.params->flush (a.plugin, &none.in, &out.out);
                CHECK (out.count (button, 0.0) == pressed);
                for (size_t i = 0; i < out.values.size(); ++i)
                    CHECK (out.flags[i] == 0 && out.times[i] == 0);
                Events soft;
                soft.param (0, button, 0.25);
                OutEvents quiet;
                a.params->flush (a.plugin, &soft.in, &quiet.out);
                CHECK (quiet.values.empty() && a.value (name) == 0.0);
                CHECK (a.plugin->activate (a.plugin, a.rate, 1, 4096));
                CHECK (a.plugin->start_processing (a.plugin));
                std::vector<float> l, r;
                for (int part = 0; part < 3; ++part)
                {
                    a.render (part == 1 ? 128 : 4800, 128, l, r, stoppedAt, [&] (uint64_t at, uint32_t, Events& e) {
                        if (part == 1 && at == 0)
                            e.param (0, trigger, 1.0); // the step it is on
                    }, &out);
                    heard[pressed].insert (heard[pressed].end(), l.begin(), l.end());
                }
                CHECK (out.count (button, 0.0) == pressed + (button == trigger ? 1 : 0));
            }
            CHECK (heard[0] == heard[1]); // the inactive press did not act, then or later
            CHECK (onsets (heard[1]).size() == 1);
        }
}

// An inactive flush with no output queue keeps what waits (a refused release, an inactive press's release, a value the
// page set) and asks for no flush from inside it: a host that answered with another such flush would loop. The next
// flush with a queue sends each once.
void testNullFlushNoLoop()
{
    Instance a;
    const clap_id trigger = a.id ("Trigger"), advance = a.id ("Advance");
    OutEvents out;
    out.rejectedParam = trigger;
    std::vector<float> l, r;
    a.render (128, 128, l, r, stoppedAt, [&] (uint64_t, uint32_t, Events& e) { e.param (0, trigger, 1.0); }, &out);
    a.plugin->stop_processing (a.plugin);
    a.plugin->deactivate (a.plugin);
    const auto [edited, value] = pageEdit (a, 16);
    Events none, press;
    press.param (0, advance, 1.0);
    const int before = flushes;
    a.params->flush (a.plugin, &none.in, nullptr);
    a.params->flush (a.plugin, &press.in, nullptr);
    a.params->flush (a.plugin, nullptr, nullptr);
    CHECK (flushes == before);
    out.rejectedParam = CLAP_INVALID_ID;
    a.params->flush (a.plugin, &none.in, &out.out);
    CHECK (out.count (trigger, 0.0) == 1 && out.count (advance, 0.0) == 1 && out.count (edited, value) == 1);
    a.params->flush (a.plugin, &none.in, &out.out);
    CHECK (out.values.size() == 3 && flushes == before); // nothing sent twice, nothing more asked
    CHECK (a.plugin->activate (a.plugin, a.rate, 1, 4096));
    CHECK (a.plugin->start_processing (a.plugin));
}

// A value the page set that the host refuses is kept and sent again (once, the latest), and the plug-in asks to be run
// again, so a host that puts the instrument to sleep still hears it. The SP-16 page's gestures and values, refused,
// wait in their order and ask the same way.
void testScreenReportRetry()
{
    for (bool active : { true, false })
    {
        Instance a;
        std::vector<float> l, r;
        if (! active)
        {
            a.plugin->stop_processing (a.plugin);
            a.plugin->deactivate (a.plugin);
        }
        OutEvents out;
        Events none;
        auto callback = [&] {
            if (active)
                a.render (128, 128, l, r, stoppedAt, {}, &out);
            else
                a.params->flush (a.plugin, &none.in, &out.out);
        };
        int processBefore = 0, flushesBefore = 0;
        auto mark = [&] { processBefore = processRequests, flushesBefore = flushes; };
        auto asked = [&] { return active ? processRequests > processBefore : flushes > flushesBefore; };
        // The host's own value of a parameter, in a block or a flush.
        auto hosts = [&] (clap_id id, double value) {
            Events e;
            e.param (0, id, value);
            out.values.clear();
            if (active)
                a.render (128, 128, l, r, stoppedAt, [&] (uint64_t, uint32_t, Events& block) { block.param (0, id, value); }, &out);
            else
                a.params->flush (a.plugin, &e.in, &out.out);
        };
#ifndef ANVIL_SP16
        // Melodee's page: refused, then moved again; the host hears the latest value, once.
        const clap_id edited = pageEdit (a, 16).first;
        out.rejectedParam = edited;
        mark();
        callback();
        CHECK (asked());
        CHECK (out.values.empty());
        melodee_screen_input_t wheel { MELODEE_SCREEN_WHEEL, 16, 0 };
        const auto* screen = static_cast<const melodee_screen_t*> (a.plugin->get_extension (a.plugin, MELODEE_SCREEN_CLAP));
        CHECK (screen->input (a.plugin, &wheel));
        out.rejectedParam = CLAP_INVALID_ID;
        callback();
        CHECK ((out.values == std::vector<std::pair<clap_id, double>> { { edited, 0.25 } }));
        // The page's edit and the host's own value of the same parameter in one call: the host's is the newer, so the
        // page's is not told after it. Another parameter's value, or a button's press, leaves the page's report be.
        CHECK (screen->input (a.plugin, &wheel));
        hosts (edited, 0.75);
        CHECK (a.value ("1-2 FM Amt") == 0.75 && out.count (edited, 0.375) == 0);
        callback();
        CHECK (out.values.empty());
        CHECK (screen->input (a.plugin, &wheel));
        hosts (a.id ("Cutoff"), a.value ("Cutoff"));
        CHECK (out.count (edited, 0.875) == 1);
        CHECK (screen->input (a.plugin, &wheel));
        hosts (a.id ("Trigger"), 1.0);
        CHECK (out.count (edited, a.value ("1-2 FM Amt")) == 1 && out.count (a.id ("Trigger"), 0.0) == 1);
        out.values.clear();
#endif
        // The SP-16 page: a drag on Cutoff is its gesture's begin, the value and the end.
        const auto* v1 = static_cast<const sixteen_plugin_screen_v1_t*> (a.plugin->get_extension (a.plugin, SIXTEEN_EXT_SCREEN_V1));
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 594, 45)); // VCF
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 60, 150));
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_MOVE, 60, 118));
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_UP, 60, 118));
        const clap_id cutoff = a.id ("Cutoff");
        out.stream.clear();
        out.refuseAll = true;
        mark();
        callback();
        CHECK (asked());
        CHECK (out.stream.empty());
        out.refuseAll = false;
        callback();
        CHECK (out.stream.size() == 3);
        if (out.stream.size() == 3)
        {
            CHECK (out.stream[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN && out.stream[0].id == cutoff);
            CHECK (out.stream[1].type == CLAP_EVENT_PARAM_VALUE && out.stream[1].id == cutoff && out.stream[1].value == a.value ("Cutoff"));
            CHECK (out.stream[2].type == CLAP_EVENT_PARAM_GESTURE_END && out.stream[2].id == cutoff);
        }
        // And the SP-16 page's: the gesture is told, its value not.
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_DOWN, 60, 150));
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_MOVE, 60, 118));
        CHECK (v1->touch (a.plugin, SIXTEEN_TOUCH_V1_UP, 60, 118));
        out.stream.clear();
        hosts (cutoff, 0.125);
        CHECK (a.value ("Cutoff") == 0.125);
        CHECK (out.stream.size() == 2 && out.stream[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN && out.stream[1].type == CLAP_EVENT_PARAM_GESTURE_END);
        if (! active)
        {
            CHECK (a.plugin->activate (a.plugin, a.rate, 1, 4096));
            CHECK (a.plugin->start_processing (a.plugin));
        }
    }
}

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf (stderr, "usage: host Anvil.clap OUT_FOLDER\n");
        return 2;
    }
    void* library = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr)
    {
        std::printf ("FAIL dlopen: %s\n", dlerror());
        return 1;
    }
    entry = static_cast<const clap_plugin_entry*> (dlsym (library, "clap_entry"));
    if (entry == nullptr || ! entry->init (argv[1]))
    {
        std::printf ("FAIL no clap_entry\n");
        return 1;
    }
    factory = static_cast<const clap_plugin_factory*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    testDescription();
    testParameters();
    testState();
    testPresets();
    testOpening();
    testCardPresets();
    testTiming();
    testStopRestartJump();
    testLoopsAndClockChanges();
    testPositionJitter();
    testJumpEdges();
    testBlockSizes();
    testButtonsAndNotes();
    testFirstPlay();
    testLengthAndSwing();
    testNotesAndDirection();
    testChanceAndRatchet();
    testPatchRoutings();
    testVelocity();
    testSofterStepInAttack();
    testPitchAndFm();
    testQuantize();
    testScreen (argv[2]);
#ifndef ANVIL_SP16
    testPageKeys();
#endif
    testSixteenScreen (argv[2]);
    testSixteenParameterDrags ();
    testSixteenScreenV2AndRemoteControls ();
    testSixteenSaveMarks();
#ifdef ANVIL_SP16
    testOutputBoost();
#endif
    testPads();
    testDrumMap (argv[1]);
    testChokes();
    testTranspose();
    testRestartInPattern();
    testRobustness();
    testButtonReleaseRetry();
    testInactiveButtonRelease();
    testNullFlushNoLoop();
    testScreenReportRetry();
    testExtremes();
    demos (argv[2]);
    if (argc > 3)
    {
        void* hookLibrary = dlopen (argv[3], RTLD_NOW | RTLD_LOCAL);
        const auto* hookEntry = hookLibrary ? static_cast<const clap_plugin_entry*> (dlsym (hookLibrary, "clap_entry")) : nullptr;
        CHECK (hookEntry != nullptr && hookEntry->init (argv[3]));
        if (hookEntry != nullptr)
        {
            testBlockInsideLoad (static_cast<const clap_plugin_factory*> (hookEntry->get_factory (CLAP_PLUGIN_FACTORY_ID)));
            hookEntry->deinit();
        }
    }
    else
    {
        std::printf ("FAIL no load-hook build given (the third argument)\n");
        ++failures;
    }
    entry->deinit();
    std::printf ("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
