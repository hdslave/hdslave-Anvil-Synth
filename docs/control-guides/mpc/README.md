# Anvil controls on MPC Sample

Shape two oscillators and a noise source with an eight-step pitch and velocity sequence.

Interface version **0.11.4**. Minus and Plus switch groups. The wheel selects a step or parameter. Use the three pots shown beneath the page.

[![Anvil on MPC Sample with labeled controls](overview.webp)](overview.webp)

<details>
<summary>Read the image labels as text</summary>

**Program an eight-step percussion line**

| Control | What it does |
| --- | --- |
| Step division | Choose the time between steps on the Seq page. |
| Pitch lane | Turn the wheel to select a step. K1 sets its oscillator pitch offset. |
| Velocity lane | K2 sets how strongly the selected step triggers the envelopes. |
| Run | The status box shows whether the internal sequencer is enabled. |
| Quantize | The scale readout shows how the steps’ pitches are snapped. |
| Cutoff | K3 opens or closes the ladder filter while the sequence plays. |

</details>

## Parameter sheets

[Steps through VCF](#controls-01) · [VCA through Sequencer](#controls-02)

<a id="controls-01"></a>

## Steps through VCF

[![Anvil control assignments for Steps, VCO, Mix, VCF](controls-01.webp)](controls-01.webp)

<details>
<summary>Read the image labels as text</summary>

**Steps**

| Control | What it does |
| --- | --- |
| How to use it | Select any of the eight steps with the wheel. K1 and K2 edit that step’s pitch and velocity. Push auditions it. |
| K1 · Pitch 1 | Set the pitch offset of this step. |
| K2 · Velocity 1 | Set the strength of this step’s envelope trigger. |
| K3 · Cutoff | Move the filter’s cutoff frequency. |

**VCO**

| Control | What it does |
| --- | --- |
| How to use it | Minus and Plus switch groups. The wheel selects a step or parameter. Use the three pots shown beneath the page. |
| K1 · VCO Decay | Set how quickly the oscillator pitch envelope falls. |
| K2 · 1-2 FM Amt | Modulate oscillator 2’s frequency with oscillator 1. |
| K3 · VCO EG > FM 1-2 Amt | Make the pitch envelope vary the amount of FM during a hit. |
| K1 · VCO 1 Freq | Tune oscillator 1. |
| K2 · VCO 1 EG Amt | Set how far the pitch envelope sweeps oscillator 1. |
| K3 · VCO 1 Wave | Choose the waveform for oscillator 1. |
| K1 · VCO 2 Freq | Tune oscillator 2. |
| K2 · VCO 2 EG Amt | Set how far the pitch envelope sweeps oscillator 2. |
| K3 · VCO 2 Wave | Choose the waveform for oscillator 2. |
| K2 · Seq Pitch Mod | Route step pitch to both oscillators, oscillator 2 or neither. |
| K3 · Hard Sync | Restart oscillator 2’s cycle from oscillator 1 for sharper harmonics. |

**Mix**

| Control | What it does |
| --- | --- |
| How to use it | Minus and Plus switch groups. The wheel selects a step or parameter. Use the three pots shown beneath the page. |
| K1 · VCO 1 Level | Mix oscillator 1 into the sound. |
| K2 · Noise Level | Set the noise contribution to the mix. |
| K3 · VCO 2 Level | Mix oscillator 2 into the sound. |
| K3 · Noise Color | Choose brighter white noise or darker pink noise. |

**VCF**

| Control | What it does |
| --- | --- |
| How to use it | Minus and Plus switch groups. The wheel selects a step or parameter. Use the three pots shown beneath the page. |
| K1 · Cutoff | Move the filter’s cutoff frequency. |
| K2 · Resonance | Emphasize frequencies around the cutoff. |
| K3 · VCF Mode | Switch the ladder filter between low-pass and high-pass. |
| K1 · VCF Decay | Set how long the filter envelope takes to fall. |
| K2 · VCF EG Amt | Set how far the envelope sweeps filter cutoff. |
| K3 · Noise/VCF Mod | Modulate filter cutoff with the noise source. |

</details>

<a id="controls-02"></a>

## VCA through Sequencer

[![Anvil control assignments for VCA, Patch, Sequencer](controls-02.webp)](controls-02.webp)

<details>
<summary>Read the image labels as text</summary>

**VCA**

| Control | What it does |
| --- | --- |
| How to use it | Minus and Plus switch groups. The wheel selects a step or parameter. Use the three pots shown beneath the page. |
| K1 · VCA EG | Choose a fast or slow attack for the amplitude envelope. |
| K2 · VCA Decay | Set how long the volume envelope takes to fall. |
| K3 · Volume | Set the final output level. |

**Patch**

| Control | What it does |
| --- | --- |
| How to use it | Minus and Plus switch groups. The wheel selects a step or parameter. Use the three pots shown beneath the page. |
| K1 · Vel > Cutoff | Use step velocity to sweep the filter cutoff. |
| K2 · Pitch > Cutoff | Make cutoff follow the pitch of the step. |
| K3 · VCF EG > VCO 2 | Sweep oscillator 2’s pitch with the filter envelope. |

**Sequencer**

| Control | What it does |
| --- | --- |
| How to use it | Select Trigger and push to fire the current hit. Advance moves forward one step. The Run switch follows the host clock. |
| K1 · Clock Div | Choose the musical interval between sequencer steps. |
| K2 · Length | Set how many steps play before the pattern repeats. |
| K3 · Swing | Delay the second step of each pair to add swing. |
| K1 · Direction | Choose the order in which the steps play. |
| K2 · Chance | Set the probability that a step will sound. |
| K3 · Ratchet | Divide a step into repeated hits. |
| K1 · Quantize | Snap pitches to the selected tuning or scale. |
| K2 · Notes | While stopped, choose chromatic pitches or individual sequence steps. |
| K3 · Run | Enable or stop sequencer playback. |

</details>

[Back to the project README](../../../README.md)
