# hdslave Anvil — macOS (and Windows) Desktop CLAP Plug-in

Separate desktop CLAP build of **hdslave Anvil** for **FL Studio** (2024+) and any other CLAP host on macOS (Apple Silicon / Intel) and Windows (x64).

![Eight-step percussion sequence running in Anvil](assets/desktop-preview.webp)

- **Multi-Screen MPC Dashboard:** displays all of hdslave Anvil's native MPC screens simultaneously on one resizable Retina/HiDPI panel (with the hardware `K1`–`K3` footer panels removed) and direct mouse, trackpad, and touch control over every parameter, plot, sequencer, and pad.
- **Standalone from the MPC Sample build:** this directory is completely separate from the MPC Sample build in the repository root (`../src`, `../build.sh`). GitHub releases remain MPC Sample-only for now while the desktop builds are being finalized.

Version 0.6.0 has the MPC and SP-16 builds' presets: the same thirteen, in the same order and under the same keys,
HYPNOTIK first, and a new Anvil opens on HYPNOTIK's values as it does there. Through 0.5.7 the desktop build still had
the ten presets of the MPC build's 0.2 to 0.7 and opened at the parameters' defaults. The keys the MPC build retired
in its 0.9.0 and 0.10.0 (Default, Kick, Noise Hat, Pad Kit and the others) load nothing here either. A project saved
with an earlier desktop build keeps its own values, so it sounds as it did. `src/presets.h` is the MPC build's
`../src/presets.h`, byte for byte: `preset_test` fails if the two differ, and checks the list, the retired keys, and
that a new Anvil and each of the owner's MPC patches save exactly the bytes they saved on the MPC.

The panel's preset box names HYPNOTIK (`01/13`) in a new Anvil, and the preset the panel's own `<` `>` or list, or the
host's preset browser, loaded last. Once a saved state loads (a project reopening), it names none (`00/13 CUSTOM`;
the other hdslave desktop panels say DEFAULT there), and `<` `>` start again from the ends of the list. `host_test` checks the thirteen the panel lists and each of these.

The sequence a preset sets plays as on the MPC; a MIDI note does not. The desktop engine's **Notes** control keeps its
0.5 meaning: at index 0 (**Trigger**), a note plays the step the sequence is on. The MPC build calls that index
**Pitch**: since its 0.6.0 there, a note plays a step pad, or the key's own pitch with Run off.

Version 0.5.7 has the MPC build's load fixes (its 0.6.2 and 0.11.5). A state or preset loaded while Anvil plays
settles every glide at the next block: loading Volume 0 over a ringing hit is silence there once the decimator has
emptied (some two dozen frames), not a ~1 ms ease down. And a block that runs while a load is being written takes the whole load,
settled, or none of it, even with a page edit still waiting when the load starts. `load_test` builds the plug-in with
a hook at each step of a load, runs a block there, and finds the same output, to the bit, as with that block before
the load or after it; it fails on 0.5.6, where a load never settled and a block partway through one could take part of
it. It is not built with MSVC.

0.5.7 also drops a panel edit still waiting to go to the plug-in when a state or preset loads, instead of applying
it over the load and telling the host, and a drag held across a load stops there instead of writing back the value it
began on. `host_test` checks both for every kind of load.

## hdslave plug-in license

You may use these plug-ins to make, perform, record and sell music, including paid client work, without royalties or credit to hdslave. You may share complete, unchanged official releases for free with their notices intact. Selling the software, including it in a paid product or subscription, or distributing a modified version requires prior written permission from hdslave. Third-party components keep their own licenses. [Full plug-in license](../LICENSE.txt).

## Build & Install (macOS)

Requires Xcode Command Line Tools and CMake 3.20+ (Ninja optional):

```bash
cd mac-clap
./build-macos.sh
./install-macos.sh
```

`install-macos.sh` builds, ad-hoc signs, tests, and installs `Anvil.clap` to `/Library/Audio/Plug-Ins/CLAP/` (pass `--user` to install to `~/Library/Audio/Plug-Ins/CLAP/`). Quit and reopen FL Studio after reinstalling so macOS reloads the updated bundle.

## Build (Windows x64)

```powershell
cd mac-clap
.\build-windows.ps1
```

Copy `build\windows\clap\Release\Anvil.clap` to `C:\Program Files\Common Files\CLAP\`.
