// The desktop plug-in's factory presets (src/anvil.cpp and src/presets.h, compiled into this test) are the MPC and
// SP-16 builds' own, the same fourteen, in the same order, under the same keys, to the bit. Before 0.6.0 the
// desktop copy still had the ten of the MPC build's 0.2 to 0.7, and a new Anvil opened at the parameters' defaults.
//   - src/presets.h is the MPC build's ../src/presets.h, byte for byte, so the two cannot drift apart;
//   - preset discovery lists the fourteen, HYPNOTIK first, as the MPC build does;
//   - a new Anvil opens on HYPNOTIK, and it and every owner's patch from the MPC save exactly the bytes the MPC saved;
//   - every preset sets every control, whatever was loaded before it;
//   - the keys the MPC build retired (its tests/retired_presets.h) load nothing and leave the values alone;
//   - an older state that lacks values fills them from the parameters' defaults, not from HYPNOTIK.
//   preset_test
#include <clap/clap.h>

#include "retired_presets.h" // the MPC build's tests/retired_presets.h

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

extern "C" const clap_plugin_entry clap_entry;

namespace
{
int checks = 0, failures = 0;
#define CHECK(c) do { ++checks; if (! (c)) { ++failures; std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

clap_host host {
    CLAP_VERSION, nullptr, "Anvil preset test", "tests", "", "1",
    [] (const clap_host*, const char*) -> const void* { return nullptr; },
    [] (const clap_host*) {}, [] (const clap_host*) {}, [] (const clap_host*) {},
};

// The presets as the MPC and SP-16 builds list them (MPC build 0.10.0 on): name, load key.
const std::pair<const char*, const char*> expectedPresets[] = {
    { "HYPNOTIK", "hypnotik" },     { "FM Perc", "fm-perc" },         { "Sync Bass", "sync-bass" },
    { "Swing Line", "acid-steps" }, { "Growl Morph", "growl-morph" }, { "Ratio Steps", "ratio-steps" },
    { "Tidal Morph", "tidal-morph" }, { "Glass Bells", "glass-bells" }, { "Metal Hats", "metal-hats" },
    { "DIGITS", "digits" },         { "Gel", "gel" },                 { "Snapperz", "snapperz" },
    { "Woodblock", "woodblock" },
    { "Zinc Hats Alt", "zinc-hats" },
};

// The owner's patches as Anvil saved them on the MPC (the MPC build's tests/host.cpp holds its presets to the same
// bytes): HYPNOTIK, the opening patch, saved from 0.8.0; DIGITS, Gel, Snapperz and Woodblock from 0.9.0 (2026-11-28).
const std::pair<const char*, const char*> mpcSaved[] = {
    { "hypnotik", "414e564c0100000036000000000000007368913d090000000681d53e0a000000d0221b3f03000000295c0f3f04000000ee7c3f3f050000000000803f060000003333133f07000000703d4a3f080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e000000643b1f3f0f0000008716193f100000000000000011000000f4fd943e120000003e0a173f1300000000000000140000000000000015000000986e123f16000000d1221b3f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000bc74133f1c00000078e9a6be1d000000128340bf1e000000c0ca213e1f0000001804d63e20000000285c0f3f21000000d57869bf220000000000803f230000000000803f240000000000803f250000007368313f260000000000803f270000000000803f280000000000000029000000c1ca613f2a0000009a99193f" },
    { "digits", "414e564c0100000036000000000000000000000009000000b6f3fd3e0a0000000000803f030000005839b43e04000000406065bd050000000000803f060000006666063f070000004060e53e080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e0000000000803f0f000000b29d2f3f100000000000000011000000643b1f3f120000002cb29d3e1300000000000000140000000000000015000000022b073f16000000d1221b3f3200000000c3f53b33000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000f853233f1c00000096430b3f1d00000084c0ca3e1e00000092ed3c3f1f000000806abc3e20000000a8f1523e21000000285c0f3f220000002c87963e230000000000803f240000000000803f250000000000803f260000000000803f270000000000803f280000000000803f29000000c1ca613f2a0000000000803f" },
    { "gel", "414e564c010000003600000000000000d9ceb73e09000000000000000a000000c09bc43c03000000df4f8d3e04000000cdcc4c3e0500000000000000060000006666e63e070000009a99193f08000000000000000100000000000000020000000000803f2b000000000000000b0000009a99993e0c000000000000000d0000006666663f0e000000b6f3bd3e0f000000cdcc0c3f100000000000000011000000a01a0f3f120000004e62503f1300000000000000140000000000803f150000000000003f160000003333333f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000000000001c000000000000001d0000000000003f1e000000000000001f000000cdccccbe20000000000000002100000000000000220000000000803e230000000000803f240000009a99193f25000000cdcc4c3f260000009a99193f270000000000803f280000009a99193f29000000cdcc4c3f2a0000009a99193f" },
    { "snapperz", "414e564c0100000036000000000000001058393e09000000000000000a0000000000803f0300000000000000040000000000803f050000000000803f060000002b87d63e0700000068912d3f080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e0000000000803f0f0000008716193f100000000000000011000000a01a0f3f120000000000803f1300000000000000140000000000000015000000ba490c3f16000000d1221b3f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000f85363be1c000000d0cc4c3e1d0000006e12033f1e0000006ce73b3f1f000000fa7e2a3f2000000086eb113f2100000020db793e22000000806abc3e230000000000803f240000004e62303f250000001058193f26000000560ead3e270000000000803f28000000cdcc2c3f29000000f6281c3f2a0000004260e53e" },
    { "woodblock", "414e564c0100000036000000000000000000000009000000560e0d3f0a0000000000803f03000000e926313f0400000060e5d0bd050000000000803f06000000cff7d33e0700000030dda43e080000000000803f010000000000004002000000000000002b000000000000000b000000000000000c000000000000000d0000000000803f0e0000000c020b3f0f0000008716193f1000000000000000110000006f12833e120000008295433f130000000000000014000000000000001500000031080c3f16000000d1221b3f320000000000000033000000000000003400000000000000170000000000a0402c000000000000412d0000000000003f2f00000000000000300000000000803f310000000000803f180000000000803f19000000000000001a000000000000002e0000000000000035000000000000001b000000bc74133f1c00000096430b3f1d0000006e12033f1e0000006ce73b3f1f000000fa7e2a3f2000000086eb113f2100000020db793e22000000806abc3e230000000000803f240000004e62303f250000001058193f26000000560ead3e270000000000803f28000000cdcc2c3f29000000f6281c3f2a0000004260e53e" },
};

std::vector<uint8_t> fromHex (const char* hex)
{
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] != 0 && hex[i + 1] != 0; i += 2)
        out.push_back ((uint8_t) std::stoul (std::string (hex + i, 2), nullptr, 16));
    return out;
}

std::string fileBytes (const char* path)
{
    std::ifstream in (path, std::ios::binary);
    return in ? std::string (std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>()) : std::string();
}

struct Bytes
{
    std::vector<uint8_t> data;
    size_t read = 0;
    clap_ostream out { this, [] (const clap_ostream* s, const void* d, uint64_t n) -> int64_t {
        auto& b = *static_cast<Bytes*> (s->ctx);
        b.data.insert (b.data.end(), static_cast<const uint8_t*> (d), static_cast<const uint8_t*> (d) + n);
        return (int64_t) n;
    } };
    clap_istream in { this, [] (const clap_istream* s, void* d, uint64_t n) -> int64_t {
        auto& b = *static_cast<Bytes*> (s->ctx);
        const size_t k = std::min<size_t> ((size_t) n, b.data.size() - b.read);
        std::memcpy (d, b.data.data() + b.read, k);
        b.read += k;
        return (int64_t) k;
    } };
};

// A new Anvil as a host makes one (created and initialised; a preset or state loads into it inactive, as a host
// loads a project before it activates).
struct Instance
{
    const clap_plugin* plugin = nullptr;
    const clap_plugin_params* params = nullptr;
    const clap_plugin_state* state = nullptr;
    const clap_plugin_preset_load* presets = nullptr;
    std::map<std::string, clap_id> ids;

    Instance()
    {
        const auto* factory = static_cast<const clap_plugin_factory*> (clap_entry.get_factory (CLAP_PLUGIN_FACTORY_ID));
        plugin = factory->create_plugin (factory, &host, factory->get_plugin_descriptor (factory, 0)->id);
        CHECK (plugin != nullptr && plugin->init (plugin));
        params = static_cast<const clap_plugin_params*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state*> (plugin->get_extension (plugin, CLAP_EXT_STATE));
        presets = static_cast<const clap_plugin_preset_load*> (plugin->get_extension (plugin, CLAP_EXT_PRESET_LOAD));
        CHECK (params != nullptr && state != nullptr && presets != nullptr);
        for (uint32_t i = 0; i < params->count (plugin); ++i)
        {
            clap_param_info info {};
            params->get_info (plugin, i, &info);
            ids[info.name] = info.id;
        }
    }
    ~Instance() { plugin->destroy (plugin); }
    bool load (const char* key) { return presets->from_location (plugin, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, key); }
    std::vector<uint8_t> save()
    {
        Bytes b;
        CHECK (state->save (plugin, &b.out));
        return b.data;
    }
    bool restore (const std::vector<uint8_t>& bytes)
    {
        Bytes b;
        b.data = bytes;
        return state->load (plugin, &b.in);
    }
    double value (clap_id id)
    {
        double v = -1.0;
        CHECK (params->get_value (plugin, id, &v));
        return v;
    }
};

// The presets as preset discovery lists them to a host.
std::vector<std::pair<std::string, std::string>> discovered()
{
    struct Seen
    {
        std::vector<std::pair<std::string, std::string>> presets;
        int locations = 0;
    } seen;
    clap_preset_discovery_indexer indexer {
        CLAP_VERSION, "Anvil preset test", "tests", "", "1", &seen,
        [] (const clap_preset_discovery_indexer*, const clap_preset_discovery_filetype*) { return true; },
        [] (const clap_preset_discovery_indexer* i, const clap_preset_discovery_location* l) {
            ++static_cast<Seen*> (i->indexer_data)->locations;
            return l->kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN;
        },
        [] (const clap_preset_discovery_indexer*, const clap_preset_discovery_soundpack*) { return true; },
        [] (const clap_preset_discovery_indexer*, const char*) -> const void* { return nullptr; },
    };
    clap_preset_discovery_metadata_receiver receiver {
        &seen,
        [] (const clap_preset_discovery_metadata_receiver*, int32_t, const char*) {},
        [] (const clap_preset_discovery_metadata_receiver* r, const char* name, const char* key) {
            static_cast<Seen*> (r->receiver_data)->presets.emplace_back (name ? name : "", key ? key : "");
            return true;
        },
        [] (const clap_preset_discovery_metadata_receiver*, const clap_universal_plugin_id*) {},
        [] (const clap_preset_discovery_metadata_receiver*, const char*) {},
        [] (const clap_preset_discovery_metadata_receiver*, uint32_t) {},
        [] (const clap_preset_discovery_metadata_receiver*, const char*) {},
        [] (const clap_preset_discovery_metadata_receiver*, const char*) {},
        [] (const clap_preset_discovery_metadata_receiver*, clap_timestamp, clap_timestamp) {},
        [] (const clap_preset_discovery_metadata_receiver*, const char*) {},
        [] (const clap_preset_discovery_metadata_receiver*, const char*, const char*) {},
    };
    const auto* factory = static_cast<const clap_preset_discovery_factory*> (clap_entry.get_factory (CLAP_PRESET_DISCOVERY_FACTORY_ID));
    CHECK (factory != nullptr && factory->count (factory) == 1);
    if (factory == nullptr || factory->count (factory) != 1)
        return {};
    const auto* provider = factory->create (factory, &indexer, factory->get_descriptor (factory, 0)->id);
    CHECK (provider != nullptr && provider->init (provider));
    if (provider == nullptr)
        return {};
    CHECK (seen.locations == 1);
    CHECK (provider->get_metadata (provider, CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr, &receiver));
    provider->destroy (provider);
    return seen.presets;
}

void testSameTable()
{
    const std::string mpc = fileBytes (ANVIL_MPC_PRESETS), desktop = fileBytes (ANVIL_DESKTOP_PRESETS);
    CHECK (! mpc.empty());
    CHECK (mpc == desktop);
    if (mpc != desktop)
        std::printf ("  %s differs from the MPC build's %s: copy it over\n", ANVIL_DESKTOP_PRESETS, ANVIL_MPC_PRESETS);
}

void testList()
{
    const auto list = discovered();
    CHECK (list.size() == std::size (expectedPresets));
    for (size_t i = 0; i < list.size() && i < std::size (expectedPresets); ++i)
    {
        CHECK (list[i].first == expectedPresets[i].first);
        CHECK (list[i].second == expectedPresets[i].second);
    }
    // Each loads by its key.
    for (const auto& [name, key] : expectedPresets)
    {
        Instance a;
        CHECK (a.load (key));
    }
}

void testSaved()
{
    for (const auto& [key, hex] : mpcSaved)
    {
        const std::vector<uint8_t> mpc = fromHex (hex);
        CHECK (mpc.size() == 12 + 54 * 8);
        Instance preset, restored;
        CHECK (preset.load (key));
        CHECK (preset.save() == mpc);
        CHECK (restored.restore (mpc));
        for (const auto& [name, id] : preset.ids)
            CHECK (preset.value (id) == restored.value (id));
    }
    // A new Anvil opens on HYPNOTIK: the MPC's bytes, without a load.
    Instance opened;
    CHECK (opened.save() == fromHex (mpcSaved[0].second));
    // The parameters' own defaults are the panel's still: HYPNOTIK moves 32 of them, as on the MPC.
    int moved = 0;
    for (uint32_t i = 0; i < opened.params->count (opened.plugin); ++i)
    {
        clap_param_info info {};
        opened.params->get_info (opened.plugin, i, &info);
        moved += opened.value (info.id) != info.default_value;
    }
    CHECK (moved == 32);
}

// Every preset sets every control: loaded over any other, or over a state with every value away from its default
// (so a control no preset sets, such as Ratchet or Run, is put back too), it is the same as loaded into a new Anvil.
void testWhole()
{
    std::vector<uint8_t> offDefault;
    {
        Instance a;
        const uint32_t count = a.params->count (a.plugin);
        offDefault = { 'A', 'N', 'V', 'L', 1, 0, 0, 0 };
        offDefault.insert (offDefault.end(), (const uint8_t*) &count, (const uint8_t*) &count + 4);
        for (uint32_t i = 0; i < count; ++i)
        {
            clap_param_info info {};
            a.params->get_info (a.plugin, i, &info);
            const float v = (float) (info.max_value != info.default_value ? info.max_value : info.min_value);
            offDefault.insert (offDefault.end(), (const uint8_t*) &info.id, (const uint8_t*) &info.id + 4);
            offDefault.insert (offDefault.end(), (const uint8_t*) &v, (const uint8_t*) &v + 4);
        }
        CHECK (a.restore (offDefault));
        // Every value moved but the two buttons, which no state or preset holds.
        for (uint32_t i = 0; i < count; ++i)
        {
            clap_param_info info {};
            a.params->get_info (a.plugin, i, &info);
            const bool button = std::strcmp (info.name, "Trigger") == 0 || std::strcmp (info.name, "Advance") == 0;
            CHECK ((a.value (info.id) != info.default_value) != button);
        }
    }
    for (const auto& [name, key] : expectedPresets)
    {
        Instance fresh;
        CHECK (fresh.load (key));
        const std::vector<uint8_t> alone = fresh.save();
        for (const auto& [otherName, other] : expectedPresets)
        {
            Instance a;
            CHECK (a.load (other) && a.load (key));
            CHECK (a.save() == alone);
        }
        Instance a;
        CHECK (a.restore (offDefault) && a.load (key));
        CHECK (a.save() == alone);
    }
}

void testRetired()
{
    CHECK (retiredPresets.size() == 17);
    for (const auto& r : retiredPresets)
    {
        Instance a;
        CHECK (a.load ("gel"));
        const std::vector<uint8_t> before = a.save();
        CHECK (! a.load (r.key));
        CHECK (a.save() == before);
        for (const auto& [name, key] : expectedPresets)
            CHECK (std::strcmp (r.key, key) != 0);
    }
    Instance a;
    CHECK (! a.load ("no such preset") && ! a.load (""));
}

// An older state listing Volume alone: every other value at its default, not HYPNOTIK's.
void testOlderState()
{
    Instance a;
    const clap_id volume = a.ids.at ("Volume");
    std::vector<uint8_t> bytes { 'A', 'N', 'V', 'L', 1, 0, 0, 0, 1, 0, 0, 0 };
    const float half = 0.5f;
    bytes.insert (bytes.end(), (const uint8_t*) &volume, (const uint8_t*) &volume + 4);
    bytes.insert (bytes.end(), (const uint8_t*) &half, (const uint8_t*) &half + 4);
    CHECK (a.restore (bytes));
    for (uint32_t i = 0; i < a.params->count (a.plugin); ++i)
    {
        clap_param_info info {};
        a.params->get_info (a.plugin, i, &info);
        CHECK (a.value (info.id) == (info.id == volume ? 0.5 : info.default_value));
    }
}
} // namespace

int main()
{
    testSameTable();
    testList();
    testSaved();
    testWhole();
    testRetired();
    testOlderState();
    std::printf ("preset_test: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
