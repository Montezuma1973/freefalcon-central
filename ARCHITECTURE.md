# FreeFalcon Architecture Document

This document provides a comprehensive overview of the **FreeFalcon** (`FFViper.exe`) architecture as it currently exists in this repository. It is grounded directly in the source tree, solution layout (`FreeFalcon.sln`), and companion docs ([`README.md`](README.md), [`CAMPAIGN-SUPPLY-ENGINE.md`](CAMPAIGN-SUPPLY-ENGINE.md), [`WIP-NOTES.md`](WIP-NOTES.md)).

---

## 1. Overview & Heritage

FreeFalcon is an open-source, campaign-based, multiplayer combat flight simulator descended from MicroProse's *Falcon 4.0* (via RedViper/FreeFalcon 6.0). The modern codebase retains the original multi-layered C++ simulation and dynamic campaign engines while modernizing the platform, rendering, VR, and audio layers:

- **64-bit (`x64`) Windows primary target** built with Visual Studio 2026 (`v145`), alongside an ongoing **Linux port** using SDL3 (`src/platform/ffplatform/`) and a Win32 compatibility shim (`src/platform/win32shim/`).
- **Modern GPU rendering backends** behind the API-neutral `IRenderBackend` interface: **Direct3D 12** (`D3D12Backend`) and **Vulkan** (`VulkanBackend` with VMA), replacing legacy DDraw/D3D7 and D3D11 paths.
- **Native OpenXR VR support** (`OpenXRBackend`) supporting stereo and foveated quad-views, view-instanced single-pass stereo on D3D12, and `VK_KHR_multiview` on Vulkan.
- **Unified HLSL shader pipeline** compiled at build time via DXC into embedded C++ bytecode arrays (DXIL for D3D12, SPIR-V for Vulkan).
- **Unified OpenAL Soft audio backend** on both Windows and Linux via a DirectSound compatibility layer (`dsound_openal.cpp`).
- **File-backed configuration** (`freefalcon.ini` with Windows Registry fallback) and per-pilot XML profiles (`profiles.xml`).

---

## 2. High-Level System Architecture

```mermaid
flowchart TB
    subgraph Entry["Application Entry & Shell"]
        WinMain["WinMain / ff_main_linux<br/>(src/ui/src/winmain.cpp)"]
        UI["UI95 & Screens<br/>(src/ui, src/ui95, src/ui95_ext)"]
    end

    subgraph Control["Orchestration & Core Runtime"]
        SimLoop["SimulationLoopControl<br/>(src/sim/simloop)"]
        FalcLib["FalcLib Core Services<br/>(threads, config, f4find, messages)"]
        ResMgr["ResMgr + files.dir Cache<br/>(src/codelib/resources/reslib)"]
    end

    subgraph Worlds["Simulation & Campaign Engines"]
        Campaign["Dynamic Campaign Engine<br/>(CampLib / CampTask / CampUpd / CampUI)"]
        Sim["Tactical 3D Sim & AI<br/>(SimDrive / Aircraft / Digi / Ground / Sensors / Weapons)"]
        OTW["Out-The-Window & Cockpit<br/>(OTWDrive / Cockpit / Displays / ICP)"]
        Input["Input Layer<br/>(SimInput / TrackIR / vrinput)"]
    end

    subgraph Net["Multiplayer & Entity Graph"]
        VU2["VU2 Virtual Universe<br/>(src/vu2)"]
        Comms["CAPI Transport<br/>(src/comms: UDP / RUDP / TCP / Mcast)"]
    end

    subgraph Media["Rendering, VR & Audio"]
        Scene["Legacy Scene & Terrain<br/>(Renderer / BSPLib / Terrain / Weather / Objects)"]
        Backend["IRenderBackend (g_pRenderBackend)"]
        D3D12["D3D12Backend / D3D12Renderer"]
        Vulkan["VulkanBackend / VulkanRenderer + VMA"]
        XR["OpenXRBackend<br/>(Stereo / Quad-Views)"]
        Audio["FalcSnd + dsound_openal<br/>(OpenAL Soft)"]
    end

    subgraph Platform["Platform Layer"]
        Win32["Win32 API / DXGI / Windows SDK"]
        Linux["ffplatform (SDL3) + win32shim"]
    end

    WinMain --> FalcLib
    WinMain --> ResMgr
    WinMain --> UI
    WinMain --> SimLoop
    UI --> Campaign
    UI --> Comms
    SimLoop --> Campaign
    SimLoop --> Sim
    SimLoop --> OTW
    Sim --> Input
    Sim --> Audio
    Campaign <--> VU2
    Sim <--> VU2
    VU2 <--> Comms
    OTW --> Scene
    Scene --> Backend
    UI --> Backend
    Backend --> D3D12
    Backend --> Vulkan
    XR --> D3D12
    XR --> Vulkan
    D3D12 --> Win32
    Vulkan --> Win32
    Vulkan --> Linux
    Audio --> Win32
    Audio --> Linux
```

---

## 3. Solution & Project Inventory

`FreeFalcon.sln` organizes the codebase into **66 Visual Studio projects**: 1 executable (`Falcon4` → `FFViper.exe`) and 65 static libraries.

| Layer | Projects | Responsibility |
| --- | --- | --- |
| **Application** | `Falcon4` | Main executable (`FFViper.exe`), linking all static libraries and runtime DLLs (`dxcompiler.dll`, `dxil.dll`, `OpenAL32.dll`, `openxr_loader.dll`). |
| **Core & Resources** | `FalcLib`, `ResMgr`, `Lists`, `crashhandler`, `F4Compress`, `Tools` | Core runtime utilities, entity/class tables, thread manager, messaging, `f4find` / `freefalcon.ini` config, resource archive indexing, crash dumps, compression. |
| **Networking** | `Vu2`, `Comms` | Distributed object database (`VuEntity`, `VuSession`, filters, collections, queues) and CAPI socket transports (TCP, UDP, RUDP, Multicast, bandwidth control). |
| **Campaign** | `CampLib`, `CampTask`, `CampUpd`, `CampUI`, `CampTool` | Strategic theater simulation: units, objectives, roads/links, supply & production engine, ATO/tasking (`ATM`/`GTM`/`NTM`), events, mission evaluation, campaign UI helpers. |
| **Tactical Sim** | `SimDrive`, `SimLib`, `SimLoop`, `Aircraft`, `Airframe`, `Helo`, `Ground`, `Digi`, `HDigi`, `Feature`, `Eject`, `Faults`, `Navaids`, `Acmi` | Real-time 3D simulation loop, flight dynamics, ground/helo physics, AI (`Digi`/`HDigi`), damage/faults, navaids, ACMI recording/playback. |
| **Avionics & Weapons** | `Cockpit`, `Displays`, `ICP`, `Radar`, `Rwr`, `Irst`, `Visual`, `FCC`, `Bomb`, `Missile`, `Guns` | 2D/3D cockpit rendering, MFDs/HUD/RWR/DED displays, ICP input, radar/IR/visual sensors, fire control computer, munitions ballistics & guidance. |
| **Input & OTW** | `OTWDrive`, `SimInput` | Out-the-window camera/view management, 3D scene orchestration, cockpit/external views, DirectInput/SDL3 input, TrackIR, VR input. |
| **Graphics & VR** | `DXEngine`, `DDStuff`, `Renderer`, `BSPLib`, `3DLib`, `Objects`, `Terrain`, `Texture`, `Weather`, `Utils` | `IRenderBackend`, `D3D12Backend`, `VulkanBackend`, `OpenXRBackend`, device/surface management, legacy BSP 3D models, terrain mesh/LOD, texture bank, time-of-day & weather. |
| **Audio & Video** | `FalcSnd`, `Movie` | Sound effects, streaming audio, radio voice synthesis (`VoiceManager`/`VoiceMapper`/`FalcVoice`), AVI movie playback (Windows VFW). |
| **User Interface** | `UI`, `ui95`, `UI95_ext`, `UICampaign`, `UICommon`, `UIComms`, `UIDogfight`, `UIGeneral`, `UIInstant`, `UILogbook`, `UISetup`, `UITaceng`, `UITacref` | Windowing/widget toolkit (`C_Handler`, `.scf`/`.irc` layouts), campaign map & package dialogs, tactical engagement editor, dogfight, instant action, logbook, setup, tactical reference. |

> **Note on `src/` directories not in `FreeFalcon.sln`:** `src/platform/` contains CMake/source files for the Linux port (`ffplatform` + `win32shim`), though `dsound_openal.cpp` is compiled into the Windows build as well. `src/extlibs/` holds vendored third-party libraries (OpenAL Soft headers/libs/DLL, VMA `vk_mem_alloc.h`). `src/installer/` contains WiX definitions and game data patch resources (`src/installer/res/`).

---

## 4. Startup & Lifecycle Flow

```mermaid
sequenceDiagram
    participant OS as OS / Entry Point
    participant WinMain as winmain.cpp
    participant Config as f4find / freefalcon.ini
    participant Res as ResMgr (reslib)
    participant Theater as TheaterList
    participant UI as UI95 (C_Handler)
    participant Loop as SimulationLoopControl
    participant GPU as IRenderBackend / OpenXR

    OS->>WinMain: Launch FFViper.exe
    WinMain->>Config: Read HostIDX, baseDir, theaterDir, objectDir, misctexDir, uiArtDir, uiSoundDir
    Config-->>WinMain: Paths (normalized to '/')
    WinMain->>Res: Mount data directories & Zips (files.dir cache)
    WinMain->>Theater: Load theater.lst & current theater (curTheater)
    WinMain->>GPU: DeviceIndependentGraphicsSetup / DXContext::Init -> D3D12Backend or VulkanBackend
    opt VR enabled (g_bUseOpenXR)
        WinMain->>GPU: OpenXRBackend init (PreInitVulkan before VkDevice if Vulkan)
    end
    WinMain->>UI: Initialize UI95 common windows (CMN_SCF.LST) & main screen
    UI->>Loop: User enters Instant Action / TE / Campaign / Dogfight
    Loop->>Loop: StartSim() / StartGraphics()
    Loop->>GPU: Render per-frame (2D UI blit or 3D OTW + displays + overlays)
    GPU-->>UI: Present / xrEndFrame
    WinMain->>GPU: Clean shutdown (OpenXRBackend, IRenderBackend)
```

---

## 5. Threading Model & Simulation Loop

`SimulationLoopControl` (`src/sim/simloop/simloop.cpp`) coordinates transitions between UI, loading, and active 3D flight via its state machine (`SimLoopControlMode`) and synchronization handles (`wait_for_start_graphics`, `wait_for_stop_graphics`, `wait_for_sim_cleanup`, `wait_for_graphics_cleanup`).

Key runtime threads and loops:

- **Main / UI Thread (`WinMain`)**: Pumps OS window messages (Win32 on Windows, SDL3-backed `ff_events` on Linux), drives the UI95 widget tree (`C_Handler`), and handles application lifecycle.
- **SimLoop Thread (`SimLoopWrapper` → `SimulationLoopControl::Loop`)**: Drives the real-time tactical simulation (`SimDriver`), updates entity bubble aggregation/deaggregation (`RebuildBubble`), processes dirty VU2 updates, and coordinates transitions into/out of 3D.
- **Graphics / OTW Thread (`StartingGraphicsWrapper` → `SimulationLoopControl::StartLoop` / `OTWDrive`)**: Drives rendering, executes `OTWDrive`'s frame loop (`otwloop.cpp`), composites cockpit/MFD RTT displays, and calls `IRenderBackend::Present()` or the OpenXR stereo frame loop.
  - Note: on `x64`, x87 precision control (`_PC_24`) is skipped because SSE2 does not support it; truncation rounding (`_RC_CHOP` / `FE_TOWARDZERO`) is still set.
- **Campaign Thread (`src/campaign/campupd/campaign.cpp`)**: Steps the strategic theater simulation on campaign time ticks (`UpdateCampaign`, supply/production, ground/air/naval tasking).
- **Supporting Threads**: `TimerThread` (simulation clock), `Loader` (`src/graphics/include/loader.h` async disk/terrain/texture loading), `vuThread` (network/VU2 processing), and `VoiceManager` (radio audio queueing).

---

## 6. Graphics, Shaders & VR Architecture

### 6.1 `IRenderBackend` Abstraction

Defined in [`src/graphics/dxengine/irenderbackend.h`](src/graphics/dxengine/irenderbackend.h), `IRenderBackend` is the API-neutral interface accessed globally via `extern IRenderBackend* g_pRenderBackend`:

- Lifecycle & resize: `Init`, `Release`, `Resize`, `IsValid`
- Frame loop: `BeginFrame`, `BindBackBuffer`, `ClearDepth`, `SetViewportRect`, `ResolveMsaaToBackBuffer`, `Present`
- 2D UI & viewport metadata: `BlitBitmap565`, `SetGScreenSize`, `ClearCurrentRTV`, `FlushContext`
- Geometry: `Width`, `Height`, `Hwnd`, `SceneW`, `SceneH`

### 6.2 Concrete Backends

| Backend | Files | Key Features |
| --- | --- | --- |
| **Direct3D 12** | `src/graphics/dxengine/d3d12backend.{h,cpp}`, `d3d12/d3d12renderer.{h,cpp}`, `d3d12/d3d12texturemanager.{h,cpp}` | Flip-model DXGI swap chain, per-frame fences, MSAA resolve, view-instancing (`SV_ViewID`) single-pass stereo for VR, bindless terrain sampling (`ResourceDescriptorHeap`, SM 6.6), optional NVTT 3 offline DDS authoring (`SaveBCnDDS`, guarded by `__has_include(<nvtt/nvtt.h>)`). |
| **Vulkan** | `src/graphics/vulkan/vulkanbackend.{h,cpp}`, `vulkanrenderer.{h,cpp}`, `vulkantexturemanager.{h,cpp}`, `vulkanvbmanager.{h,cpp}`, `vulkanvma.{h,cpp}` | Cross-platform (Windows & Linux via SDL3 surface), VMA memory allocation (`src/extlibs/vma/vk_mem_alloc.h`), headless offscreen mode (`InitHeadless` + `ReadbackColor`), `VK_KHR_multiview` (2-view stereo or 4-view quad-views), descriptor indexing (bindless terrain), `VK_EXT_mesh_shader` support. |

### 6.3 Scene, Terrain & Legacy Graphics Libraries

Above `IRenderBackend`, the engine retains FreeFalcon's modular scene libraries:

- **`BSPLib` & `Objects`**: Hierarchical 3D model loading, BSP trees, LODs, DOF (articulated parts), and switch states.
- **`Terrain`**: Tile-based terrain mesh, elevation, far textures (`fartex`), and LOD streaming.
- **`Renderer` & `3DLib`**: Render state stack, display viewpoint (`RViewPoint`), lighting, particles, and 2D/3D primitive drawing.
- **`Texture` & `Weather`**: Texture banks, palettes, time-of-day (`tod.lst`), sky/cloud rendering.
- **`DDStuff`**: Device/display enumeration (`devmgr.cpp`) and `ImageBuffer` (`imagebuf.cpp`), which bridge legacy surfaces and RTT targets (e.g., MFDs/radar) onto `g_pRenderBackend`.

### 6.4 Unified HLSL Shader Pipeline

All modern shaders live in `src/graphics/shaders/` and are listed in a single manifest, [`src/graphics/shaders/ffshaders.manifest`](src/graphics/shaders/ffshaders.manifest), feeding both `tools/build_shaders.bat` (Windows) and `tools/build_shaders.sh` (Linux):

- Compiled with **DXC** into C++ byte-array headers included by `ffshaderblobs.cpp` so shaders ship **embedded inside the executable** (no loose `.hlsl`/`.spv` files required at runtime).
- **Terrain mesh/amplification/pixel shaders** (`ffterrain.hlsl`): compiled to both **DXIL** (`as_6_5`/`ms_6_5`/`ps_6_6` with `FF_BINDLESS_HEAP`) and **SPIR-V** (`FF_BINDLESS_ARRAY`).
- **Engine passes (SPIR-V for Vulkan)**: `ffobject.hlsl`, `ffscreen.hlsl`, `ffparticle.hlsl`, `ffcomposite.hlsl`, `ffxrblit.hlsl`.

### 6.5 OpenXR VR Integration

`OpenXRBackend` (`src/graphics/dxengine/openxrbackend.{h,cpp}`) uses a PIMPL design to keep OpenXR and graphics API headers out of legacy simulation TUs. Key capabilities:

- Supports both **STEREO (2 views)** and **QUAD_VARJO / quad-views (4 views: focus + periphery per eye)**. Callers branch on `IsQuadViews()` (the actual active session configuration), not the mutable option flag.
- **Per-eye invariant**: view and projection matrices are passed per eye rather than stored globally.
- **Menu/2D mode**: presents the engine's RGB565 2D UI bitmap on a head-locked quad layer (`RunMenuFrame` / `RunVulkanMenuFrame`).
- **Single-pass stereo**: D3D12 uses view instancing with a 2-slice array swapchain (`ViewInstancingActive()`); Vulkan uses `VK_KHR_multiview` with `PreInitVulkan()` creating the single `XrInstance` before `VkInstance`/`VkDevice` so required Vulkan extensions are enabled.

---

## 7. Audio Architecture

FreeFalcon uses a **single OpenAL Soft audio path on both Windows and Linux**:

- [`src/platform/win32shim/dsound_openal.cpp`](src/platform/win32shim/dsound_openal.cpp) implements the DirectSound interfaces (`CreateSoundBuffer`, `Lock`/`Unlock`, `Play`/`Stop`, `SetVolume`, `SetFrequency`, `SetPan`, 3D source/listener properties) directly on top of OpenAL Soft.
- On Windows, headers and import lib live in `src/extlibs/openal/`; the post-build step copies `soft_oal.dll` next to `FFViper.exe` as `OpenAL32.dll` (avoiding the legacy System32 Creative router).
- `FalcSnd` (`src/falcsnd/`) sits above this layer, managing sound effects (`soundfx.cpp`), radio chatter and speech (`falcvoice.cpp`, `voicemanager.cpp`, `voicemapper.cpp`, `voicefilter.cpp`), and ADPCM decoding.

---

## 8. Dynamic Campaign Engine

The campaign engine simulates an entire theater continuously (both on the strategic map and seamlessly transitioning to 3D tactical flight):

- **`CampLib` (`src/campaign/camplib/`)**: Core data types (`CampBase`, `Unit`, `Objective`, `Team`, `Relation`, `Waypoint`, `ATCBrain`), road/link pathfinding (`path.cpp`, `asearch.cpp`), spatial lookups (`find.cpp`), loadouts, persistence.
- **`CampTask` (`src/campaign/camptask/`)**: Task managers — Air Tasking Manager (`atm.cpp`), Ground Tasking Manager (`gtm.cpp`/`gtmobj.cpp`), Naval Tasking Manager (`ntm.cpp`) — plus `Package`, `Flight`, `Squadron`, `Mission`, `Brigade`, `Battalion`, `Division`.
- **`CampUpd` (`src/campaign/campupd/`)**: Simulation update tick (`update.cpp`), campaign state (`cmpclass.cpp`, `campaign.cpp`), events (`cmpevent.cpp`), weather, scoring, dogfight/instant-action modes, and the **supply & production engine** (`supply.cpp` — documented in detail in [`CAMPAIGN-SUPPLY-ENGINE.md`](CAMPAIGN-SUPPLY-ENGINE.md)).
- **`CampUI` (`src/campaign/campui/`)**: Mission briefing generation, mission evaluation, squad UI, campaign map data, pilot assignment, and campaign joining.

---

## 9. Tactical Simulation, Avionics & AI

- **Simulation Driver (`SimDrive`)**: Manages active deaggregated entities in the player's bubble, simulation callbacks (`simvucb.cpp`), ATC (`simatc.cpp`), and real-time loop helpers (`rtloop.cpp`).
- **Vehicles & Physics**:
  - `Aircraft` & `Airframe`: 6-DOF flight models, engines, landing gear, fuel, aerodynamics.
  - `Helo` & `Ground`: Rotorcraft and ground vehicle dynamics/behavior.
  - `Feature`: Static objective features (bridges, buildings, runways, power plants).
- **AI**: `Digi` (fixed-wing AI pilots), `HDigi` (helicopter AI), plus `Ground` unit AI.
- **Sensors, Avionics & Weapons**:
  - Sensors: `Radar`, `Rwr`, `Irst`, `Visual`.
  - Avionics: `FCC` (fire control computer), `Cockpit` (2D/3D clickable cockpits), `Displays` (HUD/MFD/DED/RWR), `ICP`, `Navaids`.
  - Weapons: `Guns`, `Bomb`, `Missile`.
- **Out-The-Window (`OTWDrive`)**: Manages camera modes (cockpit, padlock, external, eye-fly), draws objects (`drawobjs.cpp`), renders virtual cockpit (`vcock.cpp`/`vdials.cpp`), and drives SFX/subtitles/menus.
- **Input (`SimInput`)**: Keyboard/mouse/HOTAS mapping, TrackIR (`trackir.cpp`), and VR controller input (`vrinput.h`).

---

## 10. Networking & Entity Framework (VU2 + Comms)

- **VU2 (`src/vu2/`)**: FreeFalcon's distributed object model ("Virtual Universe 2"). Every replicated campaign and tactical entity inherits from `VuEntity`, identified by a `VU_ID` (`creator_` + `num_`). Provides hash/red-black-tree collections, typed filters, message queues (`VuMessageQueue`), dead-reckoning/update drivers (`VuDriver`), and session management (`VuSessionEntity`).
- **Comms (`src/comms/`)**: The CAPI transport abstraction (`capi.c`) supporting UDP, Reliable UDP (`rudp.c`), TCP (`tcp.c`), and Multicast (`mcast.c`), plus bandwidth control (`capibwcontrol.cpp`, `capibwfsm.cpp`) and protocol filtering.

---

## 11. Resource Management & Configuration

### 11.1 `ResMgr` & `files.dir` Archive Cache

- `ResMgr` (`src/codelib/resources/reslib/`) provides unified file lookup across loose directories and packed zip archives (`Zips/Simdata.zip`, `texture.zip`, etc.).
- `f4find.cpp` parses `files.dir` **once** into an `std::unordered_map` keyed by canonical lower-case `/`-separated paths (while preserving real on-disk case in values for case-sensitive filesystems on Linux).

### 11.2 Configuration (`freefalcon.ini` & Pilot Profiles)

- **`freefalcon.ini` (with Registry fallback)**: Implemented in [`src/falclib/f4find.cpp`](src/falclib/f4find.cpp) via `F4GetRegistryString`, `F4SetRegistryString`, and `F4GetRegistryDword`. Looks for `freefalcon.ini` (`[FreeFalcon]` section) in the current working directory first, then alongside `FFViper.exe`. If absent, falls back to `HKLM\SOFTWARE\WOW6432Node\MicroProse\Falcon\4.1`.
  - Used by `winmain.cpp` (`HostIDX`, `baseDir`, `theaterDir`, `objectDir`, `misctexDir`, `movieMode`, `uiArtDir`, `uiSoundDir`), `theaterdef.cpp` (`curTheater`), and `logbook.cpp` (`PilotName`, `PilotCallsign`).
  - If `theaterDir`, `objectDir`, or `misctexDir` are omitted, `winmain.cpp` seeds base-relative defaults (`<baseDir>/terrdata/...`).
- **Per-pilot profiles (`profiles.xml`)**: Managed by `ControlsXml_*` (`logbook.cpp`), keeping each pilot's logbook and control bindings together under `config/profiles/<dir>/`.

---

## 12. Cross-Platform Layer (`src/platform/`)

- **`src/platform/ffplatform/`**: SDL3 window creation (`ff_window.cpp`), event pump translating SDL3 events into Win32 `MSG` (`ff_events.cpp`), DirectInput replacement (`ff_dinput.cpp`), and Linux entry point (`ff_main_linux.cpp`).
- **`src/platform/win32shim/`**: Minimal POSIX implementations of Win32 headers/APIs (`windows.h`, `win32_file.h`, `win32_sync.h`, `win32_time.h`, `win32_ui.h`, `dinput.h`, `dsound.h`, `dsound_openal.cpp`, etc.) so the legacy codebase compiles with minimal `#ifdef` churn.

---

## 13. Build System & Runtime Assets

- **Windows Build**: `FreeFalcon.sln` with Visual Studio 2026 (`v145` toolset, `WindowsTargetPlatformVersion` `10.0`).
  - External SDKs: **LunarG Vulkan SDK** (`VULKAN_SDK`), **NuGet packages** (`Microsoft.Direct3D.DXC` `1.9.2602.24`, `OpenXR.Loader` `1.1.61` in `packages/`).
  - Optional: **NVIDIA Texture Tools 3.2.5** (`nvtt30205.lib`) for offline DDS authoring; **WiX Toolset** for packaging installers.
- **Linux Build**: CMake (`CMakeLists.txt` in `src/platform/ffplatform`, `src/graphics/vulkan`, `src/graphics/shaders`) + `src/platform/linux-compile-check.sh`.
- **Runtime Game Data**: FreeFalcon 6.0 base assets (`FF6d.7z`, mirrored on the [`assets-ff6d` GitHub Release](https://github.com/Montezuma1973/freefalcon-central/releases/tag/assets-ff6d)) + repo overlay resources in `src/installer/res/`. Stock Steam Falcon 4.0 and Falcon BMS data files are incompatible.

---

## 14. Key Architectural Invariants & Notes

1. **Path separator canonicalization**: Internal resource paths use `/`. `winmain.cpp` converts `\` → `/` on all loaded root directories (`baseDir`, `theaterDir`, `objectDir`, `misctexDir`) so `ResMgr` and `files.dir` lookups behave identically across Windows and Linux.
2. **VR per-eye isolation**: Rendering callbacks receive per-eye view/projection matrices explicitly; never rely on global camera matrices inside stereo/quad-view passes.
3. **`gScreenSize` matches the active scene target**: `IRenderBackend::SceneW()/SceneH()` return the active 3D target size (VR eye or back buffer), not necessarily the window size, ensuring CPU-projected 2D overlays/sky/terrain map correctly to NDC on both D3D12 and Vulkan.
4. **Actual OpenXR view mode wins**: Branch rendering/input logic on `OpenXRBackend::IsQuadViews()`, not the user toggle option, since the session is only created once.
5. **OpenAL Soft DLL placement**: `OpenAL32.dll` (renamed from `soft_oal.dll`) must sit alongside `FFViper.exe` so Windows does not load the legacy Creative router from `System32`.
6. **Linker `/FORCE:MULTIPLE` warning**: `Falcon4.vcxproj` links with `/FORCE:MULTIPLE` due to duplicated DirectSound GUIDs between `dxguid.lib` and `dsound_openal.obj`; this is expected and produces `LNK4006`/`LNK4088` warnings.
