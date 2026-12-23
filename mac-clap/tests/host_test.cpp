#include <clap/clap.h>
#include "state_rescan.h"
#include "../src/melodee_screen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

extern "C"
{
typedef struct hdslave_desktop_debug_api
{
    uint32_t version;
    bool (*ui_open) (const clap_plugin_t* plugin);
    void (*ui_close) (const clap_plugin_t* plugin);
    const uint32_t* (*ui_render) (const clap_plugin_t* plugin, int w, int h, int scale, int* physW, int* physH);
    void (*ui_mouse) (const clap_plugin_t* plugin, int kind, float x, float y, int button, uint32_t mods, float delta, int clicks);
    int (*preset_count) (const clap_plugin_t* plugin);
    bool (*preset_load) (const clap_plugin_t* plugin, int index);
    double (*ms_per_full_render) (const clap_plugin_t* plugin, int w, int h, int scale);
    // Version 2.
    void (*panel_set) (const clap_plugin_t* plugin, clap_id id, double value);
    const char* (*preset_key) (const clap_plugin_t* plugin, int index);
    clap_id (*ui_hover_param) (const clap_plugin_t* plugin);
    // Version 3.
    int (*preset_current) (const clap_plugin_t* plugin);
} hdslave_desktop_debug_api_t;
}

namespace
{
constexpr uint64_t kHostCanary = 0x4844534C5544494Full;

struct StrictHostCtx
{
    uint64_t canary = kHostCanary;
    const clap_host_t* expectedHost = nullptr;
    int badHostCalls = 0;
    int paramRescans = 0;
    int flushRequests = 0;
    int presetLoadedCalls = 0;
    int stateDirtyCalls = 0;
    int callbackRequests = 0;
    int processRequests = 0;
    clap_id openGesture = CLAP_INVALID_ID;
    uint32_t lastOutTime = 0;
    int bareParamValues = 0;
    int outParamValues = 0;
};

void checkHostPtr (const clap_host_t* h, const char* fn)
{
    if (!h || !h->host_data)
    {
        std::fprintf (stderr, "FAIL: %s called with null host/host_data!\n", fn);
        std::abort();
    }
    auto* ctx = static_cast<StrictHostCtx*> (h->host_data);
    if (ctx->canary != kHostCanary || h != ctx->expectedHost)
    {
        std::fprintf (stderr, "FAIL: %s called with WRONG clap_host pointer (proxy leak — causes FL Studio crash)!\n", fn);
        std::abort();
    }
}

void CLAP_ABI hParamsRescan (const clap_host_t* h, clap_param_rescan_flags)
{
    checkHostPtr (h, "host_params.rescan");
    ++static_cast<StrictHostCtx*> (h->host_data)->paramRescans;
}
void CLAP_ABI hParamsClear (const clap_host_t* h, clap_id, clap_param_clear_flags)
{
    checkHostPtr (h, "host_params.clear");
}
void CLAP_ABI hParamsFlush (const clap_host_t* h)
{
    checkHostPtr (h, "host_params.request_flush");
    ++static_cast<StrictHostCtx*> (h->host_data)->flushRequests;
}
const clap_host_params_t kHostParams { hParamsRescan, hParamsClear, hParamsFlush };

void CLAP_ABI hPresetError (const clap_host_t* h, uint32_t, const char* loc, const char* key, int32_t, const char*)
{
    checkHostPtr (h, "host_preset_load.on_error");
    if (!loc || !key)
    {
        std::fprintf (stderr, "FAIL: host_preset_load.on_error received NULL string!\n");
        std::abort();
    }
}
void CLAP_ABI hPresetLoaded (const clap_host_t* h, uint32_t, const char* loc, const char* key)
{
    checkHostPtr (h, "host_preset_load.loaded");
    if (!loc || !key)
    {
        std::fprintf (stderr, "FAIL: host_preset_load.loaded received NULL location/key (crashes FL Studio)!\n");
        std::abort();
    }
    ++static_cast<StrictHostCtx*> (h->host_data)->presetLoadedCalls;
}
const clap_host_preset_load_t kHostPresetLoad { hPresetError, hPresetLoaded };

void CLAP_ABI hStateDirty (const clap_host_t* h)
{
    checkHostPtr (h, "host_state.mark_dirty");
    ++static_cast<StrictHostCtx*> (h->host_data)->stateDirtyCalls;
}
const clap_host_state_t kHostState { hStateDirty };

const void* CLAP_ABI hostGetExtension (const clap_host_t* h, const char* id)
{
    checkHostPtr (h, "host.get_extension");
    if (!id) return nullptr;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &kHostParams;
    if (std::strcmp (id, CLAP_EXT_PRESET_LOAD) == 0 || std::strcmp (id, CLAP_EXT_PRESET_LOAD_COMPAT) == 0) return &kHostPresetLoad;
    if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &kHostState;
    return nullptr;
}
void CLAP_ABI hostRequestRestart (const clap_host_t* h) { checkHostPtr (h, "host.request_restart"); }
void CLAP_ABI hostRequestProcess (const clap_host_t* h)
{
    checkHostPtr (h, "host.request_process");
    ++static_cast<StrictHostCtx*> (h->host_data)->processRequests;
}
void CLAP_ABI hostRequestCallback (const clap_host_t* h)
{
    checkHostPtr (h, "host.request_callback");
    ++static_cast<StrictHostCtx*> (h->host_data)->callbackRequests;
}

uint32_t CLAP_ABI emptyInSize (const clap_input_events_t*) { return 0; }
const clap_event_header_t* CLAP_ABI emptyInGet (const clap_input_events_t*, uint32_t) { return nullptr; }
bool CLAP_ABI strictOutPush (const clap_output_events_t* list, const clap_event_header_t* h)
{
    auto* ctx = static_cast<StrictHostCtx*> (list->ctx);
    if (!ctx || !h) return false;
    if (h->time < ctx->lastOutTime)
    {
        std::fprintf (stderr, "FAIL: out_events non-monotonic time (%u < %u)!\n", h->time, ctx->lastOutTime);
        std::abort();
    }
    ctx->lastOutTime = h->time;
    if (h->space_id == CLAP_CORE_EVENT_SPACE_ID)
    {
        if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN)
            ctx->openGesture = reinterpret_cast<const clap_event_param_gesture_t*> (h)->param_id;
        else if (h->type == CLAP_EVENT_PARAM_GESTURE_END)
            ctx->openGesture = CLAP_INVALID_ID;
        else if (h->type == CLAP_EVENT_PARAM_VALUE)
        {
            ++ctx->outParamValues;
            const auto* pv = reinterpret_cast<const clap_event_param_value_t*> (h);
            if (ctx->openGesture != pv->param_id)
            {
                ++ctx->bareParamValues;
                std::fprintf (stderr, "FAIL: bare CLAP_EVENT_PARAM_VALUE without gesture (id=%u)!\n", pv->param_id);
                std::abort();
            }
        }
    }
    return true;
}

struct MemStream
{
    std::vector<uint8_t> data;
    size_t readPos = 0;

    static int64_t CLAP_ABI write (const clap_ostream_t* s, const void* buf, uint64_t size)
    {
        auto* self = static_cast<MemStream*> (s->ctx);
        const auto* b = static_cast<const uint8_t*> (buf);
        self->data.insert (self->data.end(), b, b + size);
        return int64_t (size);
    }

    static int64_t CLAP_ABI read (const clap_istream_t* s, void* buf, uint64_t size)
    {
        auto* self = static_cast<MemStream*> (s->ctx);
        size_t avail = (self->readPos < self->data.size()) ? (self->data.size() - self->readPos) : 0;
        size_t n = avail < size ? avail : size_t (size);
        if (n > 0)
        {
            std::memcpy (buf, self->data.data() + self->readPos, n);
            self->readPos += n;
        }
        return int64_t (n);
    }
};

void writePpm (const std::string& path, const uint32_t* argb, int w, int h)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (!f) return;
    std::fprintf (f, "P6\n%d %d\n255\n", w, h);
    std::vector<uint8_t> row (size_t (w) * 3);
    for (int y = 0; y < h; ++y)
    {
        const uint32_t* src = argb + size_t (y) * size_t (w);
        for (int x = 0; x < w; ++x)
        {
            const uint32_t p = src[x];
            row[size_t (x) * 3 + 0] = uint8_t ((p >> 16) & 0xFFu);
            row[size_t (x) * 3 + 1] = uint8_t ((p >> 8) & 0xFFu);
            row[size_t (x) * 3 + 2] = uint8_t (p & 0xFFu);
        }
        std::fwrite (row.data(), 1, row.size(), f);
    }
    std::fclose (f);
}

std::string resolveBinaryPath (const std::string& clapPath, std::string& baseOut)
{
    size_t slash = clapPath.find_last_of ("/\\");
    std::string base = (slash == std::string::npos) ? clapPath : clapPath.substr (slash + 1);
    if (base.size() > 5 && base.substr (base.size() - 5) == ".clap")
        base = base.substr (0, base.size() - 5);
    baseOut = base;
#ifdef __APPLE__
    return clapPath + "/Contents/MacOS/" + base;
#else
    return clapPath;
#endif
}

// Reports a host refuses ------------------------------------------------------------------------------------------
// A host whose output queue is full refuses a try_push, and hosts flush an inactive plug-in. What it refused is sent
// again at the next process() or flush (a button's release as 0, recordable), and the plug-in asks to be run again:
// request_process when active, request_flush when inactive. An inactive flush with no output queue asks for nothing
// (a host answering it with another such flush would loop).

int reportFailures = 0;
#define EXPECT(c) do { if (! (c)) { ++reportFailures; std::fprintf (stderr, "FAIL: %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

// The host's output queue: it takes values and gestures, or refuses every event (refuseAll) or one parameter's.
struct ReportOut
{
    struct Value { clap_id id; double value; uint32_t flags, time; };
    clap_id rejected = CLAP_INVALID_ID;
    bool refuseAll = false;
    std::vector<Value> values;
    static bool CLAP_ABI push (const clap_output_events_t* l, const clap_event_header_t* h)
    {
        auto* self = static_cast<ReportOut*> (l->ctx);
        if (self->refuseAll)
            return false;
        if (h->space_id != CLAP_CORE_EVENT_SPACE_ID)
            return true;
        if (h->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* v = reinterpret_cast<const clap_event_param_value_t*> (h);
            if (v->param_id == self->rejected)
                return false;
            self->values.push_back ({ v->param_id, v->value, h->flags, h->time });
        }
        else if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || h->type == CLAP_EVENT_PARAM_GESTURE_END)
            return reinterpret_cast<const clap_event_param_gesture_t*> (h)->param_id != self->rejected;
        return true;
    }
    clap_output_events_t list { this, push };
    int count (clap_id id, double value) const
    {
        int n = 0;
        for (const auto& v : values)
            n += v.id == id && v.value == value;
        return n;
    }
};

struct ParamEvents
{
    std::vector<clap_event_param_value_t> list;
    static uint32_t CLAP_ABI size (const clap_input_events_t* l) { return uint32_t (static_cast<const ParamEvents*> (l->ctx)->list.size()); }
    static const clap_event_header_t* CLAP_ABI get (const clap_input_events_t* l, uint32_t i)
    {
        return &static_cast<const ParamEvents*> (l->ctx)->list[i].header;
    }
    clap_input_events_t in { this, size, get };
    void param (uint32_t time, clap_id id, double value)
    {
        clap_event_param_value_t e {};
        e.header = { sizeof (e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        e.param_id = id;
        e.note_id = -1, e.port_index = -1, e.channel = -1, e.key = -1;
        e.value = value;
        list.push_back (e);
    }
};

// One instance on its own strict host, active and processing, stopped transport.
struct ReportPlugin
{
    StrictHostCtx ctx {};
    clap_host_t host { CLAP_VERSION, &ctx, "hdslave-strict-host", "hdslave", "", "1.0.0",
                       hostGetExtension, hostRequestRestart, hostRequestProcess, hostRequestCallback };
    const clap_plugin_t* plug = nullptr;
    const clap_plugin_params_t* params = nullptr;
    bool active = false;
    ReportPlugin (const clap_plugin_factory_t* factory, const char* id)
    {
        ctx.expectedHost = &host;
        plug = factory->create_plugin (factory, &host, id);
        EXPECT (plug && plug->init (plug));
        params = plug ? static_cast<const clap_plugin_params_t*> (plug->get_extension (plug, CLAP_EXT_PARAMS)) : nullptr;
        EXPECT (params != nullptr);
        activate();
    }
    ReportPlugin (const ReportPlugin&) = delete;
    ~ReportPlugin()
    {
        if (! plug) return;
        deactivate();
        plug->destroy (plug);
    }
    bool ok() const { return plug && params; }
    void activate()
    {
        active = plug->activate (plug, 48000.0, 1, 512) && plug->start_processing (plug);
        EXPECT (active);
    }
    void deactivate()
    {
        if (! active) return;
        plug->stop_processing (plug);
        plug->deactivate (plug);
        active = false;
    }
    clap_id id (const char* name) const
    {
        for (uint32_t i = 0; i < params->count (plug); ++i)
        {
            clap_param_info_t info {};
            if (params->get_info (plug, i, &info) && std::strcmp (info.name, name) == 0)
                return info.id;
        }
        ++reportFailures;
        std::fprintf (stderr, "FAIL: no parameter named %s\n", name);
        return CLAP_INVALID_ID;
    }
    double value (clap_id id) const
    {
        double v = -1.0;
        params->get_value (plug, id, &v);
        return v;
    }
    // `frames` (a multiple of 256) in blocks of 256: the events go to the first block. Appends the left channel.
    void process (uint32_t frames, std::vector<float>& heard, const ParamEvents* events, ReportOut& out)
    {
        static ParamEvents none;
        float l[256], r[256];
        float* outs[2] = { l, r };
        clap_audio_buffer_t buffer { outs, nullptr, 2, 0, 0 };
        for (uint32_t done = 0; done < frames; done += 256)
        {
            clap_process_t proc {};
            proc.steady_time = -1;
            proc.frames_count = 256;
            proc.audio_outputs = &buffer;
            proc.audio_outputs_count = 1;
            proc.in_events = done == 0 && events ? &events->in : &none.in;
            proc.out_events = &out.list;
            plug->process (plug, &proc);
            heard.insert (heard.end(), l, l + 256);
        }
    }
    void flush (const ParamEvents* events, ReportOut* out)
    {
        static ParamEvents none;
        params->flush (plug, events ? &events->in : &none.in, out ? &out->list : nullptr);
    }
    // Steps told apart by their level: a Trigger shows which step the sequence is on.
    void levelSteps()
    {
        ParamEvents e;
        for (int s = 1; s <= 8; ++s)
            e.param (0, id (("Velocity " + std::to_string (s)).c_str()), s / 8.0);
        ReportOut out;
        std::vector<float> ignored;
        process (256, ignored, &e, out);
    }
};

float peakOf (const std::vector<float>& x)
{
    float m = 0.0f;
    for (float v : x)
        m = std::max (m, std::fabs (v));
    return m;
}

// A button's release the host refused, or that had no queue to go to (a flush without one), is sent again at the next
// process() or flush, once, as 0 with the same flags; the plug-in asks to be run. The retry never presses again: the
// output is the same, to the bit, as when the release is taken at once.
void testButtonReleaseRetry (const clap_plugin_factory_t* factory, const char* pluginId)
{
    enum class First { process, flush, noOutput };
    for (const char* name : { "Trigger", "Advance" })
        for (First first : { First::process, First::flush, First::noOutput })
        {
            std::vector<float> heard[2];
            for (int refuse = 0; refuse < 2; ++refuse)
            {
                ReportPlugin a (factory, pluginId);
                if (! a.ok()) return;
                a.levelSteps();
                const clap_id button = a.id (name), trigger = a.id ("Trigger");
                ReportOut out;
                if (refuse)
                    out.rejected = button;
                ParamEvents press;
                press.param (first == First::process ? 17 : 0, button, 1.0);
                const int requestsBefore = a.ctx.processRequests;
                if (first == First::process)
                    a.process (256, heard[refuse], &press, out);
                else
                    a.flush (&press, first == First::noOutput ? nullptr : &out);
                if (refuse || first == First::noOutput)
                    EXPECT (a.ctx.processRequests > requestsBefore); // the release waits: run again
                a.process (256, heard[refuse], nullptr, out); // a refusing host still refuses: the release waits on
                if (refuse)
                {
                    EXPECT (out.count (button, 0.0) == 0);
                    out.rejected = CLAP_INVALID_ID;
                }
                a.flush (nullptr, &out); // the host has room
                EXPECT (out.count (button, 0.0) == 1);
                const uint32_t at = ! refuse && first == First::process ? 17u : 0u;
                for (const auto& v : out.values)
                    if (v.id == button && v.value == 0.0)
                        EXPECT (v.flags == 0 && v.time == at); // recordable, as when taken at once
                a.process (4864, heard[refuse], nullptr, out);
                ParamEvents again;
                again.param (0, trigger, 1.0); // the step it is on
                a.process (4864, heard[refuse], &again, out);
                EXPECT (out.count (button, 0.0) == (button == trigger ? 2 : 1)); // the retried release went once
                EXPECT (a.value (button) == 0.0);
            }
            EXPECT (heard[0] == heard[1]);
            EXPECT (peakOf (heard[1]) > 0.01f);
        }
}

// A button pressed through a flush while inactive does nothing, then or later (the engine is not running), but reports
// itself released as it does when active, so a host's copy never stays pressed. Refused, the release waits for the
// next flush, which the plug-in asks for. A value below 0.5 is no press, and nothing is reported.
void testInactiveButtonRelease (const clap_plugin_factory_t* factory, const char* pluginId)
{
    for (const char* name : { "Trigger", "Advance" })
        for (bool refuse : { false, true })
        {
            std::vector<float> heard[2];
            for (int pressed = 0; pressed < 2; ++pressed)
            {
                ReportPlugin a (factory, pluginId);
                if (! a.ok()) return;
                a.levelSteps();
                const clap_id button = a.id (name), trigger = a.id ("Trigger");
                a.deactivate();
                ReportOut out;
                if (refuse)
                    out.rejected = button;
                ParamEvents press;
                if (pressed)
                    press.param (0, button, 1.0);
                const int flushesBefore = a.ctx.flushRequests;
                a.flush (&press, &out);
                if (refuse && pressed)
                    EXPECT (a.ctx.flushRequests > flushesBefore && out.values.empty()); // refused: flush again
                out.rejected = CLAP_INVALID_ID;
                a.flush (nullptr, &out);
                EXPECT (out.count (button, 0.0) == pressed);
                for (const auto& v : out.values)
                    EXPECT (v.flags == 0 && v.time == 0);
                ParamEvents soft;
                soft.param (0, button, 0.25);
                ReportOut quiet;
                a.flush (&soft, &quiet);
                EXPECT (quiet.values.empty() && a.value (button) == 0.0);
                a.activate();
                ParamEvents again;
                again.param (0, trigger, 1.0); // the step it is on
                a.process (4864, heard[pressed], nullptr, out);
                a.process (4864, heard[pressed], &again, out);
                EXPECT (out.count (button, 0.0) == pressed + (button == trigger ? 1 : 0));
            }
            EXPECT (heard[0] == heard[1]); // the inactive press did not act, then or later
            EXPECT (peakOf (heard[1]) > 0.01f);
        }
}

// An inactive flush with no output queue keeps what waits (a refused release, an inactive press's release) and asks
// for no flush from inside it. The next flush with a queue sends each once.
void testNullFlushNoLoop (const clap_plugin_factory_t* factory, const char* pluginId)
{
    ReportPlugin a (factory, pluginId);
    if (! a.ok()) return;
    const clap_id trigger = a.id ("Trigger"), advance = a.id ("Advance");
    ReportOut out;
    out.rejected = trigger;
    ParamEvents press, pressAdvance;
    press.param (0, trigger, 1.0);
    pressAdvance.param (0, advance, 1.0);
    std::vector<float> heard;
    a.process (256, heard, &press, out);
    a.deactivate();
    const int before = a.ctx.flushRequests;
    a.flush (nullptr, nullptr);
    a.flush (&pressAdvance, nullptr);
    EXPECT (a.ctx.flushRequests == before);
    out.rejected = CLAP_INVALID_ID;
    a.flush (nullptr, &out);
    EXPECT (out.count (trigger, 0.0) == 1 && out.count (advance, 0.0) == 1);
    a.flush (nullptr, &out);
    EXPECT (out.values.size() == 2 && a.ctx.flushRequests == before); // nothing sent twice, nothing more asked
}

// The plug-in inside the desktop shell (its entry is exported beside clap_entry on macOS): a value its Melodee page
// set that the host refuses is kept and sent again (once, the latest), and the plug-in asks to be run again; with no
// queue, an inactive flush keeps it and asks for nothing.
void testScreenReportRetry (const clap_plugin_entry_t* inner, const char* path, const char* pluginId)
{
    if (! inner || ! inner->init (path))
    {
        std::printf ("SKIP  page report tests: the inner plug-in's entry is not exported here\n");
        return;
    }
    const auto* factory = static_cast<const clap_plugin_factory_t*> (inner->get_factory (CLAP_PLUGIN_FACTORY_ID));
    EXPECT (factory != nullptr);
    if (! factory) return;
    for (bool active : { true, false })
    {
        ReportPlugin a (factory, pluginId);
        if (! a.ok()) return;
        const auto* screen = static_cast<const melodee_screen_t*> (a.plug->get_extension (a.plug, MELODEE_SCREEN_CLAP));
        EXPECT (screen != nullptr);
        if (! screen) return;
        if (! active)
            a.deactivate();
        // The VCO group's second row, edited with the wheel: whichever value moved.
        std::vector<double> before;
        for (uint32_t i = 0; i < a.params->count (a.plug); ++i)
        {
            clap_param_info_t info {};
            a.params->get_info (a.plug, i, &info);
            before.push_back (a.value (info.id));
        }
        auto in = [&] (uint32_t kind, int value) { melodee_screen_input_t e { kind, value, 0 }; return screen->input (a.plug, &e); };
        EXPECT (in (MELODEE_SCREEN_STEP, 1) && in (MELODEE_SCREEN_WHEEL, 1) && in (MELODEE_SCREEN_PUSH, 0) && in (MELODEE_SCREEN_WHEEL, 16));
        clap_id edited = CLAP_INVALID_ID;
        int moved = 0;
        for (uint32_t i = 0; i < a.params->count (a.plug); ++i)
        {
            clap_param_info_t info {};
            a.params->get_info (a.plug, i, &info);
            if (a.value (info.id) != before[i])
                edited = info.id, ++moved;
        }
        EXPECT (moved == 1);
        const double first = a.value (edited);
        ReportOut out;
        out.rejected = edited;
        std::vector<float> heard;
        auto callback = [&] {
            if (active) a.process (256, heard, nullptr, out);
            else a.flush (nullptr, &out);
        };
        const int processBefore = a.ctx.processRequests, flushesBefore = a.ctx.flushRequests;
        callback();
        EXPECT (active ? a.ctx.processRequests > processBefore : a.ctx.flushRequests > flushesBefore);
        EXPECT (out.values.empty());
        EXPECT (in (MELODEE_SCREEN_WHEEL, 16)); // moved again while it waits: the latest goes
        const double latest = a.value (edited);
        EXPECT (latest != first);
        if (! active)
        {
            const int flushesNow = a.ctx.flushRequests;
            a.flush (nullptr, nullptr);
            EXPECT (a.ctx.flushRequests == flushesNow); // no queue: it waits, nothing asked
        }
        out.rejected = CLAP_INVALID_ID;
        callback();
        EXPECT (out.values.size() == 1 && out.count (edited, latest) == 1);
        // The page's edit and the host's own value of that parameter in one call: the host's is the newer, so the page's
        // is not told after it. Another parameter's value, or a button's press, leaves the page's report be.
        auto hosts = [&] (clap_id id, double value) {
            ParamEvents e;
            e.param (0, id, value);
            out.values.clear();
            if (active) a.process (256, heard, &e, out);
            else a.flush (&e, &out);
        };
        EXPECT (in (MELODEE_SCREEN_WHEEL, -16));
        const double page = a.value (edited);
        hosts (edited, latest);
        EXPECT (a.value (edited) == latest && page != latest && out.count (edited, page) == 0);
        callback();
        EXPECT (out.count (edited, page) == 0);
        const clap_id another = a.id (edited == a.id ("Cutoff") ? "Volume" : "Cutoff"), trigger = a.id ("Trigger");
        EXPECT (in (MELODEE_SCREEN_WHEEL, -16));
        hosts (another, a.value (another));
        EXPECT (out.count (edited, a.value (edited)) == 1);
        EXPECT (in (MELODEE_SCREEN_WHEEL, 16));
        hosts (trigger, 1.0);
        EXPECT (out.count (edited, a.value (edited)) == 1 && out.count (trigger, 0.0) == 1);
    }
    inner->deinit();
}

// Stop, and Run switched off, end a step's Ratchet hits with the sequence: the hit sounding rings out, none follows.
void testRatchetStops (const clap_plugin_factory_t* factory, const char* pluginId)
{
    constexpr uint32_t block = 128, stopAt = 106 * block; // 1,568 frames into the second step (eighths: 12,000 frames)
    for (int how = 0; how < 3; ++how) // Stop; Run off; neither (its Ratchet hits come 3,000 frames apart)
    {
        ReportPlugin a (factory, pluginId);
        if (! a.ok()) return;
        ParamEvents patch, runOff, none;
        for (uint32_t i = 0; i < a.params->count (a.plug); ++i) // from the parameters' defaults, not the opening preset
        {
            clap_param_info_t info {};
            if (a.params->get_info (a.plug, i, &info) && (info.flags & CLAP_PARAM_IS_READONLY) == 0)
                patch.param (0, info.id, info.default_value);
        }
        for (int s = 1; s <= 8; ++s)
            patch.param (0, a.id (("Velocity " + std::to_string (s)).c_str()), 1.0);
        const clap_id clockDiv = a.id ("Clock Div"), ratchet = a.id ("Ratchet");
        char text[64] = {};
        for (int v = 0; v < 16; ++v)
            if (a.params->value_to_text (a.plug, clockDiv, v, text, sizeof (text)) && std::strcmp (text, "1/8") == 0)
                patch.param (0, clockDiv, v);
        double four = -1.0;
        for (int v = 1; v <= 4; ++v)
            if (a.params->value_to_text (a.plug, ratchet, v, text, sizeof (text)) && std::strchr (text, '4') != nullptr)
                four = v;
        EXPECT (four > 0.0);
        patch.param (0, ratchet, four);
        patch.param (0, a.id ("Run"), 1.0);
        patch.param (0, a.id ("VCA Decay"), 0.0);
        runOff.param (0, a.id ("Run"), 0.0);
        ReportOut out;
        std::vector<float> l;
        for (uint32_t at = 0; at < 48000; at += block)
        {
            float left[block] {}, right[block] {};
            float* outs[2] = { left, right };
            clap_audio_buffer_t buffer { outs, nullptr, 2, 0, 0 };
            clap_event_transport_t t {};
            t.header = { sizeof (t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
            t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
            if (how != 0 || at < stopAt) t.flags |= CLAP_TRANSPORT_IS_PLAYING;
            t.tempo = 120.0;
            t.song_pos_beats = (clap_beattime) std::llround ((double) at / 24000.0 * (double) CLAP_BEATTIME_FACTOR);
            clap_process_t proc {};
            proc.steady_time = at;
            proc.frames_count = block;
            proc.transport = &t;
            proc.audio_outputs = &buffer;
            proc.audio_outputs_count = 1;
            proc.in_events = at == 0 ? &patch.in : how == 1 && at == stopAt ? &runOff.in : &none.in;
            proc.out_events = &out.list;
            a.plug->process (a.plug, &proc);
            l.insert (l.end(), left, left + block);
        }
        // Loud frames after the sounding hit has rung out (its decay is at its shortest): only a further hit makes them.
        const float late = peakOf ({ l.begin() + stopAt + 1000, l.end() });
        EXPECT (peakOf (l) > 0.01f);
        EXPECT (how == 2 ? late > 0.01f : late < 1e-4f);
    }
}

bool testReports (const clap_plugin_factory_t* factory, const clap_plugin_entry_t* inner, const char* path, const char* pluginId)
{
    reportFailures = 0;
    testButtonReleaseRetry (factory, pluginId);
    testInactiveButtonRelease (factory, pluginId);
    testNullFlushNoLoop (factory, pluginId);
    testRatchetStops (factory, pluginId);
    testScreenReportRetry (inner, path, pluginId);
    return reportFailures == 0;
}

// What a test block told the host, passed on to the strict host's checks: its values, and its gestures, each
// begun once and ended once.
struct ToldHost
{
    StrictHostCtx* ctx;
    std::vector<std::pair<clap_id, double>> values;
    std::set<clap_id> open;
    bool unpaired = false;
    static bool CLAP_ABI push (const clap_output_events_t* list, const clap_event_header_t* h)
    {
        auto* self = static_cast<ToldHost*> (list->ctx);
        if (h && h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* pv = reinterpret_cast<const clap_event_param_value_t*> (h);
            self->values.emplace_back (pv->param_id, pv->value);
        }
        if (h && h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN)
            self->unpaired |= !self->open.insert (reinterpret_cast<const clap_event_param_gesture_t*> (h)->param_id).second;
        if (h && h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_GESTURE_END)
            self->unpaired |= self->open.erase (reinterpret_cast<const clap_event_param_gesture_t*> (h)->param_id) == 0;
        const clap_output_events_t strict { self->ctx, strictOutPush };
        return strictOutPush (&strict, h);
    }
};

// A panel edit still queued (no block or flush has taken it yet) when a state or a preset loads is dropped: neither
// applied over the load nor told to the host. That holds for a state with or without the desktop header, the panel's
// preset pick, the host's preset load, and a flush while inactive. An edit made after the load lands, and so does one
// queued before a load that fails. A drag held across a load does not write its old value back, and every gesture
// the host was told of ends.
bool testQueuedPanelEdits (const clap_plugin_t* plug, const hdslave_desktop_debug_api_t* dbg, StrictHostCtx& ctx,
                           uint32_t gw, uint32_t gh)
{
    const auto* params = static_cast<const clap_plugin_params_t*> (plug->get_extension (plug, CLAP_EXT_PARAMS));
    const auto* state = static_cast<const clap_plugin_state_t*> (plug->get_extension (plug, CLAP_EXT_STATE));
    const auto* presetLoad = static_cast<const clap_plugin_preset_load_t*> (plug->get_extension (plug, CLAP_EXT_PRESET_LOAD));
    if (!params || !state || dbg->version < 2 || !dbg->panel_set || !dbg->preset_key || !dbg->ui_hover_param)
    {
        std::fprintf (stderr, "FAIL: no panel_set test hook\n");
        return false;
    }
    // Parameters the panel can set to either end of their range.
    std::vector<clap_param_info_t> usable;
    for (uint32_t i = 0; i < params->count (plug); ++i)
    {
        clap_param_info_t info {};
        if (params->get_info (plug, i, &info) && (info.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0
            && (info.flags & (CLAP_PARAM_IS_READONLY | CLAP_PARAM_IS_HIDDEN)) == 0 && info.max_value > info.min_value)
            usable.push_back (info);
    }
    if (usable.empty())
    {
        std::fprintf (stderr, "FAIL: no parameter for the queued-edit test\n");
        return false;
    }
    auto value = [&] (const clap_param_info_t& p) { double v = 0.0; params->get_value (plug, p.id, &v); return v; };
    auto other = [] (const clap_param_info_t& p, double v) { return v - p.min_value < p.max_value - v ? p.max_value : p.min_value; };
    auto same = [] (const clap_param_info_t& p, double a, double b) { return std::fabs (a - b) <= 1.0e-6 * (p.max_value - p.min_value); };
    float inL[256] {}, inR[256] {}, outL[256] {}, outR[256] {};
    float* inPtrs[2] = { inL, inR };
    float* outPtrs[2] = { outL, outR };
    clap_audio_buffer_t inBuf { inPtrs, nullptr, 2, 0, 0 };
    clap_audio_buffer_t outBuf { outPtrs, nullptr, 2, 0, 0 };
    clap_input_events_t none { nullptr, emptyInSize, emptyInGet };
    ToldHost told { &ctx, {} };
    clap_output_events_t out { &told, ToldHost::push };
    int64_t steady = 1 << 20;
    auto block = [&] {
        ctx.lastOutTime = 0;
        told.values.clear();
        clap_process_t proc {};
        proc.steady_time = steady;
        steady += 256;
        proc.frames_count = 256;
        proc.audio_inputs = &inBuf;
        proc.audio_inputs_count = 1;
        proc.audio_outputs = &outBuf;
        proc.audio_outputs_count = 1;
        proc.in_events = &none;
        proc.out_events = &out;
        plug->process (plug, &proc);
        if (plug->on_main_thread) plug->on_main_thread (plug);
    };
    auto flush = [&] {
        ctx.lastOutTime = 0;
        told.values.clear();
        params->flush (plug, &none, &out);
    };
    auto save = [&] { MemStream m; clap_ostream_t os { &m, MemStream::write }; state->save (plug, &os); return m; };
    auto load = [&] (MemStream m) { m.readPos = 0; clap_istream_t is { &m, MemStream::read }; return state->load (plug, &is); };
    // The plug-in's own state inside the desktop one (an MPC state): after "HDSD", a version and its size.
    auto innerOf = [] (const MemStream& m) {
        MemStream inner;
        uint32_t size = 0;
        if (m.data.size() >= 12 && std::memcmp (m.data.data(), "HDSD", 4) == 0)
        {
            std::memcpy (&size, m.data.data() + 8, 4);
            if (m.data.size() >= size_t (12) + size)
                inner.data.assign (m.data.begin() + 12, m.data.begin() + 12 + long (size));
        }
        return inner;
    };
    auto toldHost = [&] (const clap_param_info_t& p, double v) {
        for (const auto& [id, told] : told.values)
            if (id == p.id && std::fabs (told - v) <= 1.0e-6 * (p.max_value - p.min_value)) return true;
        return false;
    };
    bool ok = true;
    auto check = [&] (bool c, const char* what, const clap_param_info_t& p) {
        if (!c) std::fprintf (stderr, "FAIL: %s (%s)\n", what, p.name);
        ok = ok && c;
    };
    // Dropped: the value is the loaded one, and the host was not told the edit.
    auto dropped = [&] (const clap_param_info_t& p, double loaded, double edit, const char* what) {
        check (same (p, value (p), loaded) && !toldHost (p, edit), what, p);
        check (told.open.empty() && !told.unpaired, "a gesture left open", p);
    };
    // Landed: the value is the edit's, and the host was told it.
    auto landed = [&] (const clap_param_info_t& p, double edit, const char* what) {
        check (same (p, value (p), edit) && toldHost (p, edit), what, p);
        check (told.open.empty() && !told.unpaired, "a gesture left open", p);
    };

    // States, with and without the desktop header, and one that fails to load.
    const auto& info = usable.front();
    block();
    const double kept = value (info);
    const MemStream saved = save();
    dbg->panel_set (plug, info.id, other (info, kept));
    check (load (saved), "state load", info);
    block();
    dropped (info, kept, other (info, kept), "a panel edit queued before a state load was not dropped");
    dbg->panel_set (plug, info.id, other (info, kept));
    block();
    landed (info, other (info, kept), "a panel edit made after a state load did not land");
    const MemStream inner = innerOf (saved);
    check (!inner.data.empty(), "no plug-in state inside the desktop state", info);
    dbg->panel_set (plug, info.id, other (info, kept));
    check (load (inner), "state load without the desktop header", info);
    block();
    dropped (info, kept, other (info, kept), "a panel edit queued before a state load without the desktop header was not dropped");
    MemStream junk;
    junk.data.assign (64, 0x5a);
    dbg->panel_set (plug, info.id, other (info, kept));
    check (!load (junk), "a state of junk loaded", info);
    block();
    landed (info, other (info, kept), "a panel edit queued before a state load that failed was dropped");

    // Presets: the panel's pick, the host's load, and a host load that fails.
    if (dbg->preset_count (plug) > 0)
    {
        // A parameter the preset sets: a sound may keep some as they are (Reverie's keeps its chord section).
        const clap_param_info_t* set = nullptr;
        double preset = 0.0;
        for (const auto& p : usable)
        {
            check (dbg->preset_load (plug, 0), "preset load", p);
            block();
            preset = value (p);
            dbg->panel_set (plug, p.id, other (p, preset));
            block();
            check (dbg->preset_load (plug, 0), "preset load", p);
            block();
            if (same (p, value (p), preset))
            {
                set = &p;
                break;
            }
        }
        if (!set)
            check (false, "no parameter the first preset sets", info);
        else
        {
            dbg->panel_set (plug, set->id, other (*set, preset));
            check (dbg->preset_load (plug, 0), "preset load", *set);
            block();
            dropped (*set, preset, other (*set, preset), "a panel edit queued before a panel preset pick was not dropped");
            dbg->panel_set (plug, set->id, other (*set, preset));
            block();
            landed (*set, other (*set, preset), "a panel edit made after a preset pick did not land");
            const char* key = dbg->preset_key (plug, 0);
            check (presetLoad != nullptr && key != nullptr, "no preset-load extension or key", *set);
            if (presetLoad && key)
            {
                dbg->panel_set (plug, set->id, other (*set, preset));
                check (presetLoad->from_location (plug, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key), "host preset load", *set);
                block();
                dropped (*set, preset, other (*set, preset), "a panel edit queued before a host preset load was not dropped");
                dbg->panel_set (plug, set->id, other (*set, preset));
                check (!presetLoad->from_location (plug, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, "no such preset"),
                       "an unknown preset loaded", *set);
                block();
                landed (*set, other (*set, preset), "a panel edit queued before a preset load that failed was dropped");
            }
        }
    }

    // A drag held across a load (each kind): its next move does not write a value worked out from before the load.
    int dragged = 0;
    if (gw > 0 && gh > 0 && dbg->ui_open (plug))
    {
        int pw = 0, ph = 0;
        dbg->ui_render (plug, int (gw), int (gh), 1, &pw, &ph);
        const clap_param_info_t* knob = nullptr;
        float kx = 0.0f, ky = 0.0f;
        for (int y = 40; y < int (gh) && !knob; y += 6)
            for (int x = 4; x < int (gw) && !knob; x += 6)
            {
                dbg->ui_mouse (plug, 1, float (x), float (y), 0, 0, 0.0f, 0);
                const clap_id id = dbg->ui_hover_param (plug);
                for (const auto& p : usable)
                    if (id != CLAP_INVALID_ID && p.id == id && (p.flags & CLAP_PARAM_IS_STEPPED) == 0)
                        knob = &p, kx = float (x), ky = float (y);
            }
        const char* key = dbg->preset_key (plug, 0);
        const char* kinds[4] = { "a state load", "a state load without the desktop header", "a panel preset pick",
                                 "a host preset load" };
        for (int kind = 0; knob && kind < 4; ++kind)
        {
            if (kind >= 2 && (dbg->preset_count (plug) == 0 || (kind == 3 && (!presetLoad || !key))))
                continue;
            dbg->panel_set (plug, knob->id, 0.5 * (knob->min_value + knob->max_value));
            block();
            const double mid = value (*knob);
            const MemStream before = save();
            dbg->ui_mouse (plug, 0, kx, ky, 0, 0, 0.0f, 1);
            dbg->ui_mouse (plug, 1, kx, ky - 30.0f, 0, 0, 0.0f, 1);
            block();
            dragged += !same (*knob, value (*knob), mid);
            bool loadedOk = false;
            if (kind == 0) loadedOk = load (before);
            else if (kind == 1) loadedOk = load (innerOf (before));
            else if (kind == 2) loadedOk = dbg->preset_load (plug, 0);
            else loadedOk = presetLoad->from_location (plug, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key);
            check (loadedOk, kinds[kind], *knob);
            block();
            const double loaded = value (*knob);
            dbg->ui_mouse (plug, 1, kx, ky - 60.0f, 0, 0, 0.0f, 1);
            block();
            if (!same (*knob, value (*knob), loaded))
                std::fprintf (stderr, "FAIL: a drag held across %s wrote over it (%s)\n", kinds[kind], knob->name), ok = false;
            dbg->ui_mouse (plug, 2, kx, ky - 60.0f, 0, 0, 0.0f, 1);
            block();
            if (!same (*knob, value (*knob), loaded))
                std::fprintf (stderr, "FAIL: a drag let go after %s wrote over it (%s)\n", kinds[kind], knob->name), ok = false;
            check (told.open.empty() && !told.unpaired, "a drag's gesture left open or ended twice", *knob);
        }
        dbg->ui_close (plug);
    }
    check (dragged >= 2, "no panel control the test could drag", info);

    // Inactive: a flush takes the queue.
    plug->stop_processing (plug);
    plug->deactivate (plug);
    const double before = value (info);
    const MemStream saved2 = save();
    dbg->panel_set (plug, info.id, other (info, before));
    check (load (saved2), "state load", info);
    flush();
    dropped (info, before, other (info, before), "a panel edit queued before a state load was not dropped by a flush");
    dbg->panel_set (plug, info.id, other (info, before));
    flush();
    landed (info, other (info, before), "a panel edit made after a state load did not land at a flush");
    check (plug->activate (plug, 48000.0, 1, 512) && plug->start_processing (plug), "activate again", info);
    if (ok)
        std::printf ("ok    a panel edit queued before a state or preset load is dropped; one after it, or before a "
                     "failed load, lands; a drag held across a load stops\n");
    return ok;
}

// The panel's preset selector names what plays as far as the panel can tell (0.6.0): a new Anvil's opening patch
// (HYPNOTIK, the first preset), a preset the panel or the host's browser loaded, and none once a saved state loads (a
// project), whatever it named before. A refused preset key or a state that does not load changes nothing.
bool testPresetSelector (const clap_plugin_factory_t* factory, const clap_host_t* host, const char* pluginId)
{
    const clap_plugin_t* plug = factory->create_plugin (factory, host, pluginId);
    if (!plug || !plug->init (plug))
    {
        std::fprintf (stderr, "FAIL: preset selector: create/init failed\n");
        return false;
    }
    const auto* dbg = static_cast<const hdslave_desktop_debug_api_t*> (plug->get_extension (plug, "com.hdslave.desktop.debug/1"));
    const auto* state = static_cast<const clap_plugin_state_t*> (plug->get_extension (plug, CLAP_EXT_STATE));
    const auto* presetLoad = static_cast<const clap_plugin_preset_load_t*> (plug->get_extension (plug, CLAP_EXT_PRESET_LOAD));
    bool ok = dbg != nullptr && dbg->version >= 3 && dbg->preset_current != nullptr && state != nullptr && presetLoad != nullptr;
    if (!ok)
        std::fprintf (stderr, "FAIL: preset selector: no debug API v3, state or preset-load extension\n");
    const auto expect = [&] (bool c, const char* what) {
        if (!c)
        {
            std::fprintf (stderr, "FAIL: preset selector: %s\n", what);
            ok = false;
        }
    };
    const auto hostLoad = [&] (const char* key) {
        return presetLoad->from_location (plug, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key);
    };
    if (ok)
    {
        expect (dbg->preset_current (plug) == 0, "a new Anvil does not name its opening patch, HYPNOTIK");
        expect (hostLoad ("gel") && dbg->preset_current (plug) == 10, "the host's load of Gel is not named");
        expect (!hostLoad ("kick") && dbg->preset_current (plug) == 10, "a refused key moved the name");
        expect (dbg->preset_load (plug, 3) && dbg->preset_current (plug) == 3, "the panel's pick is not named");
        MemStream saved;
        clap_ostream_t os { &saved, MemStream::write };
        expect (state->save (plug, &os) && saved.data.size() > 12, "state save");
        clap_istream_t is { &saved, MemStream::read };
        expect (state->load (plug, &is) && dbg->preset_current (plug) == -1, "a project's state left a preset named");
        expect (hostLoad ("hypnotik") && dbg->preset_current (plug) == 0, "the host's load of HYPNOTIK is not named");
        // The plug-in's own state, without the desktop envelope (the raw fallback).
        uint32_t innerSize = 0;
        std::memcpy (&innerSize, saved.data.data() + 8, 4);
        MemStream raw;
        raw.data.assign (saved.data.begin() + 12, saved.data.begin() + 12 + std::min<size_t> (innerSize, saved.data.size() - 12));
        clap_istream_t rawIn { &raw, MemStream::read };
        expect (state->load (plug, &rawIn) && dbg->preset_current (plug) == -1, "a raw state left a preset named");
        expect (dbg->preset_load (plug, 12) && dbg->preset_current (plug) == 12, "the panel's pick of Woodblock is not named");
        MemStream junk;
        junk.data = { 'X', 'X', 'X', 'X', 0, 0, 0, 0, 0, 0, 0, 0 };
        clap_istream_t junkIn { &junk, MemStream::read };
        expect (!state->load (plug, &junkIn) && dbg->preset_current (plug) == 12, "a state that did not load moved the name");
    }
    plug->destroy (plug);
    return ok;
}

// The host's own value stands. A panel edit, or a mapped controller, and a value the host sets later in the same block for
// that parameter: the plug-in ends on the host's, so the host must not be told the older one (its knob and readout would
// stay on it). A value set no later than the edit, or another parameter's, leaves the report as it was.
bool testHostValueStands (const clap_plugin_factory_t* factory, const char* pluginId)
{
    bool ok = true;
    auto check = [&] (bool c, const char* what) {
        if (!c) std::fprintf (stderr, "FAIL: the host's value stands: %s\n", what), ok = false;
    };
    StrictHostCtx ctx {};
    clap_host_t host { CLAP_VERSION, &ctx, "hdslave-strict-host", "hdslave", "", "1.0.0",
                       hostGetExtension, hostRequestRestart, hostRequestProcess, hostRequestCallback };
    ctx.expectedHost = &host;
    const clap_plugin_t* plug = factory->create_plugin (factory, &host, pluginId);
    if (!plug || !plug->init (plug)) return false;
    const auto* params = static_cast<const clap_plugin_params_t*> (plug->get_extension (plug, CLAP_EXT_PARAMS));
    const auto* state = static_cast<const clap_plugin_state_t*> (plug->get_extension (plug, CLAP_EXT_STATE));
    const auto* dbg = static_cast<const hdslave_desktop_debug_api_t*> (plug->get_extension (plug, "com.hdslave.desktop.debug/1"));
    if (!params || !state || !dbg || !plug->activate (plug, 48000.0, 1, 512) || !plug->start_processing (plug)) return false;

    // One block: the host's events in, what it is told out.
    union Any { clap_event_header_t header; clap_event_param_value_t param; clap_event_midi_t midi; };
    std::vector<Any> events;
    struct Told
    {
        std::vector<std::pair<clap_id, double>> values;
        int open = 0;
        bool unpaired = false;
        static bool CLAP_ABI push (const clap_output_events_t* l, const clap_event_header_t* h)
        {
            auto* t = static_cast<Told*> (l->ctx);
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) return true;
            if (h->type == CLAP_EVENT_PARAM_VALUE)
            {
                const auto* v = reinterpret_cast<const clap_event_param_value_t*> (h);
                t->values.push_back ({ v->param_id, v->value });
            }
            t->open += (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) - (h->type == CLAP_EVENT_PARAM_GESTURE_END);
            t->unpaired |= t->open < 0 || t->open > 1;
            return true;
        }
    } told;
    auto param = [&] (uint32_t time, clap_id id, double v) {
        Any a;
        std::memset (&a, 0, sizeof (a));
        a.param.header = { sizeof (clap_event_param_value_t), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        a.param.param_id = id;
        a.param.note_id = a.param.port_index = a.param.channel = a.param.key = -1;
        a.param.value = v;
        events.push_back (a);
    };
    constexpr uint8_t cc = 20; // no plug-in here has a use of its own for it
    auto controller = [&] (uint32_t time, uint8_t v) {
        Any a;
        std::memset (&a, 0, sizeof (a));
        a.midi.header = { sizeof (clap_event_midi_t), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 };
        a.midi.data[0] = 0xb0, a.midi.data[1] = cc, a.midi.data[2] = v;
        events.push_back (a);
    };
    auto block = [&] {
        float l[256] {}, r[256] {};
        float* outs[2] = { l, r };
        clap_audio_buffer_t buffer { outs, nullptr, 2, 0, 0 };
        const clap_input_events_t in { &events,
            [] (const clap_input_events_t* e) { return (uint32_t) static_cast<const std::vector<Any>*> (e->ctx)->size(); },
            [] (const clap_input_events_t* e, uint32_t i) { return &(*static_cast<const std::vector<Any>*> (e->ctx))[i].header; } };
        const clap_output_events_t out { &told, Told::push };
        told.values.clear();
        clap_process_t proc {};
        proc.frames_count = 256;
        proc.audio_outputs = &buffer;
        proc.audio_outputs_count = 1;
        proc.in_events = &in;
        proc.out_events = &out;
        plug->process (plug, &proc);
        events.clear();
        check (told.open == 0 && !told.unpaired, "a gesture left open");
    };
    auto value = [&] (clap_id id) { double v = -1.0; params->get_value (plug, id, &v); return v; };
    auto toldOf = [&] (clap_id id) { int n = 0; for (const auto& v : told.values) n += v.first == id; return n; };

    // Two continuous parameters: `a`, which the panel edits, and `b`.
    std::vector<clap_param_info_t> knobs;
    for (uint32_t i = 0; i < params->count (plug); ++i)
    {
        clap_param_info_t info {};
        if (params->get_info (plug, i, &info) && (info.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0
            && (info.flags & (CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_READONLY | CLAP_PARAM_IS_HIDDEN)) == 0)
            knobs.push_back (info);
    }
    if (knobs.size() < 2) return false;
    const clap_param_info_t a = knobs[0], b = knobs[1];
    bool high = false;
    auto edit = [&] { high = !high; dbg->panel_set (plug, a.id, high ? a.max_value : a.min_value); };
    auto mid = [&] (const clap_param_info_t& p, double at) { return p.min_value + at * (p.max_value - p.min_value); };
    auto is = [&] (const clap_param_info_t& p, double v) { return std::fabs (value (p.id) - v) <= 1.0e-6 * (p.max_value - p.min_value); };
    auto lastIsValue = [&] { return !told.values.empty() && std::fabs (told.values.back().second - value (a.id)) <= 1.0e-6 * (a.max_value - a.min_value); };

    edit();
    param (100, a.id, mid (a, 0.4));
    block();
    check (is (a, mid (a, 0.4)) && toldOf (a.id) == 0, "a panel edit, then the host's value in the block");
    edit();
    param (100, b.id, mid (b, 0.4));
    block();
    check (is (b, mid (b, 0.4)) && toldOf (a.id) > 0 && lastIsValue(), "a panel edit, and the host's value of another parameter");
    edit();
    param (0, a.id, mid (a, 0.4));
    block();
    check (toldOf (a.id) == 0 ? is (a, mid (a, 0.4)) : lastIsValue(), "a panel edit, and the host's value on the first frame");

    // A controller mapped to `a`, as a saved project holds it: the last 128 words of the desktop state.
    MemStream saved;
    clap_ostream_t os { &saved, MemStream::write };
    check (state->save (plug, &os) && saved.data.size() > 512, "state save");
    if (saved.data.size() <= 512) return false;
    const uint32_t target = a.id;
    std::memcpy (saved.data.data() + saved.data.size() - 512 + 4 * cc, &target, 4);
    clap_istream_t is2 { &saved, MemStream::read };
    check (state->load (plug, &is2), "state load");
    block();
    controller (10, 127);
    param (100, a.id, mid (a, 0.4));
    block();
    check (is (a, mid (a, 0.4)) && toldOf (a.id) == 0, "a controller, then the host's value in the block");
    param (100, a.id, mid (a, 0.4));
    controller (200, 127);
    block();
    check (is (a, a.max_value) && toldOf (a.id) == 1 && lastIsValue(), "the host's value, then a controller in the block");
    controller (10, 0);
    param (100, b.id, mid (b, 0.6));
    block();
    check (is (a, a.min_value) && toldOf (a.id) == 1 && lastIsValue(), "a controller, and the host's value of another parameter");

    plug->stop_processing (plug);
    plug->deactivate (plug);
    plug->destroy (plug);
    if (ok) std::printf ("ok    the host is not told an older panel or controller value over its own\n");
    return ok;
}

bool testOnePlugin (const std::string& clapPath, const std::string& snapDir)
{
    std::string baseName;
    const std::string binPath = resolveBinaryPath (clapPath, baseName);

#ifdef _WIN32
    HMODULE lib = LoadLibraryA (binPath.c_str());
    if (!lib)
    {
        std::fprintf (stderr, "FAIL: LoadLibrary(%s) failed\n", binPath.c_str());
        return false;
    }
    const auto* entry = reinterpret_cast<const clap_plugin_entry_t*> (GetProcAddress (lib, "clap_entry"));
#else
    void* lib = dlopen (binPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib)
    {
        std::fprintf (stderr, "FAIL: dlopen(%s): %s\n", binPath.c_str(), dlerror());
        return false;
    }
    const auto* entry = reinterpret_cast<const clap_plugin_entry_t*> (dlsym (lib, "clap_entry"));
#endif

    if (!entry || !entry->init (clapPath.c_str()))
    {
        std::fprintf (stderr, "FAIL: entry missing or init failed for %s\n", binPath.c_str());
        return false;
    }

    const auto* factory = static_cast<const clap_plugin_factory_t*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    if (!factory || factory->get_plugin_count (factory) == 0)
    {
        std::fprintf (stderr, "FAIL: no plugins in factory for %s\n", clapPath.c_str());
        return false;
    }

    const auto* desc = factory->get_plugin_descriptor (factory, 0);
    if (!staterescan::stateLoadRescanCheck (factory, desc->id))
    {
        std::fprintf (stderr, "FAIL: %s: the state-load checks above failed\n", desc->id);
        return false;
    }
    StrictHostCtx ctx {};
    clap_host_t host { CLAP_VERSION, &ctx, "hdslave-strict-host", "hdslave", "", "1.0.0",
                       hostGetExtension, hostRequestRestart, hostRequestProcess, hostRequestCallback };
    ctx.expectedHost = &host;

    if (!testPresetSelector (factory, &host, desc->id))
        return false;

    const clap_plugin_t* plug = factory->create_plugin (factory, &host, desc->id);
    if (!plug || !plug->init (plug))
    {
        std::fprintf (stderr, "FAIL: create/init failed for %s\n", desc->id);
        return false;
    }

    // 1. Verify CLAP_EXT_GUI
    const auto* gui = static_cast<const clap_plugin_gui_t*> (plug->get_extension (plug, CLAP_EXT_GUI));
    const char* api = nullptr;
    bool floating = true;
    uint32_t gw = 0, gh = 0;
    if (!gui || !gui->get_preferred_api (plug, &api, &floating) || floating || !api || !gui->get_size (plug, &gw, &gh) || gw < 1000 || gh < 640)
    {
        std::fprintf (stderr, "FAIL: invalid GUI config for %s (%ux%u)\n", desc->id, gw, gh);
        return false;
    }

    // 2. Verify CLAP_EXT_PARAMS
    const auto* params = static_cast<const clap_plugin_params_t*> (plug->get_extension (plug, CLAP_EXT_PARAMS));
    if (!params) return false;
    const uint32_t pCount = params->count (plug);
    std::set<std::string> modules;
    for (uint32_t i = 0; i < pCount; ++i)
    {
        clap_param_info_t info {};
        if (params->get_info (plug, i, &info))
            modules.insert (info.module);
    }

    // 3. Verify CLAP_EXT_STATE round-trip
    const auto* state = static_cast<const clap_plugin_state_t*> (plug->get_extension (plug, CLAP_EXT_STATE));
    MemStream ms;
    clap_ostream_t os { &ms, MemStream::write };
    if (!state || !state->save (plug, &os) || ms.data.size() < 12 || std::memcmp (ms.data.data(), "HDSD", 4) != 0)
    {
        std::fprintf (stderr, "FAIL: state save envelope invalid for %s\n", desc->id);
        return false;
    }
    clap_istream_t is { &ms, MemStream::read };
    if (!state->load (plug, &is))
    {
        std::fprintf (stderr, "FAIL: state load failed for %s\n", desc->id);
        return false;
    }

    // 4. Audio processing
    if (!plug->activate (plug, 48000.0, 32, 512) || !plug->start_processing (plug))
        return false;

    float inL[256] {}, inR[256] {}, outL[256] {}, outR[256] {};
    float* inPtrs[2] = { inL, inR };
    float* outPtrs[2] = { outL, outR };
    clap_audio_buffer_t inBuf { inPtrs, nullptr, 2, 0, 0 };
    clap_audio_buffer_t outBuf { outPtrs, nullptr, 2, 0, 0 };
    clap_input_events_t inEv { nullptr, emptyInSize, emptyInGet };
    clap_output_events_t outEv { &ctx, strictOutPush };

    for (int blk = 0; blk < 4; ++blk)
    {
        ctx.lastOutTime = 0;
        clap_process_t proc {};
        proc.steady_time = blk * 256;
        proc.frames_count = 256;
        proc.audio_inputs = &inBuf;
        proc.audio_inputs_count = 1;
        proc.audio_outputs = &outBuf;
        proc.audio_outputs_count = 1;
        proc.in_events = &inEv;
        proc.out_events = &outEv;
        plug->process (plug, &proc);
        for (int i = 0; i < 256; ++i)
        {
            if (!std::isfinite (outL[i]) || !std::isfinite (outR[i]))
                return false;
        }
    }

    // 5. Strict Preset Load stress test (exercises proxy host trampolines + deferred on_main_thread!) + UI render
    const auto* dbg = static_cast<const hdslave_desktop_debug_api_t*> (plug->get_extension (plug, "com.hdslave.desktop.debug/1"));
    int pPresets = 0;
    double renderMs = 0.0;
    if (dbg)
    {
        if (!dbg->ui_open (plug)) return false;
        pPresets = dbg->preset_count (plug);
        // The panel lists the MPC build's fourteen presets, in its order, HYPNOTIK first (0.6.0; tests/preset_test.cpp
        // holds their values and the opening patch to the MPC's saved bytes).
        static const char* const expectedKeys[] = { "hypnotik", "fm-perc", "sync-bass", "acid-steps", "growl-morph",
                                                    "ratio-steps", "tidal-morph", "glass-bells", "metal-hats", "digits",
                                                    "gel", "snapperz", "woodblock", "zinc-hats" };
        if (pPresets != int (sizeof (expectedKeys) / sizeof (expectedKeys[0])))
        {
            std::fprintf (stderr, "FAIL: the panel lists %d presets, not the MPC build's %d\n", pPresets,
                          int (sizeof (expectedKeys) / sizeof (expectedKeys[0])));
            return false;
        }
        for (int pi = 0; pi < pPresets; ++pi)
        {
            const char* key = dbg->preset_key (plug, pi);
            if (key == nullptr || std::strcmp (key, expectedKeys[pi]) != 0)
            {
                std::fprintf (stderr, "FAIL: panel preset %d is %s, not %s\n", pi + 1, key ? key : "(none)", expectedKeys[pi]);
                return false;
            }
        }
        clap_event_note_t testNote {};
        testNote.header = { sizeof (testNote), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0 };
        testNote.note_id = -1;
        testNote.port_index = 0;
        testNote.channel = 0;
        testNote.key = 48;
        testNote.velocity = 0.85;
        auto oneNoteSize = [] (const clap_input_events_t*) -> uint32_t { return 1; };
        auto oneNoteGet = [] (const clap_input_events_t* l, uint32_t) -> const clap_event_header_t* {
            return static_cast<const clap_event_header_t*> (l->ctx);
        };
        clap_input_events_t noteIn { &testNote.header, oneNoteSize, oneNoteGet };

        for (int pi = 0; pi < pPresets; ++pi)
        {
            if (!dbg->preset_load (plug, pi))
            {
                std::fprintf (stderr, "FAIL: preset_load(%d) failed for %s\n", pi, desc->id);
                return false;
            }
            if (plug->on_main_thread) plug->on_main_thread (plug);

            // Render 6 blocks with a note-on + subtle audio input to catch any NaN/Inf in every single preset!
            for (int blk = 0; blk < 6; ++blk)
            {
                for (int i = 0; i < 256; ++i) inL[i] = inR[i] = 0.1f * std::sin (float (i) * 0.05f);
                ctx.lastOutTime = 0;
                clap_process_t proc {};
                proc.steady_time = (pi * 6 + blk) * 256;
                proc.frames_count = 256;
                proc.audio_inputs = &inBuf;
                proc.audio_inputs_count = 1;
                proc.audio_outputs = &outBuf;
                proc.audio_outputs_count = 1;
                proc.in_events = (blk == 0) ? &noteIn : &inEv;
                proc.out_events = &outEv;
                plug->process (plug, &proc);
                for (int i = 0; i < 256; ++i)
                {
                    if (!std::isfinite (outL[i]) || !std::isfinite (outR[i]))
                    {
                        std::fprintf (stderr, "FAIL: non-finite audio on preset %d in %s\n", pi, desc->id);
                        return false;
                    }
                }
            }
        }
        if (pPresets > 0)
        {
            dbg->preset_load (plug, 0);
            if (plug->on_main_thread) plug->on_main_thread (plug);
        }

        // Exercise live screen click/drag + process block to prove SafeOutputEvents brackets every tellHost push
        dbg->ui_mouse (plug, 0, 200, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 1, 260, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 2, 260, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 0, 200, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 2, 200, 200, 0, 0, 0, 1);
        ctx.lastOutTime = 0;
        clap_process_t proc {};
        proc.steady_time = 1024;
        proc.frames_count = 256;
        proc.audio_inputs = &inBuf;
        proc.audio_inputs_count = 1;
        proc.audio_outputs = &outBuf;
        proc.audio_outputs_count = 1;
        proc.in_events = &inEv;
        proc.out_events = &outEv;
        plug->process (plug, &proc);
        if (plug->on_main_thread) plug->on_main_thread (plug);

        int pw = 0, ph = 0;
        const uint32_t* px = dbg->ui_render (plug, int (gw), int (gh), 1, &pw, &ph);
        if (!px || pw != int (gw) || ph != int (gh))
        {
            std::fprintf (stderr, "FAIL: ui_render failed for %s\n", desc->id);
            return false;
        }
        renderMs = dbg->ms_per_full_render (plug, int (gw), int (gh), 1);

        if (!snapDir.empty())
            writePpm (snapDir + "/" + baseName + ".ppm", px, pw, ph);

        dbg->ui_close (plug);
        if (!testQueuedPanelEdits (plug, dbg, ctx, gw, gh))
            return false;
    }

#ifdef _WIN32
    const auto* inner = reinterpret_cast<const clap_plugin_entry_t*> (GetProcAddress (lib, "hdslave_inner_clap_entry"));
#else
    const auto* inner = reinterpret_cast<const clap_plugin_entry_t*> (dlsym (lib, "hdslave_inner_clap_entry"));
#endif
    const bool hostStands = testHostValueStands (factory, desc->id);
    if (! testReports (factory, inner, clapPath.c_str(), desc->id))
    {
        std::fprintf (stderr, "FAIL: %d refused-report check(s) failed for %s\n", reportFailures, desc->id);
        return false;
    }

    std::printf ("PASS  %-22s  gui=%s (%ux%u)  params=%3u  mods=%2zu  presets=%2d  render=%.1fms  rescans=%d\n",
                 desc->name, api, gw, gh, pCount, modules.size(), pPresets, renderMs, ctx.paramRescans);

    plug->stop_processing (plug);
    plug->deactivate (plug);
    plug->destroy (plug);
    entry->deinit();

#ifdef _WIN32
    FreeLibrary (lib);
#else
    dlclose (lib);
#endif
    return hostStands;
}
} // namespace

int main (int argc, char** argv)
{
    std::string snapDir;
    std::vector<std::string> plugins;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--snap") == 0 && i + 1 < argc)
            snapDir = argv[++i];
        else
            plugins.push_back (argv[i]);
    }
    if (plugins.empty())
    {
        std::fprintf (stderr, "Usage: %s [--snap <dir>] <plugin1.clap> ...\n", argv[0]);
        return 1;
    }
    int failures = 0;
    for (const auto& p : plugins)
    {
        if (!testOnePlugin (p, snapDir))
            ++failures;
    }
    if (failures > 0)
    {
        std::fprintf (stderr, "%d plugin(s) failed.\n", failures);
        return 1;
    }
    std::printf ("All %zu plugins passed strict host, preset & UI tests!\n", plugins.size());
    return 0;
}
