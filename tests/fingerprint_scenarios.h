// Anvil's fingerprint scenarios (tests/fingerprint.cpp).
#pragma once

#include <cmath>

namespace
{
// The parameters of Anvil 0.2, in its table's order: the random scenarios draw for these.
const std::vector<std::string> order02 { "VCO Decay", "1-2 FM Amt", "VCO EG > FM 1-2 Amt", "VCO 1 Freq", "VCO 1 EG Amt", "VCO 1 Wave",
    "VCO 2 Freq", "VCO 2 EG Amt", "VCO 2 Wave", "Seq Pitch Mod", "Hard Sync", "Noise Color", "VCO 1 Level", "Noise Level", "VCO 2 Level",
    "Cutoff", "Resonance", "VCF Mode", "VCF Decay", "VCF EG Amt", "Noise/VCF Mod", "VCA EG", "VCA Decay", "Volume", "Clock Div", "Run",
    "Trigger", "Advance", "Pitch 1", "Pitch 2", "Pitch 3", "Pitch 4", "Pitch 5", "Pitch 6", "Pitch 7", "Pitch 8", "Velocity 1",
    "Velocity 2", "Velocity 3", "Velocity 4", "Velocity 5", "Velocity 6", "Velocity 7", "Velocity 8" };

std::vector<Scenario> scenarios()
{
    std::vector<Scenario> list;
    // A scenario on a preset that 0.9.0 took out (Default, Kick, Ratchet Snare, Random Zap, Ping-Pong Toms; below, Gut
    // Wobble, Churn Bass, Rust Scream, FM Pluck Bass, FM Kick, FM Clang) or 0.10.0 did (Noise Hat, Pad Kit; below, Sync
    // Snarl, Stutter Growl, FM Toms, FM Pad Kit) plays it from tests/retired_presets.h (render()). acid-steps is Swing
    // Line's key.
    for (const char* key : { "default", "kick", "fm-perc", "sync-bass", "noise-hat", "acid-steps", "ratchet-snare", "random-zap", "ping-pong-toms", "pad-kit" })
    {
        Scenario s;
        s.name = std::string ("preset-") + key;
        s.preset = key;
        list.push_back (s);
    }
    // The bench's patches.
    Scenario worst;
    worst.name = "bench-worst";
    worst.values = { { "1-2 FM Amt", 0.5 }, { "VCO EG > FM 1-2 Amt", 0.6 }, { "Hard Sync", 1 }, { "Noise Level", 0.4 }, { "Noise Color", 1 },
                     { "Noise/VCF Mod", 0.5 }, { "Resonance", 0.75 }, { "VCA Decay", 1.0 }, { "VCA EG", 1 }, { "VCO 1 Wave", 1 }, { "Clock Div", 5 } };
    list.push_back (worst);
    Scenario typical;
    typical.name = "bench-typical";
    typical.values = { { "1-2 FM Amt", 0.2 }, { "VCA Decay", 0.3 }, { "Clock Div", 5 }, { "Resonance", 0.3 } };
    list.push_back (typical);
    // Random settings with the buttons, MIDI and knobs moving while it plays.
    for (uint32_t r = 0; r < 24; ++r)
    {
        Scenario s;
        s.name = "random-" + std::to_string (r);
        s.values = randomValues (1000 + r, { "Trigger", "Advance" }, order02);
        s.seconds = 3.0, s.bpm = 150.0;
        s.events = { { 24000, Event::param, "Trigger", 1.0 }, { 48011, Event::param, "Advance", 1.0 }, { 62403, Event::noteOn, "", 60 },
                     { 72000, Event::noteOff, "", 60 }, { 96005, Event::param, "Run", 1.0 }, { 100007, Event::param, "Cutoff", 0.25 },
                     { 115201, Event::param, "Clock Div", 7.0 } };
        list.push_back (s);
    }
    // Other block sizes (the same sound as random-0) and other rates.
    for (uint32_t block : { 1u, 37u, 4096u })
    {
        Scenario s = *std::find_if (list.begin(), list.end(), [] (const Scenario& x) { return x.name == "random-0"; });
        s.name = "random-0-block-" + std::to_string (block);
        s.block = block;
        list.push_back (s);
    }
    for (double rate : { 44100.0, 96000.0 })
    {
        Scenario s;
        s.name = "rate-" + std::to_string ((int) rate);
        s.preset = "fm-perc";
        s.rate = rate;
        s.seconds = 4.0;
        list.push_back (s);
    }
    // Stopped, started again, jumped, a loop's wrap.
    Scenario moves;
    moves.name = "stop-start-jump";
    moves.preset = "sync-bass";
    moves.seconds = 6.0;
    moves.transport = [] (uint64_t at, double bpm, double rate) -> std::pair<bool, double> {
        const double f = (double) at;
        if (at < 48000) return { true, f * bpm / 60.0 / rate };
        if (at < 72000) return { false, 2.0 };
        if (at < 144000) return { true, (f - 72000) * bpm / 60.0 / rate };
        if (at < 200000) return { true, 3.3 + (f - 144000) * bpm / 60.0 / rate };
        return { true, 100.0 / 24000.0 + (f - 200000) * bpm / 60.0 / rate };
    };
    list.push_back (moves);
    // 0.3: Length and Swing, from the top and after a jump, with Advance and a Length change while it plays.
    for (int n : { 5, 3, 1 })
        for (double swing : { 0.5, 0.62, 0.75 })
        {
            Scenario s;
            s.name = "length-" + std::to_string (n) + "-swing-" + std::to_string ((int) std::lround (swing * 100));
            s.preset = "fm-perc";
            s.values = { { "Length", (double) n }, { "Swing", swing } };
            s.seconds = 5.0;
            s.events = { { 60000, Event::param, "Advance", 1.0 }, { 150001, Event::param, "Length", 7.0 } };
            s.transport = [] (uint64_t at, double bpm, double rate) -> std::pair<bool, double> {
                const double f = (double) at;
                if (at < 120000) return { true, f * bpm / 60.0 / rate };
                return { true, 5.1 + (f - 120000) * bpm / 60.0 / rate };
            };
            list.push_back (s);
        }
    // 0.4: each direction with Chance and Ratchet; the patch routings; notes playing steps.
    const char* const directions[] = { "forward", "backward", "ping-pong", "random" };
    for (int d = 0; d < 4; ++d)
    {
        Scenario s;
        s.name = std::string ("direction-") + directions[d];
        s.preset = "sync-bass";
        s.values = { { "Direction", (double) d }, { "Length", 6.0 }, { "Chance", 0.7 }, { "Ratchet", (double) (1 + d % 3) } };
        s.seconds = 5.0;
        s.events = { { 50000, Event::param, "Advance", 1.0 }, { 130001, Event::param, "Ratchet", 4.0 } };
        list.push_back (s);
    }
    Scenario routed;
    routed.name = "patch-routings";
    routed.preset = "fm-perc";
    routed.values = { { "Vel > Cutoff", 0.6 }, { "Pitch > Cutoff", -0.4 }, { "VCF EG > VCO 2", 0.3 } };
    routed.events = { { 120000, Event::param, "VCF EG > VCO 2", -0.5 }, { 200000, Event::param, "Vel > Cutoff", -1.0 } };
    list.push_back (routed);
    for (bool playing : { true, false })
    {
        Scenario s;
        s.name = std::string ("notes-steps-") + (playing ? "playing" : "stopped");
        s.preset = "kick";
        s.values = { { "Notes", 1.0 } };
        s.seconds = 4.0;
        for (int i = 0; i < 12; ++i)
            s.events.push_back ({ (uint64_t) (4000 + i * 15000), Event::noteOn, "", (double) (36 + (i * 5) % 9) });
        if (! playing)
            s.transport = [] (uint64_t, double, double) -> std::pair<bool, double> { return { false, 0.0 }; };
        list.push_back (s);
    }
    // A 4-beat loop at 110 BPM wrapping inside a block, told at the next block as Melodee does, in whole blocks and in
    // parts of 32 frames (the place told only at each 128).
    for (uint32_t part : { 128u, 32u })
    {
        Scenario s;
        s.name = "loop-wrap-" + std::to_string (part);
        s.preset = "fm-perc";
        s.values = { { "Chance", 0.8 } };
        s.bpm = 110.0, s.seconds = 10.0, s.block = part;
        s.transport = [] (uint64_t at, double bpm, double rate) -> std::pair<bool, double> {
            const uint64_t block = at / 128 * 128;
            const double perFrame = bpm / 60.0 / rate;
            return { true, std::fmod ((double) block * perFrame, 4.0) + (double) (at - block) * perFrame };
        };
        list.push_back (s);
    }
    // 0.6: the pads. Run on: notes 36 to 51 play their steps, with the transport stopped and playing (between steps,
    // two on a step's own frame, on/on/off of one key); Run off: Notes: Pitch plays the keys, not snapped by Quantize.
    for (bool playing : { true, false })
    {
        Scenario s;
        s.name = std::string ("pads-steps-") + (playing ? "playing" : "stopped");
        s.preset = "acid-steps";
        s.seconds = 4.0;
        for (int i = 0; i < 16; ++i)
            s.events.push_back ({ (uint64_t) (2048 + i * 11008), Event::noteOn, "", (double) (36 + (i * 7) % 16) });
        s.events.push_back ({ 96000, Event::noteOn, "", 41.0 }); // 1/16 at 120 BPM: step 17's frame
        s.events.push_back ({ 96000, Event::noteOn, "", 46.0 });
        for (auto kind : { Event::noteOn, Event::noteOn, Event::noteOff })
            s.events.push_back ({ 150016, kind, "", 39.0 });
        if (! playing)
            s.transport = [] (uint64_t, double, double) -> std::pair<bool, double> { return { false, 0.0 }; };
        list.push_back (s);
    }
    Scenario keys;
    keys.name = "pads-keys-run-stop";
    keys.preset = "acid-steps"; // Quantize Minor Pent, Pitch and Vel > Cutoff
    keys.values = { { "Run", 0.0 } };
    keys.seconds = 4.0;
    for (int i = 0; i < 20; ++i)
        keys.events.push_back ({ (uint64_t) (1000 + i * 9000), Event::noteOn, "", (double) (36 + (i * 5) % 37) });
    list.push_back (keys);
    // 0.8.0: the FM set, listed after the presets above (Growl Morph and Tidal Morph as 0.9.0 redesigned them).
    for (const char* key : { "growl-morph", "sync-snarl", "gut-wobble", "stutter-growl", "churn-bass", "rust-scream", "ratio-steps",
                             "fm-pluck-bass", "tidal-morph", "glass-bells", "fm-kick", "fm-clang", "fm-toms", "metal-hats", "fm-pad-kit" })
    {
        Scenario s;
        s.name = std::string ("preset-") + key;
        s.preset = key;
        list.push_back (s);
    }
    // 0.9.0: HYPNOTIK, the first preset, and a new Anvil as a host opens it (on HYPNOTIK).
    Scenario hypnotik;
    hypnotik.name = "preset-hypnotik";
    hypnotik.preset = "hypnotik";
    list.push_back (hypnotik);
    Scenario opened;
    opened.name = "opened";
    opened.opened = true;
    list.push_back (opened);
    // The owner's four MPC patches (0.10.0), followed by Zinc Hats Alt.
    for (const char* key : { "digits", "gel", "snapperz", "woodblock", "zinc-hats" })
    {
        Scenario s;
        s.name = std::string ("preset-") + key;
        s.preset = key;
        list.push_back (s);
    }
#ifdef ANVIL_SP16_SCENES
    // The SP-16's callback: 44.1 kHz, 64 frames (tools/bench-sp16.sh). Not part of tests/fingerprint.txt.
    const std::pair<std::string, double> worstValues[] = { { "1-2 FM Amt", 0.5 }, { "VCO EG > FM 1-2 Amt", 0.6 }, { "Hard Sync", 1 },
        { "Noise Level", 0.4 }, { "Noise Color", 1 }, { "Noise/VCF Mod", 0.5 }, { "Resonance", 0.75 }, { "VCA Decay", 1.0 },
        { "VCA EG", 1 }, { "VCO 1 Wave", 1 }, { "Clock Div", 5 } };
    auto sp16 = [] (const std::string& name) {
        Scenario s;
        s.name = "sp16-" + name;
        s.rate = 44100.0, s.block = 64, s.seconds = 6.0;
        return s;
    };
    {
        Scenario s = sp16 ("worst");
        s.values.assign (std::begin (worstValues), std::end (worstValues));
        list.push_back (s);
    }
    {
        Scenario s = sp16 ("typical");
        s.values = { { "1-2 FM Amt", 0.2 }, { "VCA Decay", 0.3 }, { "Clock Div", 5 }, { "Resonance", 0.3 } };
        list.push_back (s);
    }
    {
        Scenario s = sp16 ("opened");
        s.opened = true;
        list.push_back (s);
    }
    // Notes landing inside callbacks (Run off: the keys play), at odd offsets, on the busy patch.
    {
        Scenario s = sp16 ("notes");
        s.values.assign (std::begin (worstValues), std::end (worstValues));
        s.values.push_back ({ "Run", 0.0 });
        for (int i = 0; i < 60; ++i)
            s.events.push_back ({ (uint64_t) (1007 + i * 4091), Event::noteOn, "", (double) (36 + (i * 7) % 30) });
        list.push_back (s);
    }
    // Knob moves splitting callbacks 1, 2, 3, 4, 7 and 15 frames apart, on the busy patch.
    {
        Scenario s = sp16 ("knobs");
        s.values.assign (std::begin (worstValues), std::end (worstValues));
        const int gaps[] = { 1, 2, 3, 4, 7, 15 };
        for (int i = 0; i < 240; ++i)
        {
            const uint64_t at = (uint64_t) (2048 + i * 1031);
            s.events.push_back ({ at, Event::param, "Cutoff", 0.2 + 0.6 * ((i * 37) % 100) / 100.0 });
            s.events.push_back ({ at + (uint64_t) gaps[i % 6], Event::param, "Resonance", 0.3 + 0.5 * ((i * 53) % 100) / 100.0 });
        }
        list.push_back (s);
    }
    for (const char* key : { "snapperz", "metal-hats", "glass-bells", "growl-morph", "acid-steps" })
    {
        Scenario s = sp16 (std::string ("preset-") + key);
        s.preset = key;
        list.push_back (s);
    }
#endif
    return list;
}
} // namespace
