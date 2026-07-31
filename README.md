# Dexed TX816

<img src="assets/Dexed_TX816.png">

Dexed TX816 is a Windows VST3 FM rack instrument. It runs eight isolated TF1-style DX7 tone generators using the vendored [Synth_Dexed](https://codeberg.org/dcoredump/Synth_Dexed) core and [MiniDexed's](https://github.com/probonopd/MiniDexed) default EngineType=1 MKI path, matching [Dexed](https://github.com/asb2m10/dexed) desktop's MkI engine selection, with per-module cartridges, programs, mixer controls and modern rack effects.

Dexed TX816 is inspired by the Yamaha TX816 architecture. It is not affiliated with Yamaha and is not presented as an electrical or firmware-level hardware reproduction.

## Included capabilities

- Eight TF1 modules with independent DX7 SysEx cartridge, program, volume, pan, detune, mute and solo state.
- MiniDexed-compatible base path per TF1: Synth_Dexed voice allocation, oscillator/envelope/LFO arithmetic, DC blocker, velocity modes and deterministic engine lifecycle.
- Common or per-module routing, module/rack metering and a transparent post-sum rack peak limiter.
- Safe unison stacking: the selected TF1's actual cartridge is cloned to all eight engines, mixer levels return to the safe RAW value, and pan, detune, reverb and limiter state are preserved.
- Built-in rack presets: **TX816 RAW** (centred, concert-pitch and dry) and **Wide Sound** (L100 to R100, symmetric -7.5 to +7.5 cent detune and optional modern reverb).
- Module and full-rack preset import/export plus plug-in state restoration.
- Pronounced, gain-compensated per-module reverb with synchronized rack-wide control and global rack-frame help.
- Bidirectional Advanced Dexed Editor synchronization for cartridge, program and voice parameters.
- Fixed-scale GUI, optional control and keyboard areas, and an in-plug-in help panel.

## Install 

You can install it from the Releases section or from the VST3 folder in this repository. 
Place the TX816.vst3 folder inside the VST3 directory of your preferred DAW and run a new scan. 

## Build on Windows

Requirements:

- Windows with Visual Studio 2022 C++ build tools and a Windows SDK.
- CMake 3.16 or newer available on `PATH`.

No submodule initialization is required. The necessary source dependencies are already present in `libs/` and `Source/minidexed/`.

### One-command build

From this folder:

```powershell
.\Build-TX816.ps1
```

Or use the batch launcher:

```bat
Build-TX816.bat
```

To compile, run the native smoke test, then generate the Release plug-in:

```powershell
.\Build-TX816.ps1 -RunSmokeTest
```

The scripts configure CMake under `build-tx816/`, never install or overwrite a system VST3 directory, and place the final package at:

```text
build-tx816/Source/TX816_artefacts/Release/VST3/TX816.vst3
```

The `.bat` launcher simply forwards its arguments to `Build-TX816.ps1`.

### Manual build

```powershell
cmake -S . -B build-tx816 -DJUCE_COPY_PLUGIN_AFTER_BUILD=FALSE
cmake --build build-tx816 --config Release --target TX816_VST3
```

## Verification

`TX816SmokeTest` covers MIDI routing, virtual-keyboard MIDI, deterministic MiniDexed tone-generator behaviour, rack presets, cartridge stacking, level protection, state/preset round trips, advanced-editor publication, post-warm-up allocation detection and concurrent control stress.

```powershell
cmake --build build-tx816 --config Debug --target TX816SmokeTest
.\build-tx816\Source\TX816SmokeTest_artefacts\Debug\TX816SmokeTest.exe
```

`TX816ParityRender` accepts cartridge paths at runtime; no local test-bank path is embedded in the source. It checks every program sample-exactly against the vendored MiniDexed/Synth_Dexed core and checks waveform correlation, RMS and peak parity against the Dexed desktop MkI path:

```powershell
cmake --build build-tx816 --config Release --target TX816ParityRender
.\build-tx816\Source\TX816ParityRender_artefacts\Release\TX816ParityRender.exe "D:\Carts\BankA.syx" "D:\Carts\BankB.syx"
```

The end-to-end build can run the same external-bank gate after the regular smoke test:

```powershell
.\Build-TX816.ps1 -Configuration Release -RunSmokeTest -ParityCartridge "D:\Carts\BankA.syx","D:\Carts\BankB.syx"
```

## Folder layout

```text
assets/                    UI resources and bundled DX7 programs
libs/                      Vendored build dependencies: JUCE, VST3 SDK and tuning libraries
Source/                    Plug-in, rack/TF1 adapter, editor and verification targets
Source/minidexed/          Vendored Synth_Dexed sources used by every TF1
VST3/                      Copy of the VST3 folder for installation
Build-TX816.ps1            End-to-end PowerShell build script
Build-TX816.bat            Batch launcher for the PowerShell script
CMakeLists.txt             CMake entry point
LICENSE                    GPL-3.0-or-later license text
```

## Credits and licensing

Dexed TX816 is developed and integrated by [Mixomo](https://github.com/Mixomo) and is published at [Mixomo/Dexed-TX816](https://github.com/Mixomo/Dexed-TX816). 

Dexed TX816 It is a derivative work of [Dexed](https://github.com/asb2m10/dexed). Each rack TF1 runs the [Synth_Dexed](https://codeberg.org/dcoredump/Synth_Dexed) implementation used by [MiniDexed](https://github.com/probonopd/MiniDexed); its FM lineage originates in [music-synthesizer-for-android](https://github.com/google/music-synthesizer-for-android). The Advanced Editor and cartridge workflow remain derived from desktop Dexed.

The project source and inherited GPL components are distributed under GPL-3.0-or-later; see [LICENSE](LICENSE). Vendored Synth_Dexed/MiniDexed and msfa files retain their upstream GPL-3.0 and Apache-2.0 notices where marked. JUCE 7 is covered by its End User Licence Agreement, with AGPLv3 or commercial licensing; some JUCE modules are ISC-licensed as marked. The VST3 SDK is available under the Steinberg VST3 License or GPLv3 according to [`libs/vst3sdk/LICENSE.txt`](libs/vst3sdk/LICENSE.txt). MTS-ESP Client carries the permissive MIT-style license from ODDSound Ltd. The implementation is C++ built with CMake and MSVC; preserve all upstream notices and applicable license obligations when redistributing source or binaries.
