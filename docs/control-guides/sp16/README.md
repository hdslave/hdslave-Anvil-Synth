# Anvil controls on SP-16

Shape two oscillators and a noise source with an eight-step pitch and velocity sequence.

Controls for **0.11.12**. The annotated images show 0.11.4. Tap a tab to open it. On VCO and SEQ, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank.

On STEPS, **STEP** points to knobs 1 and 2. **PATCH** spans knobs 3 through 6, with a line down at each end. On VCF, VCA and SEQ, tap a step in the small sequence display and drag the Pitch or Velocity card below it. For extra output level, use MIX knob 5.

[![Anvil on SP-16 with labeled controls](overview.webp)](overview.webp)

<details>
<summary>Read the image labels as text</summary>

**Select a step and shape the groove**

| Control | What it does |
| --- | --- |
| Clock and groove | The strip shows clock division, direction, length, swing and scale. |
| Pitch lanes | Tap to select a step. Drag its pitch bar or value up or right to raise the pitch, down or left to lower it. |
| Velocity | Drag the lower bar or percentage in the same directions to adjust the strength of the hit. |
| Run | Start or stop the internal sequencer with the Run control. |
| Page tabs | Open the oscillator, mixer, filter, amplifier or sequencer controls and put them on the encoders. Tap the open tab to put them back there; on VCO and SEQ that switches banks. |
| Audition | Audition the selected step. Trig and Adv fire or advance the sequence. |

</details>

## Playing it on a track

The sequence plays with the song while **Run** is on, from the place the song has in the pattern. Notes play over it without moving it.

| Notes | What they play |
| --- | --- |
| Run on, or Notes: Steps | MIDI notes 36 to 43 play steps 1 to 8, and 44 to 51 the same steps again. Each 16 notes higher or lower play them an octave up or down. |
| Run off, Notes: Pitch | Every note plays the voice at its own pitch. Note 36 plays the Freq knobs as they are. |

**TRANSPOSE** on the HOME page moves the whole voice, the sequence included, from the next hit that starts. The hit sounding and the rest of its step's Ratchet hits keep their pitch. Both oscillators move, whatever Seq Pitch Mod is set to, and Pitch > Cutoff follows. The steps keep their written pitch, and a saved sound does not include it. This needs a DriftOS that offers TRANSPOSE to plug-ins. Earlier ones add it to the notes they send, and those pick other steps.

## Parameter sheets

[Step 01 through Mix](#controls-01) · [VCF through Seq 2/2](#controls-02)

<a id="controls-01"></a>

## Step 01 through Mix

[![Anvil control assignments for Step 01, VCO 1/2, VCO 2/2, Mix](controls-01.webp)](controls-01.webp)

<details>
<summary>Read the image labels as text</summary>

**Step 01**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. The numbered strips below identify the physical encoders beneath the display. |
| Encoder 1 · Pitch 1 | Set the pitch offset of this step. |
| Encoder 2 · Velocity 1 | Set the strength of this step’s envelope trigger. |
| Encoder 3 · Cutoff | Move the filter’s cutoff frequency. |
| Encoder 4 · Resonance | Emphasize frequencies around the cutoff. |
| Encoder 5 · VCF Decay | Set how long the filter envelope takes to fall. |
| Encoder 6 · VCA Decay | Set how long the volume envelope takes to fall. |

**VCO 1/2**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · VCO 1 Freq | Tune oscillator 1. |
| Encoder 2 · VCO 1 EG Amt | Set how far the pitch envelope sweeps oscillator 1. |
| Encoder 3 · VCO 1 Wave | Choose the waveform for oscillator 1. |
| Encoder 4 · VCO 2 Freq | Tune oscillator 2. |
| Encoder 5 · VCO 2 EG Amt | Set how far the pitch envelope sweeps oscillator 2. |
| Encoder 6 · VCO 2 Wave | Choose the waveform for oscillator 2. |

**VCO 2/2**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · VCO Decay | Set how quickly the oscillator pitch envelope falls. |
| Encoder 2 · 1-2 FM Amt | Modulate oscillator 2’s frequency with oscillator 1. |
| Encoder 3 · VCO EG > FM 1-2 Amt | Make the pitch envelope vary the amount of FM during a hit. |
| Encoder 4 · Seq Pitch Mod | Route step pitch to both oscillators, oscillator 2 or neither. |
| Encoder 5 · Hard Sync | Restart oscillator 2’s cycle from oscillator 1 for sharper harmonics. |

**Mix**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · VCO 1 Level | Mix oscillator 1 into the sound. |
| Encoder 2 · Noise Level | Set the noise contribution to the mix. |
| Encoder 3 · VCO 2 Level | Mix oscillator 2 into the sound. |
| Encoder 4 · Noise Color | Choose brighter white noise or darker pink noise. |
| Encoder 5 · Output Boost | Add 0 to +12 dB before soft limiting. Start at 0 dB and watch the track meter as you turn it up. |

</details>

<a id="controls-02"></a>

## VCF through Seq 2/2

[![Anvil control assignments for VCF, VCA, Seq 1/2, Seq 2/2](controls-02.webp)](controls-02.webp)

<details>
<summary>Read the image labels as text</summary>

**VCF**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · Cutoff | Move the filter’s cutoff frequency. |
| Encoder 2 · Resonance | Emphasize frequencies around the cutoff. |
| Encoder 3 · VCF Mode | Switch the ladder filter between low-pass and high-pass. |
| Encoder 4 · VCF Decay | Set how long the filter envelope takes to fall. |
| Encoder 5 · VCF EG Amt | Set how far the envelope sweeps filter cutoff. |
| Encoder 6 · Noise/VCF Mod | Modulate filter cutoff with the noise source. |

**VCA**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · VCA EG | Choose a fast or slow attack for the amplitude envelope. |
| Encoder 2 · VCA Decay | Set how long the volume envelope takes to fall. |
| Encoder 3 · Volume | Set the final output level. |
| Encoder 4 · Vel > Cutoff | Use step velocity to sweep the filter cutoff. |
| Encoder 5 · Pitch > Cutoff | Make cutoff follow the pitch of the step. |
| Encoder 6 · VCF EG > VCO 2 | Sweep oscillator 2’s pitch with the filter envelope. |

**Seq 1/2**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · Clock Div | Choose the musical interval between sequencer steps. |
| Encoder 2 · Length | Set how many steps play before the pattern repeats. |
| Encoder 3 · Swing | Delay the second step of each pair to add swing. |
| Encoder 4 · Direction | Choose the order in which the steps play. |
| Encoder 5 · Chance | Set the probability that a step will sound. |
| Encoder 6 · Ratchet | Divide a step into repeated hits. |

**Seq 2/2**

| Control | What it does |
| --- | --- |
| On the instrument | Tap a tab. On VCO and Seq, tap a bank or turn SELECT to switch banks. The host encoders follow the active bank. |
| Encoder 1 · Quantize | Snap pitches to the selected tuning or scale. |
| Encoder 2 · Notes | While stopped, choose chromatic pitches or individual sequence steps. |
| Encoder 3 · Run | Enable or stop sequencer playback. |

</details>

[Back to the project README](../../../README.md)
