// Anvil's factory presets: the patches the demo renders play (tests/host.cpp checks they are the same values and
// the same sound). A preset sets every parameter: the ones listed here, the rest to their defaults.
//
// 0.8.0 added fifteen presets built around the 1-2 FM after the ten of 0.2 to 0.7. A host may keep a preset's key, so
// a key is never given to another preset.
//
// 0.9.0, the owner's choices (2026-11-28): HYPNOTIK, their patch saved on the MPC, is first in the table and the sound
// a new Anvil opens with (startPreset); eleven presets are gone (Default, Kick, Ratchet Snare, Random Zap, Ping-Pong
// Toms, Gut Wobble, Churn Bass, Rust Scream, FM Pluck Bass, FM Kick, FM Clang), their keys refused from now on and
// never used again (tests/retired_presets.h keeps their values for the fingerprint); Growl Morph and Tidal Morph are
// new patches under their old names and keys. The parameters' own defaults stay as they were: every preset fills the
// values it leaves out from them, and a state from an older version gets them for what it lacks.
//
// 0.10.0, the owner's choices (2026-11-28): six more are gone (Noise Hat, Sync Snarl, FM Toms, Pad Kit, Stutter Growl,
// FM Pad Kit; their keys refused and never used again, their values in tests/retired_presets.h), Acid Steps is now
// called Swing Line, under its old key (a host that kept the key still loads it), and four of the owner's patches from
// the MPC join the end of the list: DIGITS, Gel, Snapperz, Woodblock.
#pragma once

#include "params.h"

#include <cstring>

namespace anvil
{
struct PresetValue
{
    uint32_t id;
    float value;
};

struct Preset
{
    const char* name; // as a host lists it
    const char* key;  // its load key (CLAP preset-load), never changed once released
    const PresetValue* values;
    uint32_t count;
};

namespace presetValues
{
using namespace ParamId;
// Choice values by their place in the list: VCA EG Fast 0, Slow 1; Clock Div 1/2 is 0, 1/4 is 1, 1/8 is 3, 1/16 is
// 5; VCO 1 / VCO 2 Wave 1 is Triangle; VCF Mode 1 is High Pass; Hard Sync 1 is On; Seq Pitch Mod Off 1, VCO 2 2;
// Direction Ping-Pong 2, Random 3; Notes Steps 1; Noise Color Pink 1; Quantize Minor 3, Minor Pent 4, Phrygian 5,
// Fifths 6.

// --- 0.9.0 ---
// HYPNOTIK (the owner's, 2026-11-28): the values of the patch as hdslaveOS saved it on the MPC from Anvil 0.8.0, to
// the bit (tests/host.cpp holds them to that state). VCO 2 alone follows the steps (Seq Pitch Mod: VCO 2), both
// triangles, VCO 2 alone in the mix and deeply modulated by VCO 1, the FM riding a short VCO EG, a resonant low pass,
// 1/16 steps.
constexpr PresetValue hypnotik[] = {
    { vcoDecay, 0.071f }, { fmAmt, 0.417f }, { egFmAmt, 0.60599995f }, { vco1Freq, 0.56f }, { vco1EgAmt, 0.748f },
    { vco1Wave, 1.0f }, { vco2Freq, 0.575f }, { vco2EgAmt, 0.78999996f }, { vco2Wave, 1.0f }, { seqPitchMod, 2.0f },
    { vco1Level, 0.0f }, { vco2Level, 1.0f }, { cutoff, 0.622f }, { resonance, 0.598f }, { vcfDecay, 0.291f },
    { vcfEgAmt, 0.59000003f }, { vcaDecay, 0.572f }, { volume, 0.606f }, { clockDiv, 5.0f }, { pitch1, 0.576f },
    { pitch2, -0.32599998f }, { pitch3, -0.752f }, { pitch4, 0.15799999f }, { pitch5, 0.41799998f },
    { pitch6, 0.55999994f }, { pitch7, -0.912f }, { pitch8, 1.0f }, { velocity2, 1.0f }, { velocity3, 0.693f },
    { velocity4, 1.0f }, { velocity6, 0.0f }, { velocity7, 0.882f }
};

// --- 0.2 to 0.7 ---
constexpr PresetValue fmPerc[] = {
    { fmAmt, 0.25f }, { egFmAmt, 0.7f }, { vcoDecay, 0.3f }, { vco2Level, 1.0f }, { vco1Level, 0.0f }, { cutoff, 0.7f },
    { resonance, 0.4f }, { vcaDecay, 0.35f }, { clockDiv, 5.0f }, { pitch2, 0.4f }, { pitch4, -0.3f }, { pitch6, 0.8f },
    { velocity3, 0.3f }, { velocity7, 0.5f },
};
constexpr PresetValue syncBass[] = {
    { hardSync, 1.0f }, { vco2EgAmt, 0.6f }, { vco1Freq, 0.3f }, { vco2Freq, 0.45f }, { vco1Level, 0.3f }, { vco2Level, 0.9f },
    { cutoff, 0.4f }, { resonance, 0.55f }, { vcfEgAmt, 0.5f }, { vcaEg, 1.0f }, { vcaDecay, 0.5f }, { clockDiv, 5.0f },
    { pitch1, 0.0f }, { pitch3, 0.5f }, { pitch5, -0.4f }, { pitch8, 0.25f },
};
// 0.5: patches for what 0.3 to 0.5 added.
// Swing Line (Acid Steps until 0.10.0, renamed at the owner's word; its key is still acid-steps): a bassline in a key,
// Minor Pent from the VCOs' pitch, 7 steps swung, the cutoff following each step's pitch and velocity.
constexpr PresetValue acidSteps[] = {
    { vco1Freq, 0.34f }, { vco2Freq, 0.342f }, { vco1Level, 0.7f }, { vco2Level, 0.6f }, { vco1EgAmt, 0.0f }, { vco2EgAmt, 0.0f },
    { vcoDecay, 0.3f }, { cutoff, 0.42f }, { resonance, 0.6f }, { vcfEgAmt, 0.45f }, { vcfDecay, 0.33f }, { vcaDecay, 0.42f },
    { clockDiv, 5.0f }, { length, 7.0f }, { swing, 0.58f }, { quantize, 4.0f }, { pitchCutoff, 0.5f }, { velCutoff, 0.4f },
    { pitch3, 0.2f }, { pitch4, 0.05f }, { pitch6, 0.117f }, { pitch7, 0.083f },
    { velocity2, 0.5f }, { velocity3, 0.8f }, { velocity4, 0.6f }, { velocity5, 1.0f }, { velocity6, 0.4f }, { velocity7, 0.7f },
};

// --- 0.8.0: the FM set ---
// VCO 1 modulates VCO 2 (1-2 FM), so VCO 2's pitch against VCO 1's is the FM ratio. The VCO knobs sit on notes:
// knob = log2 (Hz / 4.5) / 10, so 0.3195 is E1, 0.3278 F1, 0.3445 G1, 0.3611 A1, 0.3861 C2, 0.4611 A2, 0.5861 C4;
// +0.1 is an octave up. A step's Pitch is semitones / 60 (0.0833 is 5, 0.1167 is 7, 0.2 is 12).
// With Seq Pitch Mod on VCO 2 (2) the steps move VCO 2 alone: the note stays on VCO 1 and every step is a new ratio.
//
// Growl Morph (redesigned in 0.9.0 at the owner's word): a bass that talks. A triangle sub on F1 under VCO 2, which
// the steps throw to a new ratio each time, up to an octave and a fifth (VCO 2 alone). Seven steps of 1/16, swung, so
// the phrase lands somewhere else in every bar. Inside each hit the FM blooms as the VCO EG falls (VCO EG > FM
// negative), while the filter snaps open and closes as VCO 2 slides up (VCF EG > VCO 2 negative): a "wow" that the
// loud steps (Vel > Cutoff) push brighter and the quiet ones barely open.
constexpr PresetValue growlMorph[] = {
    { seqPitchMod, 2.0f }, { vco1Freq, 0.3278f }, { vco1Wave, 1.0f }, { vco1EgAmt, 0.0f }, { vco1Level, 0.55f },
    { vco2Freq, 0.4278f }, { vco2EgAmt, 0.0f }, { vco2Level, 1.0f }, { fmAmt, 0.55f }, { egFmAmt, -0.6f },
    { vcoDecay, 0.5f }, { vcfEgVco2, -0.15f }, { cutoff, 0.42f }, { resonance, 0.65f }, { vcfEgAmt, 0.45f },
    { vcfDecay, 0.42f }, { velCutoff, 0.35f }, { noiseVcfMod, 0.12f }, { vcaDecay, 0.5f }, { volume, 0.88f },
    { clockDiv, 5.0f }, { length, 7.0f }, { swing, 0.57f }, { pitch2, 0.2f }, { pitch3, 0.1167f }, { pitch4, 0.3167f },
    { pitch5, 0.05f }, { pitch6, 0.25f }, { pitch7, -0.0833f }, { velocity1, 1.0f }, { velocity2, 0.45f },
    { velocity3, 0.8f }, { velocity4, 0.35f }, { velocity5, 1.0f }, { velocity6, 0.55f }, { velocity7, 0.7f }
};
// Ratio Steps: FM laid bare. Two triangles on C2, only VCO 2 heard; the steps walk VCO 2 alone through the ratios 1,
// 1.5, 2, 3 and 4 and back (Quantize Fifths): the note holds while the tone steps. Brightest on each attack.
constexpr PresetValue ratioSteps[] = {
    { seqPitchMod, 2.0f }, { quantize, 6.0f }, { vco1Freq, 0.3861f }, { vco1Wave, 1.0f }, { vco1Level, 0.0f },
    { vco1EgAmt, 0.0f }, { vco2Freq, 0.3861f }, { vco2Wave, 1.0f }, { vco2Level, 1.0f }, { vco2EgAmt, 0.0f },
    { fmAmt, 0.5f }, { egFmAmt, 0.45f }, { vcoDecay, 0.4f }, { cutoff, 0.78f }, { resonance, 0.2f },
    { vcfEgAmt, 0.2f }, { vcaDecay, 0.45f }, { volume, 0.8f }, { clockDiv, 5.0f }, { pitch2, 0.1167f },
    { pitch3, 0.2f }, { pitch4, 0.3167f }, { pitch5, 0.4f }, { pitch6, 0.3167f }, { pitch7, 0.2f },
    { pitch8, 0.1167f }, { velocity2, 0.7f }, { velocity3, 0.85f }, { velocity4, 0.7f }, { velocity6, 0.7f },
    { velocity7, 0.85f }, { velocity8, 0.7f }
};
// Tidal Morph (redesigned in 0.9.0 at the owner's word): a drone on C2 that comes in and goes out like the sea. Quarter
// notes ping-pong over seven steps (twelve beats round, so it lines up with the bar only every three), their velocity
// rising from 30 % to full and falling back: the tide. Each step sets VCO 2 alone to a new ratio (1, 1.5, 2, 1.25,
// 3, 1.68, 4, a few a hair off so they beat). Inside each note the FM blooms as the VCO EG falls, the filter, closed
// at the strike, opens as the VCF EG falls (VCF EG negative) while VCO 2 slides up, and the slow VCA swells it in.
// The higher the tide the wider it opens (Vel > Cutoff); pink noise through the filter is the surf.
constexpr PresetValue tidalMorph[] = {
    { seqPitchMod, 2.0f }, { vco1Freq, 0.3861f }, { vco1Wave, 1.0f }, { vco1Level, 0.55f }, { vco1EgAmt, 0.0f },
    { vco2Freq, 0.3861f }, { vco2Level, 0.85f }, { vco2EgAmt, 0.0f }, { fmAmt, 0.6f }, { egFmAmt, -0.45f },
    { vcoDecay, 0.62f }, { vcfEgVco2, -0.14f }, { cutoff, 0.55f }, { resonance, 0.62f }, { vcfDecay, 0.62f },
    { vcfEgAmt, -0.5f }, { velCutoff, 0.6f }, { noiseColor, 1.0f }, { noiseLevel, 0.22f }, { noiseVcfMod, 0.1f },
    { vcaEg, 1.0f }, { vcaDecay, 0.8f }, { volume, 0.72f }, { clockDiv, 1.0f }, { length, 7.0f }, { direction, 2.0f },
    { pitch2, 0.117f }, { pitch3, 0.2017f }, { pitch4, 0.065f }, { pitch5, 0.3167f }, { pitch6, 0.15f }, { pitch7, 0.4f },
    { velocity1, 0.3f }, { velocity2, 0.45f }, { velocity3, 0.6f }, { velocity4, 0.75f }, { velocity5, 0.9f },
    { velocity6, 1.0f }, { velocity7, 0.95f }
};
// Glass Bells: C minor pentatonic; VCO 2 the note (C4), VCO 1 below it at 1 : 1.41 so the partials ring
// inharmonic, the FM deep on the strike and fading; the steps move both VCOs, keeping the ratio.
constexpr PresetValue glassBells[] = {
    { quantize, 4.0f }, { vco1Freq, 0.5361f }, { vco1Wave, 1.0f }, { vco1Level, 0.0f }, { vco1EgAmt, 0.0f },
    { vco2Freq, 0.5861f }, { vco2Wave, 1.0f }, { vco2Level, 1.0f }, { vco2EgAmt, 0.0f }, { fmAmt, 0.2f },
    { egFmAmt, 0.6f }, { vcoDecay, 0.45f }, { cutoff, 0.85f }, { resonance, 0.1f }, { vcfEgAmt, 0.0f },
    { vcaDecay, 0.62f }, { volume, 0.55f }, { clockDiv, 5.0f }, { swing, 0.55f }, { pitch2, 0.05f },
    { pitch3, 0.1167f }, { pitch4, 0.1667f }, { pitch5, 0.2f }, { pitch6, 0.1667f }, { pitch7, 0.1167f },
    { pitch8, 0.25f }, { velocity4, 0.55f }, { velocity5, 0.95f }, { velocity7, 0.75f }, { velocity8, 0.7f }
};
// Metal Hats: hats from FM alone, two square VCOs near 1 and 1.47 kHz at full FM depth, a little noise, through the
// high pass; each step tints VCO 2 a little (VCO 2 alone), accents on the beat.
constexpr PresetValue metalHats[] = {
    { seqPitchMod, 2.0f }, { vco1Freq, 0.7796f }, { vco1Level, 0.3f }, { vco1EgAmt, 0.0f }, { vco2Freq, 0.8352f },
    { vco2Level, 1.0f }, { vco2EgAmt, 0.0f }, { fmAmt, 0.85f }, { vcoDecay, 0.2f }, { noiseLevel, 0.35f },
    { vcfMode, 1.0f }, { cutoff, 0.7f }, { resonance, 0.3f }, { vcfEgAmt, 0.1f }, { vcfDecay, 0.2f },
    { vcaDecay, 0.25f }, { volume, 0.8f }, { clockDiv, 5.0f }, { pitch2, 0.01f }, { pitch3, -0.008f },
    { pitch4, 0.015f }, { pitch6, 0.006f }, { pitch7, -0.012f }, { pitch8, 0.02f }, { velocity2, 0.35f },
    { velocity3, 0.65f }, { velocity4, 0.35f }, { velocity5, 0.9f }, { velocity6, 0.35f }, { velocity7, 0.65f },
    { velocity8, 0.5f }
};
// --- 0.10.0: the owner's patches ---
// Four patches its owner made and saved on the MPC with Anvil 0.9.0 under hdslaveOS 0.10.0-hdslave.1 (2026-11-28), in
// the names they gave them; the values are the saved states', to the bit (tests/host.cpp holds them to those bytes).
// DIGITS: VCO 2 alone in the mix, a triangle modulated by VCO 1's with the FM at full depth on the strike and the VCO
// EG at its shortest, the filter wide open and resonant, steps up to 3.7 octaves high on VCO 2 alone, 1/16.
constexpr PresetValue digits[] = {
    { vcoDecay, 0.0f }, { fmAmt, 0.496f }, { egFmAmt, 1.0f }, { vco1Freq, 0.352f }, { vco1EgAmt, -0.055999994f },
    { vco1Wave, 1.0f }, { vco2Freq, 0.525f }, { vco2EgAmt, 0.44799995f }, { vco2Wave, 1.0f }, { seqPitchMod, 2.0f },
    { vco1Level, 0.0f }, { vco2Level, 1.0f }, { cutoff, 1.0f }, { resonance, 0.686f }, { vcfDecay, 0.622f },
    { vcfEgAmt, 0.30799997f }, { vcaDecay, 0.528f }, { volume, 0.606f }, { velCutoff, 0.0075000525f },
    { clockDiv, 5.0f }, { pitch1, 0.638f }, { pitch2, 0.544f }, { pitch3, 0.39600003f }, { pitch4, 0.73800004f },
    { pitch5, 0.36800003f }, { pitch6, 0.20599997f }, { pitch7, 0.55999994f }, { pitch8, 0.29400003f },
    { velocity2, 1.0f }, { velocity3, 1.0f }, { velocity4, 1.0f }, { velocity6, 1.0f }, { velocity7, 0.882f },
    { velocity8, 1.0f }
};
// Gel: Sync Bass's sync sweep and steps, VCO 1 about three semitones lower, from a darker cutoff a deeper and longer
// filter envelope.
constexpr PresetValue gel[] = {
    { vcoDecay, 0.359f }, { egFmAmt, 0.024000049f }, { vco1Freq, 0.276f }, { vco2Freq, 0.45f }, { vco2EgAmt, 0.6f },
    { hardSync, 1.0f }, { vco1Level, 0.3f }, { vco2Level, 0.9f }, { cutoff, 0.371f }, { resonance, 0.55f },
    { vcfDecay, 0.559f }, { vcfEgAmt, 0.814f }, { vcaEg, 1.0f }, { vcaDecay, 0.5f }, { clockDiv, 5.0f },
    { pitch3, 0.5f }, { pitch5, -0.4f }, { pitch8, 0.25f }
};
// Snapperz: VCO 1 at the bottom of its range, swept up by its EG at full depth into VCO 2 at full FM-envelope depth,
// the filter open and its EG at full depth, the steps on VCO 2 alone, the velocities varied.
constexpr PresetValue snapperz[] = {
    { vcoDecay, 0.181f }, { egFmAmt, 1.0f }, { vco1Freq, 0.0f }, { vco1EgAmt, 1.0f }, { vco1Wave, 1.0f },
    { vco2Freq, 0.419f }, { vco2EgAmt, 0.678f }, { vco2Wave, 1.0f }, { seqPitchMod, 2.0f }, { vco1Level, 0.0f },
    { vco2Level, 1.0f }, { cutoff, 1.0f }, { resonance, 0.598f }, { vcfDecay, 0.559f }, { vcfEgAmt, 1.0f },
    { vcaDecay, 0.548f }, { volume, 0.606f }, { clockDiv, 5.0f }, { pitch1, -0.222f }, { pitch2, 0.20000005f },
    { pitch3, 0.51199996f }, { pitch4, 0.73399997f }, { pitch5, 0.666f }, { pitch6, 0.57000005f },
    { pitch7, 0.24399996f }, { pitch8, 0.36800003f }, { velocity2, 0.689f }, { velocity3, 0.599f },
    { velocity4, 0.338f }, { velocity6, 0.675f }, { velocity7, 0.61f }, { velocity8, 0.448f }
};
// Woodblock: VCO 1 high (about 545 Hz) modulating VCO 2 (about 80 Hz), the FM at full depth on the strike and the VCO
// EG at its shortest; the steps on VCO 2 alone, steps 2 to 8 and the velocities as Snapperz's.
constexpr PresetValue woodblock[] = {
    { vcoDecay, 0.0f }, { fmAmt, 0.551f }, { egFmAmt, 1.0f }, { vco1Freq, 0.692f }, { vco1EgAmt, -0.102f },
    { vco1Wave, 1.0f }, { vco2Freq, 0.414f }, { vco2EgAmt, 0.32200003f }, { vco2Wave, 1.0f }, { seqPitchMod, 2.0f },
    { vco1Level, 0.0f }, { vco2Level, 1.0f }, { cutoff, 0.543f }, { resonance, 0.598f }, { vcfDecay, 0.256f },
    { vcfEgAmt, 0.76400006f }, { vcaDecay, 0.547f }, { volume, 0.606f }, { clockDiv, 5.0f }, { pitch1, 0.576f },
    { pitch2, 0.544f }, { pitch3, 0.51199996f }, { pitch4, 0.73399997f }, { pitch5, 0.666f }, { pitch6, 0.57000005f },
    { pitch7, 0.24399996f }, { pitch8, 0.36800003f }, { velocity2, 0.689f }, { velocity3, 0.599f },
    { velocity4, 0.338f }, { velocity6, 0.675f }, { velocity7, 0.61f }, { velocity8, 0.448f }
};

// Zinc Hats Alt keeps Metal Hats' accents and step pitches. A triangle on VCO 1, less FM and a short low-pass
// sweep bring the ring down around 1.8 kHz while the noise gives the strike a bright edge.
constexpr PresetValue zincHats[] = {
    { seqPitchMod, 2.0f }, { vco1Freq, 0.5809f }, { vco1Wave, 1.0f }, { vco1Level, 0.636f }, { vco1EgAmt, 0.0f }, { vco2Freq, 0.8131f },
    { vco2Level, 1.0f }, { vco2EgAmt, 0.0f }, { fmAmt, 0.5155f }, { vcoDecay, 0.2f }, { noiseLevel, 0.6138f },
    { vcfMode, 0.0f }, { cutoff, 0.7331f }, { resonance, 0.6548f }, { vcfEgAmt, 0.5539f }, { vcfDecay, 0.0295f },
    { vcaDecay, 0.2729f }, { volume, 0.8f }, { clockDiv, 5.0f }, { pitch2, 0.01f }, { pitch3, -0.008f },
    { pitch4, 0.015f }, { pitch6, 0.006f }, { pitch7, -0.012f }, { pitch8, 0.02f }, { velocity2, 0.35f },
    { velocity3, 0.65f }, { velocity4, 0.35f }, { velocity5, 0.9f }, { velocity6, 0.35f }, { velocity7, 0.65f },
    { velocity8, 0.5f }
};
} // namespace presetValues

#define ANVIL_PRESET(name, key, list) Preset { name, key, list, (uint32_t) (sizeof (list) / sizeof (list[0])) }
// The presets, in the order preset discovery lists them. HYPNOTIK leads it (0.9.0, the owner's choice), and is the
// sound a new Anvil opens with; the rest keep their order after it, and later presets go at the end. A host may sort
// them: hdslaveOS's PRESETS page lists them by name, A to Z (HYPNOTIK sixth of the fourteen), its user presets after them.
inline const Preset presetTable[] = {
    ANVIL_PRESET ("HYPNOTIK", "hypnotik", presetValues::hypnotik),
    ANVIL_PRESET ("FM Perc", "fm-perc", presetValues::fmPerc),
    ANVIL_PRESET ("Sync Bass", "sync-bass", presetValues::syncBass),
    ANVIL_PRESET ("Swing Line", "acid-steps", presetValues::acidSteps), // named Acid Steps until 0.10.0
    // 0.8.0
    ANVIL_PRESET ("Growl Morph", "growl-morph", presetValues::growlMorph),
    ANVIL_PRESET ("Ratio Steps", "ratio-steps", presetValues::ratioSteps),
    ANVIL_PRESET ("Tidal Morph", "tidal-morph", presetValues::tidalMorph),
    ANVIL_PRESET ("Glass Bells", "glass-bells", presetValues::glassBells),
    ANVIL_PRESET ("Metal Hats", "metal-hats", presetValues::metalHats),
    // 0.10.0: the owner's patches
    ANVIL_PRESET ("DIGITS", "digits", presetValues::digits),
    ANVIL_PRESET ("Gel", "gel", presetValues::gel),
    ANVIL_PRESET ("Snapperz", "snapperz", presetValues::snapperz),
    ANVIL_PRESET ("Woodblock", "woodblock", presetValues::woodblock),
    ANVIL_PRESET ("Zinc Hats Alt", "zinc-hats", presetValues::zincHats),
};
#undef ANVIL_PRESET
constexpr uint32_t presetCount = sizeof (presetTable) / sizeof (presetTable[0]);
// The patch a new Anvil opens with (pluginInit): HYPNOTIK, first in the table.
inline const Preset& startPreset = presetTable[0];

inline const Preset* findPreset (const char* key)
{
    if (key == nullptr)
        return nullptr;
    for (const auto& p : presetTable)
        if (std::strcmp (p.key, key) == 0)
            return &p;
    return nullptr;
}

// Every parameter's value under `preset`, in the table's order (buttons at 0).
inline void presetValuesOf (const Preset& preset, float* out)
{
    for (uint32_t i = 0; i < paramCount; ++i)
        out[i] = paramTable[i].def;
    for (uint32_t n = 0; n < preset.count; ++n)
    {
        const int index = paramIndex (preset.values[n].id);
        if (index >= 0 && paramTable[index].kind != Kind::button)
            out[index] = clampParam (paramTable[index], preset.values[n].value);
    }
}
} // namespace anvil
