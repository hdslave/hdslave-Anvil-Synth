# hdslave Anvil — macOS (and Windows) Desktop CLAP Plug-in

Separate desktop CLAP build of **hdslave Anvil** for **FL Studio** (2024+) and any other CLAP host on macOS (Apple Silicon / Intel) and Windows (x64).

![Eight-step percussion sequence running in Anvil](assets/desktop-preview.webp)

- **Multi-Screen MPC Dashboard:** displays all of hdslave Anvil's native MPC screens simultaneously on one resizable Retina/HiDPI panel (with the hardware `K1`–`K3` footer panels removed) and direct mouse, trackpad, and touch control over every parameter, plot, sequencer, and pad.
- **Standalone from the MPC Sample build:** this directory is completely separate from the MPC Sample build in the repository root (`../src`, `../build.sh`). Its releases are tagged `desktop-v…`, apart from the MPC Sample and SP-16 releases.

## Download

[Anvil Desktop 0.6.0](https://github.com/hdslave/hdslave-Anvil-Synth/releases/tag/desktop-v0.6.0), one CLAP for each platform:

- **macOS** 11 or later, Apple Silicon and Intel: [hdslave-Anvil-Desktop-0.6.0-macOS-universal-CLAP.zip](https://github.com/hdslave/hdslave-Anvil-Synth/releases/download/desktop-v0.6.0/hdslave-Anvil-Desktop-0.6.0-macOS-universal-CLAP.zip). Copy `Anvil.clap` to
  `~/Library/Audio/Plug-Ins/CLAP/`, or to `/Library/Audio/Plug-Ins/CLAP/` for every account on the Mac. The bundle is
  ad-hoc signed and unnotarized: if macOS refuses to load it, clear the download's quarantine with
  `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/CLAP/Anvil.clap` (or the folder you copied it to).
- **Windows** 10 or later, x64: [hdslave-Anvil-Desktop-0.6.0-Windows-x64-CLAP.zip](https://github.com/hdslave/hdslave-Anvil-Synth/releases/download/desktop-v0.6.0/hdslave-Anvil-Desktop-0.6.0-Windows-x64-CLAP.zip). Copy `Anvil.clap` to `C:\Program Files\Common Files\CLAP\`.
  It needs no other files.

Quit the DAW before copying, then rescan. Each ZIP holds its install notes, the plug-in license and the third-party
notices. The MPC Sample and SP-16 builds have their own `v…` [releases](https://github.com/hdslave/hdslave-Anvil-Synth/releases).

## Changes

Zinc Hats Alt follows Woodblock in the factory list. It keeps the Metal Hats pattern and uses a short low-pass sweep
for a darker ring around 1.8 kHz. The thirteen earlier patches keep their keys and values.

After 0.6.2, for the next version, two of the MPC build's fixes: Stop, and Run switched off, end a step's further Ratchet
hits with the sequence (the hit sounding still rings out); and a panel edit or a learned controller, with a value the
host sets later in the same block for that parameter, no longer leaves the host showing the older value while Anvil
plays the host's. And after a state the host loads, it is asked to read the values again. `host_test` checks all three.

Version 0.6.0 has the MPC and SP-16 builds' presets: the same thirteen, in the same order and under the same keys,
HYPNOTIK first, and a new Anvil opens on HYPNOTIK's values as it does there. Through 0.5.7 the desktop build still had
the ten presets of the MPC build's 0.2 to 0.7 and opened at the parameters' defaults. The keys the MPC build retired
in its 0.9.0 and 0.10.0 (Default, Kick, Noise Hat, Pad Kit and the others) load nothing here either. A project saved
with an earlier desktop build keeps its own values, so it sounds as it did. `src/presets.h` is the MPC build's
`../src/presets.h`, byte for byte: `preset_test` fails if the two differ, and checks the list, the retired keys, and
that a new Anvil and each of the owner's MPC patches save exactly the bytes they saved on the MPC.

The panel's preset box names HYPNOTIK (`01/14`) in a new Anvil, and the preset the panel's own `<` `>` or list, or a
host loading Anvil's CLAP presets, loaded last. Once a saved state loads (a project reopening, or a host's own preset
file), it names none (`00/14 CUSTOM`; the other hdslave desktop panels say DEFAULT there), and `<` `>` start again
from the ends of the list. `host_test` checks the fourteen the panel lists and which of them the box names after each
kind of load; it does not read the box's text.

A preset sets the same values as on the MPC, but the desktop engine is an older copy of the MPC build's (it lacks the
MPC's later sequencer timing and choke work), and nothing compares its playback with the MPC's. MIDI notes play
differently for certain. The desktop engine's **Notes** control keeps its 0.5 meaning: at index 0 (**Trigger**), a note plays the step the sequence is on. The MPC build calls that index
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

The release's universal bundle (macOS 11 or later) is built with:

```bash
cmake -S . -B build/rel-mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64'
cmake --build build/rel-mac
codesign --force --sign - build/rel-mac/clap/Anvil.clap
```

## Build (Windows x64)

```powershell
cd mac-clap
.\build-windows.ps1
```

Copy `build\windows\clap\Release\Anvil.clap` to `C:\Program Files\Common Files\CLAP\`.

The release's Windows build is cross-compiled on a Mac with MinGW-w64, its C++ runtime linked in and its symbols
stripped, and tested under CrossOver:

```bash
cmake -S . -B build/rel-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64 -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres "-DCMAKE_MODULE_LINKER_FLAGS=-static -s"
cmake --build build/rel-win
```

Only the plug-in is linked that way: `host_test.exe`, `load_test.exe` and `preset_test.exe` need the toolchain's
`libstdc++-6.dll`, `libgcc_s_seh-1.dll` and `libwinpthread-1.dll` beside them.
