// Anvil's retired presets: the eleven its owner took out of the list in 0.9.0 (2026-11-28), Default among them, and
// the six they took out in 0.10.0 the same day (Noise Hat, Sync Snarl, FM Toms, Pad Kit, Stutter Growl, FM Pad Kit).
// Their keys load nothing now, and are never used again for another preset. The fingerprint (tests/fingerprint.cpp)
// still plays each as it played, loaded as a state of these values (the rest at the defaults, as a preset filled
// them), so the scenarios built on them keep their hashes and the engine stays held to the bit where they reached it.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace
{
struct RetiredPreset
{
    const char* key;
    std::vector<std::pair<std::string, float>> values; // by parameter name
};

const std::vector<RetiredPreset> retiredPresets {
    // Default: the parameters' own defaults (paramTable's def), the patch a new Anvil opened on before 0.9.0.
    { "default", {} },
    { "kick", { { "VCO 1 Freq", 0.18f }, { "VCO 1 EG Amt", 0.55f }, { "VCO Decay", 0.25f }, { "VCO 1 Wave", 1.0f }, { "VCO 2 Level", 0.0f }, { "Noise Level", 0.05f }, { "Cutoff", 0.45f }, { "VCF EG Amt", 0.3f }, { "VCF Decay", 0.3f }, { "VCA EG", 0.0f }, { "VCA Decay", 0.45f }, { "Clock Div", 3.0f } } },
    // Every eighth hit twice (Ratchet 2), the backbeat loud, Chance leaving out a few ghost notes.
    { "ratchet-snare", { { "VCO 1 Freq", 0.565f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 EG Amt", 0.15f }, { "VCO Decay", 0.2f }, { "VCO 1 Level", 0.5f }, { "VCO 2 Level", 0.0f }, { "Noise Level", 0.85f }, { "Cutoff", 0.72f }, { "Resonance", 0.25f }, { "VCF EG Amt", 0.2f }, { "VCF Decay", 0.25f }, { "VCA Decay", 0.3f }, { "Clock Div", 3.0f }, { "Ratchet", 2.0f }, { "Chance", 0.85f }, { "Velocity 1", 0.35f }, { "Velocity 2", 0.25f }, { "Velocity 3", 1.0f }, { "Velocity 4", 0.3f }, { "Velocity 5", 0.35f }, { "Velocity 6", 0.25f }, { "Velocity 7", 1.0f }, { "Velocity 8", 0.45f } } },
    // Laser zaps in a random order: VCO 2 swept down by its EG, FM riding the VCO EG, the VCF EG bending VCO 2 too, steps
    // a fifth or an octave apart, some left out.
    { "random-zap", { { "VCO 2 Freq", 0.75f }, { "VCO 2 EG Amt", 0.7f }, { "VCO Decay", 0.28f }, { "1-2 FM Amt", 0.3f }, { "VCO EG > FM 1-2 Amt", 0.5f }, { "VCO 1 Freq", 0.45f }, { "VCO 1 Level", 0.0f }, { "VCO 2 Level", 1.0f }, { "Cutoff", 0.8f }, { "Resonance", 0.35f }, { "VCF EG Amt", 0.0f }, { "VCF EG > VCO 2", 0.25f }, { "VCF Decay", 0.35f }, { "VCA Decay", 0.32f }, { "Clock Div", 5.0f }, { "Direction", 3.0f }, { "Chance", 0.7f }, { "Quantize", 6.0f }, { "Pitch 2", 0.2f }, { "Pitch 3", -0.2f }, { "Pitch 4", 0.117f }, { "Pitch 5", 0.3f }, { "Pitch 6", -0.1f }, { "Pitch 7", 0.4f }, { "Pitch 8", 0.083f }, { "Velocity 2", 0.7f }, { "Velocity 3", 0.9f }, { "Velocity 4", 0.6f }, { "Velocity 6", 0.8f }, { "Velocity 7", 0.65f }, { "Velocity 8", 0.75f } } },
    // Six toms down a minor scale and back up (Ping-Pong over Length 6), swung.
    { "ping-pong-toms", { { "VCO 1 Freq", 0.42f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 EG Amt", 0.25f }, { "VCO Decay", 0.3f }, { "VCO 2 Freq", 0.425f }, { "VCO 2 Wave", 1.0f }, { "VCO 2 Level", 0.4f }, { "VCO 2 EG Amt", 0.25f }, { "Noise Level", 0.05f }, { "Cutoff", 0.6f }, { "Resonance", 0.2f }, { "VCF EG Amt", 0.25f }, { "VCF Decay", 0.35f }, { "VCA Decay", 0.45f }, { "Clock Div", 5.0f }, { "Length", 6.0f }, { "Direction", 2.0f }, { "Swing", 0.62f }, { "Quantize", 3.0f }, { "Pitch 1", 0.15f }, { "Pitch 2", 0.1f }, { "Pitch 3", 0.05f }, { "Pitch 5", -0.05f }, { "Pitch 6", -0.1f }, { "Velocity 2", 0.7f }, { "Velocity 3", 0.85f }, { "Velocity 4", 0.6f }, { "Velocity 5", 0.9f }, { "Velocity 6", 0.65f } } },
    // Gut Wobble: eighths on E1, VCO 2 alone a fifth or octaves away each step (Quantize Fifths), the FM blooming as the
    // VCO EG falls, VCO 2 rising, the slow VCA swelling under a closing filter.
    { "gut-wobble", { { "Seq Pitch Mod", 2.0f }, { "Quantize", 6.0f }, { "VCO 1 Freq", 0.3195f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Level", 0.62f }, { "VCO 1 EG Amt", 0.0f }, { "VCO 2 Freq", 0.3195f }, { "VCO 2 Level", 1.0f }, { "VCO 2 EG Amt", 0.0f }, { "1-2 FM Amt", 0.66f }, { "VCO EG > FM 1-2 Amt", -0.44f }, { "VCO Decay", 0.56f }, { "VCF EG > VCO 2", -0.1f }, { "Cutoff", 0.46f }, { "Resonance", 0.6f }, { "VCF EG Amt", 0.42f }, { "VCF Decay", 0.5f }, { "VCA EG", 1.0f }, { "VCA Decay", 0.66f }, { "Pitch 2", 0.2f }, { "Pitch 3", 0.1167f }, { "Pitch 4", 0.3167f }, { "Pitch 6", 0.4f }, { "Pitch 7", 0.1167f }, { "Pitch 8", 0.2f }, { "Velocity 3", 0.9f }, { "Velocity 4", 0.5f }, { "Velocity 6", 0.7f }, { "Velocity 7", 0.85f }, { "Velocity 8", 0.55f } } },
    // Churn Bass: quarter notes on A1, VCO 2 a hair off VCO 1 and each step putting it a little further off (VCO 2 alone,
    // unquantized), so the FM's sidebands churn at another speed every beat.
    { "churn-bass", { { "Seq Pitch Mod", 2.0f }, { "VCO 1 Freq", 0.3611f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Level", 0.62f }, { "VCO 1 EG Amt", 0.0f }, { "VCO 2 Freq", 0.3619f }, { "VCO 2 Level", 0.9f }, { "VCO 2 EG Amt", 0.0f }, { "1-2 FM Amt", 0.62f }, { "VCO EG > FM 1-2 Amt", 0.15f }, { "VCO Decay", 0.55f }, { "Cutoff", 0.52f }, { "Resonance", 0.5f }, { "VCF EG Amt", 0.25f }, { "VCF Decay", 0.62f }, { "VCA EG", 1.0f }, { "VCA Decay", 0.74f }, { "Clock Div", 1.0f }, { "Pitch 2", 0.012f }, { "Pitch 3", 0.025f }, { "Pitch 4", 0.006f }, { "Pitch 5", 0.035f }, { "Pitch 6", 0.018f }, { "Pitch 7", 0.03f }, { "Pitch 8", 0.009f }, { "Velocity 2", 0.8f }, { "Velocity 3", 0.9f }, { "Velocity 4", 0.75f }, { "Velocity 6", 0.85f }, { "Velocity 7", 0.95f }, { "Velocity 8", 0.8f } } },
    // Rust Scream: a lead, VCO 2 three times VCO 1 (A2) and deeply modulated, rising into each note (VCF EG > VCO 2
    // negative) through a resonant filter; the steps on VCO 2 alone, a minor scale from its own E4 (several land on A's
    // harmonics), in a random order, a few left out.
    { "rust-scream", { { "Seq Pitch Mod", 2.0f }, { "Quantize", 3.0f }, { "Direction", 3.0f }, { "Chance", 0.85f }, { "VCO 1 Freq", 0.4611f }, { "VCO 1 Level", 0.3f }, { "VCO 1 EG Amt", 0.0f }, { "VCO 2 Freq", 0.6196f }, { "VCO 2 Level", 1.0f }, { "VCO 2 EG Amt", 0.0f }, { "1-2 FM Amt", 0.7f }, { "VCO EG > FM 1-2 Amt", 0.25f }, { "VCO Decay", 0.5f }, { "VCF EG > VCO 2", -0.2f }, { "Cutoff", 0.66f }, { "Resonance", 0.68f }, { "VCF EG Amt", 0.2f }, { "VCF Decay", 0.5f }, { "Noise/VCF Mod", 0.2f }, { "VCA EG", 1.0f }, { "VCA Decay", 0.6f }, { "Volume", 0.66f }, { "Pitch 2", 0.0833f }, { "Pitch 3", -0.1167f }, { "Pitch 4", 0.2f }, { "Pitch 5", 0.05f }, { "Pitch 6", -0.2f }, { "Pitch 7", 0.1333f }, { "Pitch 8", 0.2833f }, { "Velocity 2", 0.75f }, { "Velocity 3", 0.9f }, { "Velocity 5", 0.95f }, { "Velocity 6", 0.7f }, { "Velocity 7", 0.85f }, { "Velocity 8", 0.8f } } },
    // FM Pluck Bass: an A minor bassline, the VCOs in unison (the steps move both), VCO 2 modulated hard on the attack
    // and settling, VCO 1 under it as a sub, swung.
    { "fm-pluck-bass", { { "Quantize", 3.0f }, { "VCO 1 Freq", 0.3611f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Level", 0.5f }, { "VCO 1 EG Amt", 0.0f }, { "VCO 2 Freq", 0.3611f }, { "VCO 2 Wave", 1.0f }, { "VCO 2 Level", 1.0f }, { "VCO 2 EG Amt", 0.0f }, { "1-2 FM Amt", 0.3f }, { "VCO EG > FM 1-2 Amt", 0.7f }, { "Resonance", 0.3f }, { "VCF EG Amt", 0.35f }, { "VCF Decay", 0.33f }, { "VCA Decay", 0.45f }, { "Volume", 1.0f }, { "Clock Div", 5.0f }, { "Swing", 0.57f }, { "Pitch 3", 0.2f }, { "Pitch 5", 0.05f }, { "Pitch 6", 0.1167f }, { "Pitch 7", 0.1667f }, { "Pitch 8", -0.0333f }, { "Velocity 2", 0.5f }, { "Velocity 5", 0.9f }, { "Velocity 6", 0.5f }, { "Velocity 7", 0.75f } } },
    // FM Kick: four on the floor and a pickup. VCO 2 a triangle swept down from about 600 Hz to G1, VCO 1 below it (2 : 3)
    // modulating it on the attack only, a knock gone with the sweep; the steps leave the pitch alone (Seq Pitch Mod Off).
    { "fm-kick", { { "Seq Pitch Mod", 1.0f }, { "VCO 1 Freq", 0.286f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Level", 0.0f }, { "VCO 1 EG Amt", 0.45f }, { "VCO 2 Freq", 0.3445f }, { "VCO 2 Wave", 1.0f }, { "VCO 2 Level", 1.0f }, { "VCO 2 EG Amt", 0.45f }, { "VCO EG > FM 1-2 Amt", 0.4f }, { "VCO Decay", 0.24f }, { "Resonance", 0.1f }, { "VCF Decay", 0.28f }, { "VCA Decay", 0.5f }, { "Volume", 0.8f }, { "Velocity 2", 0.0f }, { "Velocity 3", 1.0f }, { "Velocity 4", 0.0f }, { "Velocity 6", 0.0f }, { "Velocity 7", 1.0f }, { "Velocity 8", 0.4f } } },
    // FM Clang: a snare from metal, VCO 2 modulated at an inharmonic ratio with a short drop in pitch, noise for the snap
    // (and roughing the cutoff), on the backbeat with ghost notes.
    { "fm-clang", { { "Seq Pitch Mod", 1.0f }, { "VCO 1 Freq", 0.5361f }, { "VCO 1 Level", 0.3f }, { "VCO 1 EG Amt", 0.1f }, { "VCO 2 Freq", 0.5861f }, { "VCO 2 Wave", 1.0f }, { "VCO 2 Level", 0.9f }, { "VCO 2 EG Amt", 0.1f }, { "1-2 FM Amt", 0.45f }, { "VCO EG > FM 1-2 Amt", 0.35f }, { "VCO Decay", 0.28f }, { "Noise Level", 0.8f }, { "Noise/VCF Mod", 0.25f }, { "Cutoff", 0.7f }, { "Resonance", 0.3f }, { "VCF EG Amt", 0.25f }, { "VCF Decay", 0.3f }, { "VCA Decay", 0.45f }, { "Volume", 1.0f }, { "Velocity 1", 0.2f }, { "Velocity 2", 0.0f }, { "Velocity 3", 1.0f }, { "Velocity 4", 0.25f }, { "Velocity 5", 0.0f }, { "Velocity 6", 0.2f }, { "Velocity 7", 1.0f }, { "Velocity 8", 0.35f } } },
    // 0.10.0 (2026-11-28, the owner's word): as 0.2 to 0.9.0 released them.
    // Noise Hat: white noise through the high pass, accented on the odd 1/16 steps.
    { "noise-hat", { { "VCO 1 Level", 0.0f }, { "VCO 2 Level", 0.0f }, { "Noise Level", 1.0f }, { "VCF Mode", 1.0f }, { "Cutoff", 0.75f }, { "Resonance", 0.3f }, { "VCA Decay", 0.15f }, { "Clock Div", 5.0f }, { "Velocity 2", 0.4f }, { "Velocity 4", 0.4f }, { "Velocity 6", 0.4f }, { "Velocity 8", 0.4f } } },
    // Sync Snarl (0.8.0): VCO 2 hard-synced to VCO 1 (G1), the steps on VCO 2 alone moving the formant, the VCO and VCF
    // EGs sweeping it down inside the hit, FM from VCO 1 on top.
    { "sync-snarl", { { "Seq Pitch Mod", 2.0f }, { "Hard Sync", 1.0f }, { "VCO 1 Freq", 0.3445f }, { "VCO 1 EG Amt", 0.0f }, { "VCO 1 Level", 0.45f }, { "VCO 2 Freq", 0.4028f }, { "VCO 2 EG Amt", 0.15f }, { "VCO 2 Level", 1.0f }, { "VCF EG > VCO 2", 0.12f }, { "1-2 FM Amt", 0.45f }, { "VCO EG > FM 1-2 Amt", 0.25f }, { "VCO Decay", 0.36f }, { "Cutoff", 0.58f }, { "Resonance", 0.58f }, { "VCF Decay", 0.38f }, { "VCA Decay", 0.5f }, { "Volume", 0.76f }, { "Clock Div", 5.0f }, { "Swing", 0.55f }, { "Pitch 2", 0.25f }, { "Pitch 3", 0.1f }, { "Pitch 4", 0.4f }, { "Pitch 5", 0.05f }, { "Pitch 6", 0.33f }, { "Pitch 7", 0.18f }, { "Pitch 8", 0.5f }, { "Velocity 3", 0.85f }, { "Velocity 4", 0.5f }, { "Velocity 5", 0.95f }, { "Velocity 6", 0.55f }, { "Velocity 8", 0.65f } } },
    // FM Toms (0.8.0): six toms down a minor scale and back up (Ping-Pong, Length 6), VCO 2 a fifth over VCO 1 and
    // modulated by it on the strike, both swept down a little, swung.
    { "fm-toms", { { "Quantize", 3.0f }, { "Direction", 2.0f }, { "Length", 6.0f }, { "VCO 1 Freq", 0.4445f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Level", 0.4f }, { "VCO 1 EG Amt", 0.22f }, { "VCO 2 Freq", 0.503f }, { "VCO 2 Wave", 1.0f }, { "VCO 2 Level", 0.9f }, { "VCO 2 EG Amt", 0.22f }, { "1-2 FM Amt", 0.2f }, { "VCO EG > FM 1-2 Amt", 0.4f }, { "VCO Decay", 0.3f }, { "Noise Level", 0.05f }, { "Cutoff", 0.62f }, { "Resonance", 0.2f }, { "VCF EG Amt", 0.25f }, { "VCA Decay", 0.48f }, { "Volume", 0.75f }, { "Clock Div", 5.0f }, { "Swing", 0.6f }, { "Pitch 1", 0.25f }, { "Pitch 2", 0.2f }, { "Pitch 3", 0.1667f }, { "Pitch 4", 0.1167f }, { "Pitch 5", 0.05f }, { "Velocity 1", 0.9f }, { "Velocity 2", 0.7f }, { "Velocity 3", 0.85f }, { "Velocity 4", 0.65f }, { "Velocity 5", 0.95f }, { "Velocity 6", 0.75f } } },
    // Later the same day, at the owner's word, still 0.10.0:
    // Pad Kit (0.5): eight drums on pads 1-8 (Notes: Steps), low to high, brighter the higher (Pitch > Cutoff).
    { "pad-kit", { { "Notes", 1.0f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Freq", 0.3f }, { "VCO 1 EG Amt", 0.5f }, { "VCO Decay", 0.22f }, { "VCO 1 Level", 1.0f }, { "VCO 2 Level", 0.0f }, { "Noise Level", 0.35f }, { "Cutoff", 0.5f }, { "Resonance", 0.15f }, { "VCF EG Amt", 0.35f }, { "VCF Decay", 0.25f }, { "VCA Decay", 0.35f }, { "Pitch > Cutoff", 0.8f }, { "Vel > Cutoff", 0.3f }, { "Clock Div", 5.0f }, { "Pitch 2", 0.25f }, { "Pitch 3", 0.4f }, { "Pitch 4", 0.55f }, { "Pitch 5", 0.7f }, { "Pitch 6", 0.85f }, { "Pitch 7", 1.0f }, { "Pitch 8", 0.6f }, { "Velocity 2", 0.5f }, { "Velocity 3", 0.8f }, { "Velocity 4", 0.5f }, { "Velocity 5", 0.9f }, { "Velocity 6", 0.45f }, { "Velocity 7", 0.7f } } },
    // Stutter Growl (0.8.0): every eighth three times (Ratchet 3) on A1, a new ratio each step (VCO 2 alone), each
    // stutter sweeping VCO 2 down, the FM near its harshest, Chance dropping a step now and then.
    { "stutter-growl", { { "Seq Pitch Mod", 2.0f }, { "VCO 1 Freq", 0.3611f }, { "VCO 1 Level", 0.4f }, { "VCO 1 EG Amt", 0.0f }, { "VCO 2 Freq", 0.4611f }, { "VCO 2 Level", 1.0f }, { "VCO 2 EG Amt", 0.0f }, { "1-2 FM Amt", 0.78f }, { "VCO EG > FM 1-2 Amt", -0.3f }, { "VCO Decay", 0.32f }, { "VCF EG > VCO 2", 0.18f }, { "Cutoff", 0.55f }, { "Resonance", 0.66f }, { "VCF EG Amt", 0.35f }, { "VCF Decay", 0.3f }, { "Noise/VCF Mod", 0.2f }, { "Volume", 0.82f }, { "Ratchet", 3.0f }, { "Chance", 0.9f }, { "Pitch 2", 0.0833f }, { "Pitch 3", -0.1167f }, { "Pitch 4", 0.2f }, { "Pitch 5", 0.05f }, { "Pitch 6", 0.1333f }, { "Pitch 7", -0.0333f }, { "Pitch 8", 0.25f }, { "Velocity 2", 0.7f }, { "Velocity 3", 0.9f }, { "Velocity 6", 0.65f }, { "Velocity 7", 0.85f }, { "Velocity 8", 0.75f } } },
    // FM Pad Kit (0.8.0): eight FM drums on pads 1-8 (Notes: Steps), from a kick up to metal, the higher the brighter.
    { "fm-pad-kit", { { "Notes", 1.0f }, { "VCO 1 Freq", 0.3195f }, { "VCO 1 Wave", 1.0f }, { "VCO 1 Level", 0.3f }, { "VCO 1 EG Amt", 0.35f }, { "VCO 2 Freq", 0.3695f }, { "VCO 2 Wave", 1.0f }, { "VCO 2 Level", 1.0f }, { "VCO 2 EG Amt", 0.35f }, { "1-2 FM Amt", 0.15f }, { "VCO EG > FM 1-2 Amt", 0.5f }, { "VCO Decay", 0.24f }, { "Noise Level", 0.3f }, { "Cutoff", 0.48f }, { "VCF Decay", 0.25f }, { "Pitch > Cutoff", 0.7f }, { "Vel > Cutoff", 0.3f }, { "Volume", 0.75f }, { "Clock Div", 5.0f }, { "Pitch 2", 0.2f }, { "Pitch 3", 0.3f }, { "Pitch 4", 0.4f }, { "Pitch 5", 0.55f }, { "Pitch 6", 0.7f }, { "Pitch 7", 0.85f }, { "Pitch 8", 1.0f }, { "Velocity 2", 0.5f }, { "Velocity 4", 0.5f }, { "Velocity 5", 0.9f }, { "Velocity 6", 0.45f }, { "Velocity 7", 0.7f }, { "Velocity 8", 0.55f } } },
};

inline const RetiredPreset* findRetired (const std::string& key)
{
    for (const auto& r : retiredPresets)
        if (key == r.key)
            return &r;
    return nullptr;
}
} // namespace
