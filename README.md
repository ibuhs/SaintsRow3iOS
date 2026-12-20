# SaintsRow3iOS

**Saints Row: The Third for Xbox 360, statically recompiled to native ARM64 for iOS with direct Metal rendering.**

ReXGlue translates the game's executable, with the title update from the Full Package applied. The app reads the city, films, sound and add-ons from the player's own discs. This repository contains the build scripts, host code and patches. Keep the discs, generated sources, compiled app, signing material and shader recordings private.

## Contents

[Status](#status) · [How it works](#how-it-works) · [What you need](#what-you-need) · [Build](#build) · [Install and run](#install-and-run) · [Controls](#controls-hud-and-settings) · [Performance](#performance) · [Technical notes](#technical-notes) · [Repository layout](#repository-layout) · [License](#license)

## Status

| Area | Observed behavior |
| --- | --- |
| macOS | Title, menus, a new game through the bank robbery, saving and loading after a relaunch. 32 missions opened by script (the story from the second mission on except the third, the four strongholds and the six missions of the last two add-ons), most story missions at their later checkpoints too, 45 seconds of play at each place; the city visited at 18 places by day and night. One crash, caused by a test command that filled the script memory; none in play. The renderer paused and resumed |
| iPhone Duo | One session of 2.5 minutes, the first launch: shaders prepared, title update and all four add-ons loaded, then about a minute in the game. No crash |
| Disc | The executable's hash verified |

### Known issues

- The events of the first add-on, Genkibowl VII, have not been opened.
- No mission after the first two has been played from start to finish. The script opens each part and plays at random.
- Co-op needs Xbox LIVE or system link and has not been tried.

## How it works

```mermaid
flowchart LR
  ISO[Disc 1] --> V[Verify and stage]
  D2[Disc 2] --> E[Title update and add-ons]
  V --> X[default.xex]
  E --> X
  X --> R[ReXGlue] --> C[C++] --> A[ARM64 app]
  ISO --> A
  E --> A
  A --> M[XeniOS Metal renderer]
```

| Component | Role |
| --- | --- |
| CPU | ReXGlue 0.13.1 translates PowerPC functions ahead of time |
| GPU | The Metal driver translates Xbox 360 shaders and records pipelines |
| System | The patched runtime handles guest memory, files and input. RemoteIO plays sound on iOS |

## What you need

Use an Apple Silicon Mac with Xcode, the iPhoneOS SDK, CMake 3.25 or later, Ninja, Python 3, the ReXGlue 0.13.1 ARM64 SDK, MoltenVK and a Release Ninja build of XeniOS. The Metal driver requires iOS 26 or later. Use your own development signing identity and provisioning profile.

### Verified disc revision

The port is made for **The Full Package**, which has two discs.

| Title ID | Media ID | Version | Disc |
| --- | --- | --- | --- |
| 5451086D | 4F438D81 | 0.0.0.3 | 1, the game |
| FFED2000 | 19761E03 | 0.0.0.13 | 2, installs title update 3 (0.0.4.3) and four add-on packages |

[disc-manifest.json](disc-manifest.json) pins the executable hash.

## Build

Run from the project root. Use a private working directory under `local/`.

### 1. Translate the game code

```sh
rexglue_sdk='/path/to/extracted/rexglue-sdk'
iso='/path/to/Saints Row - The Third.iso'
python3 tools/extract_content.py '/path/to/Disc 2.iso'
python3 stage.py "$iso"
(cd local && "$rexglue_sdk/bin/rexglue" codegen sr3_manifest.toml)
```

`extract_content.py` copies `title_update.bin` and the add-on packages (`DLC/`) off the second disc into `local/disc`. `stage.py` verifies the first disc and puts the update's patch next to `default.xex`; codegen applies it and translates the updated code.

### 2. Build the iOS runtime

The released ReXGlue 0.13.1 libraries target macOS, so the runtime is built from source with the [runtime patches](runtime-patches) applied. Set `moltenvk_ios` to the full path of `static/MoltenVK.xcframework/ios-arm64/libMoltenVK.a` in the MoltenVK package.

```sh
git clone --branch v0.13.1 --recurse-submodules \
  https://github.com/rexglue/rexglue-sdk.git local/rexglue-source
for patch in runtime-patches/*.patch; do
  git -C local/rexglue-source apply "$PWD/$patch" || exit 1
done
moltenvk_ios='/path/to/ios-arm64/libMoltenVK.a'
ios_sdk=$(xcrun --sdk iphoneos --show-sdk-path)
cmake -S local/rexglue-source -B local/rexglue-source/out/build/ios-arm64 -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_MACOSX_BUNDLE=OFF \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_BUILD_TESTS=OFF -DREXGLUE_ENABLE_TRACY=OFF \
  -DIconv_IS_BUILT_IN=OFF -DIconv_LIBRARY="$ios_sdk/usr/lib/libiconv.tbd" \
  -DREXGLUE_IOS_MOLTENVK_LIBRARY="$moltenvk_ios"
cmake --build local/rexglue-source/out/build/ios-arm64 --parallel 8 --target \
  rexapp rexxam rexxbdm rexfilesystem rexapu rexhid rexui rexgpu-xenos-vulkan \
  rexapu-sdl3 rexhid-sdl3 rexui-sdl3
```

The app expects the finished `.dylib` files in `local/rexglue-source/out/ios-arm64`.

### 3. Build the Metal driver

Build XeniOS for iOS first. The driver applies the [renderer patches](metal-driver/patches) to local copies of the affected source files. When Xcode has replaced the SDK version the XeniOS build was configured with, the scripts use the installed SDK.

```sh
XENIOS_SOURCE='/path/to/XeniOS' \
XENIOS_BUILD='/path/to/XeniOS/ios-release-build' \
REXGLUE_SDK="$rexglue_sdk" \
  metal-driver/build-ios.sh
```

The result is `local/xenios-gpu/ios/librexgpu-xenos-metal.dylib`.

### 4. Build the app

```sh
cmake -S ios-app -B local/build-ios -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -DREXGLUE_SDK="$rexglue_sdk" -DREXGLUE_IOS_SOURCE="$PWD/local/rexglue-source" \
  -DSR3_METAL_DRIVER="$PWD/local/xenios-gpu/ios/librexgpu-xenos-metal.dylib"
cmake --build local/build-ios --parallel 8
```

Place your own recorded `5451086D.xsh` and `5451086D.metal.xpso` in `local/shader-store/` before configuring to bundle them. Without recordings the app builds each pipeline on first use. See [Shader compilation](#shader-compilation).

### Windowed macOS build for testing

Build XeniOS for macOS with Ninja and LTO disabled. Set `XENIOS_SOURCE` and `XENIOS_BUILD` to the source and Mac build directories, respectively.

```sh
REXGLUE_SDK="$rexglue_sdk" sh metal-driver/build-mac.sh
cmake -S local -B local/build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -Drexglue_DIR="$rexglue_sdk/lib/cmake/rexglue"
cmake --build local/build-mac --parallel 8
cp local/xenios-gpu/librexgpu-xenos-metal.dylib local/build-mac/
local/build-mac/sr3 --app.root="$PWD/local/mac-run" --title.game_root="$iso" \
  --gpu.driver=metal --apu.mute=true --ui.fullscreen=false --hid.shared_pads=true --kernel.headless=true --runtime.title_memory_mb=0
```

`SR3_INPUT=<file>` attaches a scripted gamepad that plays the commands written to that file ([input_script.cpp](mac-app/input_script.cpp)). The Mac build also accepts test commands there, such as `cmd return mission_is_active('m04')`, which runs a line in the game's own script language ([test_commands.cpp](mac-app/test_commands.cpp)).

## Install and run

Sign the libraries in `local/build-ios/sr3.app/Frameworks` first. Embed a development profile for `org.sr3recomp.ios` and sign the app with matching entitlements. Install the signed app on the provisioned device. Use Finder file sharing to put these in the app's Documents folder, with the names kept as they are:

- the first disc as `Saints Row - The Third.iso`
- `title_update.bin`, without which the app shows a message and does not start
- the folder `DLC` with the add-on packages, which is optional

The second disc itself is not needed on the phone.

## Controls, HUD and settings

Use a gamepad or the touch controls. These are the game's own assignments, also shown under **Options > Control Schemes**.

| Control | On foot | Driving |
| --- | --- | --- |
| Left stick, L3 | Move, crouch | Steer, nitrous |
| Right stick, R3 | Camera, kill a human shield | Camera, horn |
| RT / LT | Primary / secondary attack | Accelerate / brake |
| LB / RB | Sprint / grenade | Shoot / grenade |
| A / B | Jump / hold for the weapon wheel | Drift / weapon wheel |
| X / Y | Pick up / action, enter a vehicle | Look behind / leave the vehicle |
| D-pad | Taunt, compliment, dismiss followers | Radio |
| Back / Start | Phone / pause menu | Phone / pause menu |

The overlay includes a movable control layout, Fit and Fill modes, frame rate, memory and thermal status.

In Settings, **Frame Rate** limits play to 30 FPS (the default) or 60 FPS and takes effect at once. Menus always run at up to 60.

In Settings, **Background shader compilation** takes effect after fully closing and reopening the game. It defaults to off. Turning it on can reduce pauses when new effects appear, but some draws still have to wait and effects can briefly look wrong. Both modes prebuild recorded pipelines at launch.

## Performance

Play runs at the rate chosen in Settings: 30 frames per second, or up to 60.

On an iPhone Duo, first launch, 2.5 minutes, limit at 30, heat level 2 throughout:

| | Measured |
| --- | --- |
| Building the 3,953 recorded pipelines, clean install | 49.5 s |
| Before the game loaded | 29.2 and 30.0 FPS in two windows of 300 frames |
| While the game loaded and the first scene appeared | 27.0 and 27.2 FPS, longest frame 497 ms, with 39 shader compiles |
| The 40 seconds after that | 29.7, 30.0, 30.0 and 30.1 FPS, longest frame 81 ms, GPU 42–89% busy |
| Memory | 1.7 GB at most, with 1.7 GB left |

On an Apple Silicon Mac, muted and with the limit at 30, 989 of 1,445 windows of 300 frames ran at 29.8 FPS or more, and the mean was 29.5. They cover about four hours, added up over all copies, of opening missions and moving through the city by script, loading screens included, with two or three copies of this game and several other games running at the same time. The GPU was at most 44% busy. The process used 3.5 GB of memory at most, after more than an hour and over 40 changes of place.

## Technical notes

Saints Row: The Third runs on Volition's own engine, with its missions written in Lua. The [manifest](sr3_manifest.toml) names the `setjmp` and `longjmp` functions translates `vexptefp` exactly and places one hook inside the sound mixer. [game_fixes.cpp](game_fixes.cpp) holds the hooks into the game's code. Addresses belong to the executable with title update 3.

### Title update and add-ons

The add-ons need the updated executable, so the translated code is the updated one. At launch [game_content.h](game_content.h) mounts `title_update.bin` and links its patch to the place beside `default.xex` where the runtime looks for one. The log then names both versions. The packages in `DLC/` are registered as installed content and read where they are, so nothing is copied.

Opening a package reads blocks spread over the whole file. From a slow disk this took 7 to 10 seconds per package, and the game, which asks for the result at once, has to wait for it. The hook on its `XContentCreate` call (`sub_829B7F28`) does that.

### Frame rate

The game runs as fast as it can: its **V-Sync (Gameplay)** option is off at first, and its speed does not depend on the frame rate. On fast hardware that would waste power and make pictures arrive unevenly. A hook at the start of each pass of the main loop (`sub_82259AE0`) keeps passes one frame apart, at the rate chosen in Settings during play and at 60 in menus.

### Waiting without spinning

- The Direct3D library in the game checks whether the GPU has caught up with `sub_82982F70` and calls it again at once while the answer is "not yet". Its pauses translate to nothing, so a waiting thread would spin a whole core. The hook yields to other threads for the first millisecond of a wait and then sleeps 0.1 ms between checks.
- One thread asks the network for data in a loop with a wait of 0.1 ms. With no network game the answer comes back at once, and the thread was busy in 91% of the samples of a profile on the Mac. It now sleeps 2 ms after an answer without data and no longer appears among the busy threads.
- XAudio2 mixes sound on several threads, and the first one spins until the others are done. In a profile on the Mac that loop took 22% and 9% of two threads. A `midasm_hook` at `0x82BF62CC` sleeps 0.02 ms in each round, and the loop is gone from the profile.

### Thread names

The game names its threads from outside. In the runtime, a name that arrives while the new thread is still storing its own first name can free the same text twice and end the app, as seen in other ports. Names that arrive before the thread has started are dropped. They only serve debuggers.

### Shader compilation

The app merges bundled recordings into its cache and displays **Preparing shaders** while Metal builds stored pipelines. A previously unseen shader can pause the game on first use. On macOS the recording is under `~/Library/Caches/rexgpu-xenos-metal/shaders/shareable/`. Use [the merge tool](tools/merge_shader_store.py) with only this title's recordings. Keep the files private because they contain game code.

### Opening missions for testing

The Mac test build runs `cmd <Lua>` in the game's own script state at the start of a main-loop pass. The recorder ends the current mission, sets the next one with `mission_set_next_mission`, and puts the player on its start marker; later parts of a mission open through its own "retry from checkpoint". The phone build does not contain these commands.

### Leaving the app

On iOS the app asks the Metal driver to finish its work and stop (`RexMetalSetPaused`) when it loses the foreground, and resumes it on return. On the Mac the scripted gamepad makes the same call: pauses of 5 s, 0.2 s, 0.1 s and 45 s during play each reported the GPU idle, and play went on afterwards.

### Runtime patches

| Patch | Purpose |
| --- | --- |
| [0001](runtime-patches/0001-darwin-vm-region.patch) | Memory region queries on Darwin |
| [0002](runtime-patches/0002-ios-runtime-build.patch) | Build the runtime libraries for iPhoneOS |
| [0003](runtime-patches/0003-ios-metal-presentation.patch) | Present through the UIKit window's Metal layer |
| [0004](runtime-patches/0004-ios-guest-memory.patch) | Guest memory backing on iOS |
| [0005](runtime-patches/0005-stream-large-disc-images.patch) | Read large disc images in chunks when a whole-file mapping fails |
| [0006](runtime-patches/0006-ios-gpu-timing.patch) | GPU timing for the HUD |
| [0007](runtime-patches/0007-sdl-display-pixel-density.patch) | Selectable output pixel density |
| [0008](runtime-patches/0008-integer-resolve-destinations.patch) | Correct integer-format render-target copies |
| [0009](runtime-patches/0009-readback-size-limit.patch) | `gpu.xenos.readback_resolve_max_kb` |
| [0010](runtime-patches/0010-idle-yield-sleep.patch) | Idle workers sleep instead of spinning |
| [0011](runtime-patches/0011-guest-memory-uploads-at-submission-start.patch) | `gpu.vulkan.upload_guest_memory_at_submission_start` |
| [0012](runtime-patches/0012-pause-gpu-while-inactive.patch) | Stop GPU work while the app is not active |
| [0013](runtime-patches/0013-resolve-to-texture.patch) | `gpu.xenos.resolve_to_texture` |
| [0014](runtime-patches/0014-no-placeholder-pipelines.patch) | No render-thread stalls for shader compilation |
| [0015](runtime-patches/0015-reset-gpu-ring-on-initialization.patch) | Reset both GPU ring positions when a ring is initialized again |
| [0016](runtime-patches/0016-memexport-readback-changed-words.patch) | Copy back only the words a shader export changed |
| [0017](runtime-patches/0017-stream-large-packages.patch) | Read large STFS packages in chunks when a whole-file mapping fails |

Patches 0008, 0009 and 0011–0016 apply to the Vulkan fallback. On Metal, the app calls `RexMetalSetPaused` when it loses foreground access.

## Repository layout

| Path | Contents |
| --- | --- |
| `ios-app/`, `ios-cpu/` | UIKit host, controls, audio and CPU build |
| `mac-app/` | Windowed test host and scripted SDL gamepad |
| `metal-driver/` | Renderer adapter, patches and build scripts |
| `tools/`, `templates/` | Disc verification, shader merging and registration template |
| `local/` | Ignored private build files |

## License

The runtime patches and registration template retain the [ReXGlue license](third-party/ReXGlue-LICENSE). The driver headers mirror XeniOS and Xenia interfaces and retain their [license notice](third-party/XeniOS-LICENSE). The game and its assets belong to their respective owners.
