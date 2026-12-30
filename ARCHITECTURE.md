# FreeFalcon Architecture Document

This document provides a comprehensive overview of the **FreeFalcon** (`FFViper.exe`) architecture as it currently exists in this repository. It is grounded directly in the source tree, solution layout (`FreeFalcon.sln`), and companion docs ([`README.md`](README.md), [`CAMPAIGN-SUPPLY-ENGINE.md`](CAMPAIGN-SUPPLY-ENGINE.md), [`WIP-NOTES.md`](WIP-NOTES.md)).

---

## Table of Contents

- [1. Overview & Heritage](#1-overview--heritage)
- [2. High-Level System Architecture](#2-high-level-system-architecture)
- [3. Solution & Project Inventory](#3-solution--project-inventory)
- [4. Startup & Lifecycle Flow](#4-startup--lifecycle-flow)
- [5. Threading Model & Simulation Loop](#5-threading-model--simulation-loop)
  - [5.1 Core Simulation & Engine Threads](#51-core-simulation--engine-threads)
  - [5.2 Audio Threads (`FalcSnd`)](#52-audio-threads-falcsnd)
  - [5.3 UI95 Menu Threads (2D UI)](#53-ui95-menu-threads-2d-ui)
  - [5.4 Conditional / On-Demand Threads](#54-conditional--on-demand-threads)
  - [5.5 Per-Thread Call Flows](#55-per-thread-call-flows)
- [6. Graphics, Shaders & VR Architecture](#6-graphics-shaders--vr-architecture)
  - [6.1 `IRenderBackend` Abstraction](#61-irenderbackend-abstraction)
  - [6.2 Concrete Backends](#62-concrete-backends)
  - [6.3 Scene, Terrain & Legacy Graphics Libraries](#63-scene-terrain--legacy-graphics-libraries)
  - [6.4 Unified HLSL Shader Pipeline](#64-unified-hlsl-shader-pipeline)
  - [6.5 OpenXR VR Integration](#65-openxr-vr-integration)
- [7. Audio Architecture](#7-audio-architecture)
- [8. Dynamic Campaign Engine](#8-dynamic-campaign-engine)
- [9. Tactical Simulation, Avionics & AI](#9-tactical-simulation-avionics--ai)
  - [9.1 Flight Model Breakdown](#91-flight-model-breakdown)
  - [9.2 Player vs. AI / Enemy Flight Model Selection](#92-player-vs-ai--enemy-flight-model-selection)
  - [9.3 Non-Player Vehicles (AI Aircraft, Helicopters, Ground & Naval Units)](#93-non-player-vehicles-ai-aircraft-helicopters-ground--naval-units)
  - [9.4 Player and Non-Player Weapons](#94-player-and-non-player-weapons)
  - [9.5 Sensors (Radar, RWR, IRST & Visual)](#95-sensors-radar-rwr-irst--visual)
  - [9.6 Cockpit, HUD, MFDs & ICP](#96-cockpit-hud-mfds--icp)
- [10. Networking & Entity Framework (VU2 + Comms)](#10-networking--entity-framework-vu2--comms)
- [11. Resource Management & Configuration](#11-resource-management--configuration)
  - [11.1 `ResMgr` & `files.dir` Archive Cache](#111-resmgr--filesdir-archive-cache)
  - [11.2 Configuration (`freefalcon.ini` & Pilot Profiles)](#112-configuration-freefalconini--pilot-profiles)
- [12. Cross-Platform Layer (`src/platform/`)](#12-cross-platform-layer-srcplatform)
- [13. Build System & Runtime Assets](#13-build-system--runtime-assets)
- [14. Key Architectural Invariants & Notes](#14-key-architectural-invariants--notes)
- [15. Class Catalog & Relationship Diagrams](#15-class-catalog--relationship-diagrams)
  - [15.1 Core Entity, Networking & VU2](#151-core-entity-networking--vu2)
  - [15.2 Campaign Engine](#152-campaign-engine)
  - [15.3 Tactical Simulation, Vehicles, Weapons, AI & Avionics](#153-tactical-simulation-vehicles-weapons-ai--avionics)
  - [15.4 Rendering, Shaders & OpenXR VR](#154-rendering-shaders--openxr-vr)
  - [15.5 Orchestration & UI95 Framework](#155-orchestration--ui95-framework)
- [16. Key Runtime Sequence Diagrams](#16-key-runtime-sequence-diagrams)
  - [16.1 Per-Frame 3D Flight & Render Loop](#161-per-frame-3d-flight--render-loop)
  - [16.2 AI / Enemy Flight Model Switching](#162-ai--enemy-flight-model-switching)
  - [16.3 Weapon Launch & Damage Replication](#163-weapon-launch--damage-replication)
  - [16.4 Campaign Tick & Bubble Deaggregation](#164-campaign-tick--bubble-deaggregation)
  - [16.5 Sensor Detection & MFD / HUD Rendering](#165-sensor-detection--mfd--hud-rendering)
  - [16.6 OpenXR VR Stereo Frame Loop (Turbo Mode)](#166-openxr-vr-stereo-frame-loop-turbo-mode)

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

There is no single fixed thread pool — each subsystem spawns its own OS threads directly via `CreateThread`, `_beginthreadex`, `_beginthread`, or `std::thread` (`F4CreateThread` in `src/falclib/threads.cpp` is a generic wrapper helper). In normal operation, FreeFalcon uses roughly **7–10 active threads** (plus internal threads owned by OpenAL Soft, the GPU driver, or the OpenXR runtime).

### 5.1 Core Simulation & Engine Threads

| Thread | Where Created | Purpose |
| --- | --- | --- |
| **Main / UI Thread** | `WinMain` / `ff_main_linux` | Pumps OS/SDL3 window messages, drives application lifecycle. |
| **Campaign Thread** | `src/falclib/threadmgr.cpp:37` | Steps the strategic theater simulation (`campaign_thread`: supply/production, ATO/GTM/NTM tasking). |
| **Sim Thread** | `src/falclib/threadmgr.cpp:87` | Drives the real-time tactical simulation (`sim_thread`). |
| **SimLoop / Graphics Control Thread** | `src/sim/simloop/simloop.cpp:188` | Drives `SimulationLoopControl` transitions (`SimLoopWrapper` / `StartingGraphicsWrapper`), bubble rebuilds (`RebuildBubble`), and `OTWDrive`'s frame loop. On `x64`, x87 precision control (`_PC_24`) is skipped because SSE2 does not support it; truncation rounding (`_RC_CHOP` / `FE_TOWARDZERO`) is still set. |
| **Timer Thread** | `src/falclib/timerthread.cpp:70` | Drives the simulation clock. |
| **Loader Thread** | `src/graphics/utils/loader.cpp:80` | Background async loading for terrain, textures, and assets (`src/utils/loader.cpp:73` is an alternate copy). |

### 5.2 Audio Threads (`FalcSnd`)

| Thread | Where Created | Purpose |
| --- | --- | --- |
| **Sound Stream Thread** | `src/falcsnd/psound.cpp:2454` | Streaming audio buffer refill (`StreamThread`). |
| **Voice Manager Thread** | `src/falcsnd/voicemanager.cpp:281` | Queues and plays radio chatter/speech. |

### 5.3 UI95 Menu Threads (2D UI)

`C_Handler` (`src/ui95/chandler.cpp`) spawns up to **3 threads** while in the 2D menus:

- **`OutputLoop`** (`src/ui95/chandler.cpp:1796`) — UI rendering/output
- **`ControlLoop`** (`src/ui95/chandler.cpp:1864`) — UI input/control handling
- **`TimerLoop`** (`src/ui95/chandler.cpp:1919`) — UI animations/timers

### 5.4 Conditional / On-Demand Threads

| Thread | Where Created | When Active |
| --- | --- | --- |
| **OpenXR VR Wait Thread** (`xrWaitThread`) | `src/graphics/dxengine/openxrbackend.cpp:2376` (`std::thread`) | Only when OpenXR VR is active. |
| **TCP Networking** (`AcceptConnection` / `RequestConnection`) | `src/comms/tcp.c:280`, `397` | During TCP connect/accept. |
| **DirectPlay Networking** (`ghConnectThread` / `ReceiveThread`) | `src/comms/comdplay.c:352`, `861` | Legacy DirectPlay transport path. |
| **AVI Movie Playback** (`fillerThread` / `movieThread`) | `src/movie/avimovie.cpp:783`, `792` | Windows-only, while a cutscene plays. |
| **ResMgr Async I/O** (`asynch_read` / `asynch_write`) | `src/codelib/resources/reslib/src/resmgr.c:4394`, `4470` | Transient `_beginthread` workers for async resource I/O. |
| **Crash Handler** (`DumpThread`) | `src/crashhandler/crashhandler.cpp:1376` | Only when generating a crash dump. |

### 5.5 Per-Thread Call Flows

```text
Main / UI Thread (src/ui/src/winmain.cpp)
WinMain()
 ├── Read config (F4GetRegistryString / F4GetRegistryDword -> freefalcon.ini)
 ├── Mount data paths & files.dir cache (ResMgr)
 ├── Load theater.lst & current theater (TheaterList)
 ├── DeviceIndependentGraphicsSetup() / DXContext::Init() -> D3D12Backend or VulkanBackend
 ├── OpenXRBackend init (if g_bUseOpenXR; PreInitVulkan() before VkDevice on Vulkan)
 ├── Initialize UI95 (C_Handler, loads CMN_SCF.LST)
 └── Message pump loop (Win32 GetMessage/DispatchMessage or SDL3 ff_events)
       └── Clean shutdown (OpenXRBackend, IRenderBackend)

Campaign Thread (src/campaign/campupd/campaign.cpp:2581)
CampaignThread()                          // SEH __try/__except wrapper
 └── HandleCampaignThread()
      └── while (ThreadManager::campaign_active())
           ├── CampEnterCriticalSection() -> TheCampaign.vuThread->Update(20) -> CampLeaveCriticalSection()
           ├── Handle CAMP_SUSPEND_REQUEST flag
           ├── SendRequestedData()
           ├── [if CAMP_SUSPENDED or CAMP_TACTICAL_PAUSE]
           │     └── TheCampaign.vuThread->Update(-1), campaign_signal_sim(), campaign_wait_for_sim() -> continue
           ├── UpdatePlayerSessions()
           ├── FalconEntity::DoCampaignDirtyData(vuxRealTime)
           ├── DoCompressionLoop()
           ├── Advance TheCampaign.CurrentTime (max 1 min delta; adjusts temp compression)
           ├── [if deltatime > 0 && CAMP_LOADED]
           │     ├── instant_action::check_next_wave()   (Instant Action only)
           │     ├── DoTacticalLoop(startup) OR DoCampaignLoop(startup)
           │     ├── TheCampaign.vuThread->Update(20)
           │     └── UpdateRealUnits(deltatime)          (if IsMaster())
           ├── Sleep(1) (when doUI) or signal/wait sync with SimLoop
           └── ThreadManager::campaign_signal_sim() / campaign_wait_for_sim()

SimLoop / Tactical Simulation Thread (src/sim/simloop/simloop.cpp:167, 311)
SimulationLoopControl::StartSim()
 ├── SimDriver.Startup()
 ├── ThreadManager::start_sim_thread(SimLoopWrapper)
 └── CreateThread(StartingGraphicsWrapper)

SimLoopWrapper()                          // SEH __try/__except wrapper
 └── SimulationLoopControl::Loop()
      ├── Set FPU rounding to truncate (_RC_CHOP / FE_TOWARDZERO)
      ├── currentMode = RunningSim
      └── do
           ├── sim_tick++; set_spinner1(sim_tick)
           ├── InputCycle() (if RunningGraphics) OR NoInputCycle()
           ├── RebuildBubble(forced)                 (periodic or when gRebuildBubbleNow)
           ├── [if NO_TIMER_THREAD] advance vuxGameTime & call RealTimeFunction()
           ├── FalconEntity::DoSimDirtyData(vuxRealTime)
           ├── CampEnterCriticalSection() -> SimDriver.Cycle() -> CampLeaveCriticalSection()
           └── switch (currentMode)
                 ├── StartRunningGraphics / RunningGraphics:
                 │     ├── RewakeSessions() (if sRewakeSessions)
                 │     └── OTWDriver.Cycle()         // 3D scene + cockpit/MFD + Present/OpenXR
                 └── (state transitions to stop/cleanup)

StartingGraphics Thread (src/sim/simloop/simloop.cpp:651)
StartingGraphicsWrapper()                 // SEH __try/__except wrapper
 └── SimulationLoopControl::StartLoop()
      └── while (1)
           ├── WaitForSingleObject(wait_for_start_graphics, INFINITE)
           ├── F4SilenceVoices()
           ├── TheTimeOfDay.Cleanup() / TheTimeOfDay.Setup("<theaterdir>/weather")
           ├── Suspend campaign or SetTimeCompression(1) based on game mode / online
           ├── SimDriver.SetMotion(1)
           ├── ThreadManager::slow_campaign()        // drops campaign priority to IDLE
           ├── OTWDriver.SetOwnshipPosition(flight)
           ├── OTWDriver.Enter()                     // brings up 3D renderer & cockpit
           ├── [if MP client] send FalconSimCampMessage::simcampRequestAllDeagData
           ├── FalconLocalSession->AttachCamera(flight)
           ├── SimDriver.Enter()
           ├── OTWDriver.SplashScreenUpdate(1)
           └── Wait while flight->IsAggregate() (up to 120s timeout)

Timer Thread (src/falclib/timerthread.cpp:26, priority ABOVE_NORMAL)
timerThread()
 └── while (timerRunning)
      ├── vuxRealTime = GetTickCount()
      ├── delta = min(vuxRealTime - lastStartTime, MAX_TIME_DELTA)
      ├── Advance vuxGameTime by delta * gameCompressionRatio (capped at gCompressTillTime)
      ├── lastStartTime = vuxRealTime
      ├── if (timerRTFunction < vuxRealTime) -> RealTimeFunction(vuxRealTime, NULL)  // every 20 ms
      └── Sleep(THREAD_TIME_SLICE)

Async Loader Thread (src/graphics/utils/loader.cpp:130)
Loader::MainLoopWrapper(myself)
 └── Loader::MainLoop()
      └── while (!shutDown)
           ├── if (paused == RUNNING)
           │     ├── ObjectLOD::UpdateLods()         // stream 3D model LODs
           │     ├── TheTextureBank.UpdateBank()     // stream/upload textures
           │     └── while ((Active = GetNextRequest()) && !shutDown)
           │           └── Active->callback(Active)  // notify requestor & free entry
           └── wait on WakeEventHandle / TickDelay

Sound Stream Thread (src/falcsnd/psound.cpp:3309)
CSoundMgr::StreamThread(myself)
 └── CSoundMgr::ThreadHandler()
      ├── BuildObjectList(hArray, &nHandles, sstreams)
      └── Wait on stream notification events, refill OpenAL/DirectSound stream buffers

Voice Manager Thread (src/falcsnd/voicemanager.cpp:270)
VoiceManager::CallVoiceThread()
 └── _beginthreadex(VoiceManagementThread, falconVoices)
      └── Waits on VMWakeEventHandle, dequeues/filters radio chatter, dispatches playback

UI95 Menu Threads (src/ui95/chandler.cpp:1664-1765)
 ├── OutputLoop()  -> DoOutputLoop()      // Wait(WakeOutput_, 40), TestCooperativeLevel/RestoreAll, Update(), CopyToPrimary()
 ├── ControlLoop() -> DoControlLoop()     // Widget/input polling on WakeControl_ / ControlSleep_
 └── TimerLoop()   -> PostTimerMessage()  // Periodic UI timer messages at TimerSleep_

OpenXR VR Wait Thread (src/graphics/dxengine/openxrbackend.cpp:2320, turbo mode only)
XrWaitThreadFn(OpenXRBackend::Impl* p)
 └── for (;;)
      ├── Wait on xrWaitCv until (xrWaitPending || xrWaitExit)
      ├── if (xrWaitExit) return
      ├── xrWaitPending = false; xrWaitInFlight = true
      ├── xrWaitFrame(session, &fwi, &fs)            // overlaps runtime pacing with app frame
      ├── Store xrWaitRes / xrWaitState; xrWaitInFlight = false; xrWaitReady = true
      └── xrWaitCv.notify_all()
```

Transient/conditional threads: `AcceptConnection`/`RequestConnection` (`src/comms/tcp.c`), `ReceiveThread` (`src/comms/comdplay.c`), `fillerThread`/`movieThread` (`src/movie/avimovie.cpp`), `asynch_read`/`asynch_write` (`src/codelib/resources/reslib/src/resmgr.c`), and `DumpThread` (`src/crashhandler/crashhandler.cpp`).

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

### 9.1 Flight Model Breakdown

Called each tactical tick via `SimLoop` → `SimDriver.Cycle()` → `AircraftClass::Exec()` → `AirframeClass::Exec()`:

| Area | Files | Responsibility |
| --- | --- | --- |
| **Fixed-wing core** | `src/sim/include/airframe.h`, `src/sim/airframe/airframe.cpp` | `AirframeClass` (along with `AeroData`, `AuxAeroData`, `EngineData`, `RollData`, `GearData`) and main step driver. |
| **Equations of motion** | `src/sim/airframe/eom.cpp` | 6-DOF integration of position, velocity, attitude, and angular rates. |
| **Aerodynamics & atmosphere** | `aero.cpp`, `atmos.cpp`, `turbulence.cpp` | Lift/drag/moment coefficients, density/pressure/temperature/speed of sound, turbulence. |
| **Flight control system (FLCS)** | `fcs.cpp`, `pitch.cpp`, `roll.cpp`, `yaw.cpp`, `axial.cpp`, `gain.cpp`, `limiters.cpp`, `trim.cpp` | Control laws, per-axis response, longitudinal thrust/drag, gains, G/AoA limiters, trim. |
| **Propulsion & gear** | `engine.cpp`, `gear.cpp` | Thrust, fuel flow, afterburner, spool dynamics, landing gear, ground contact, brakes, steering. |
| **Simplified AI models** | `afsimple.cpp`, `supersimple.cpp`, `cruise.cpp` | Lightweight flight models and cruise/autopilot helpers for AI/distant aircraft. |
| **Data & initialization** | `readin.cpp`, `init.cpp` | Loads aircraft `.dat` aerodynamic tables and initializes airframe state. |
| **Helicopter model** | `src/sim/helo/helimm.cpp`, `src/sim/helo/helimain.cpp` | `HeliMMClass` rotorcraft math model and per-tick `HelicopterClass` integration. |

### 9.2 Player vs. AI / Enemy Flight Model Selection

Both the player and AI/enemy aircraft use the **same `AirframeClass`** (`src/sim/airframe/airframe.cpp:633`). There is no separate enemy flight model; instead, `AirframeClass::Exec()` switches between paths based on `simpleMode`, which AI pilots update dynamically via `DigitalBrain::SelectFlightModel()` (`src/sim/digi/dlogic.cpp:1028`):

| Mode | Call Path | When Used |
| --- | --- | --- |
| **`SIMPLE_MODE_OFF`** (Full 6-DOF) | `SimLibMinorPerMajor` minor-frame loop: `Atmosphere()` → `FlightControlSystem()` → `Aerodynamics()` → `EngineModel()` / `MultiEngineModel()` → `RandomFailureModel()` → `SetFlapsPlayer()` → `Accelerometers()` → `EquationsOfMotion(SimLibMinorFrameTime)` | **Player** (always, except autopilot), and **AI/enemy aircraft** when reacting to a threat (`threatPtr != NULL`), ejected/dying, in combat/evasive modes (`BVREngage`, `WVREngage`, `GunsEngage`, `MissileEngage`, `GunsJink`, `CollisionAvoid`, `RTB`, `OverB`, `Roop`, default), `FollowOrders`/`Wingy` with `AI_USE_COMPLEX`, or `Refueling` with `g_bAIRefuelInComplexAF`. |
| **`SIMPLE_MODE_AF`** (Simplified) | Once per major frame (no `FlightControlSystem()` or `EquationsOfMotion()`): `Atmosphere()` → `Aerodynamics()` → `Axial(SimLibMajorFrameTime)` → `EngineModel()` / `MultiEngineModel()` → `Accelerometers()` → `SimpleModel()` → `RunLandingGear()` | **AI/enemy aircraft** during routine flight: on the ground (avoids a historical QNaN crash), `Waypoint`, `Loiter`, `Landing`, `Takeoff`, `FollowOrders`/`Wingy` (unless `AI_USE_COMPLEX`), `Refueling` (unless `g_bAIRefuelInComplexAF`), and **autopilot**. Transitioning back to `SIMPLE_MODE_OFF` calls `AirframeClass::Reinit()`. |
| **`SIMPLE_MODE_HF`** (Helicopter easter egg) | `RunHeliModel()` | Only when `hf` is set and `simpleMode == SIMPLE_MODE_HF`. World helicopters use `HeliMMClass` (`src/sim/helo/helimm.cpp`). |

### 9.3 Non-Player Vehicles (AI Aircraft, Helicopters, Ground & Naval Units)

All tactical vehicles descend from `SimVehicleClass` (`src/sim/include/simveh.h`) and only exist as full 3D entities while **deaggregated** inside the player's bubble (`RebuildBubble`). Outside the bubble, they are simulated abstractly at the campaign layer (`UnitClass` subclasses updated by `UpdateRealUnits()`).

| Vehicle Type | 3D Class & Physics | AI Controller | Key Files & Notes |
| --- | --- | --- | --- |
| **Fixed-wing AI / Enemy** | `AircraftClass` + `AirframeClass` | `DigitalBrain` (`src/sim/digi/`) | Full behavioral state machine: BVR/WVR engage (`bvrengage.cpp`, `wvrengage.cpp`), guns/missile engage (`gengage.cpp`, `mengage.cpp`), defensive jinks/missile defeat (`gunsjink.cpp`, `mdefeat.cpp`), ground attack (`gndattck.cpp`), takeoff/landing (`landme.cpp`), refueling (`refuel.cpp`), wingman/flight-lead coordination (`wingai.cpp`, `wingman.cpp`, `flitlead.cpp`). Specialized brains: `TankerBrain` (`tankbrn.cpp`), FAC (`facbrain.cpp`). Dynamically switches between `SIMPLE_MODE_OFF` and `SIMPLE_MODE_AF` via `SelectFlightModel()`. |
| **Helicopters** | `HelicopterClass` + `HeliMMClass` | `HeliBrain` (`src/sim/hdigi/`) | Rotorcraft math model (`src/sim/helo/helimm.cpp`), per-tick loop (`helimain.cpp`), own `FCC`, `SMSClass`, and `GunClass`. AI handles waypoints, engagement, missile defeat, ground attack, and wingman logic (`h_dlogic.cpp`, `h_engage.cpp`, `h_mengage.cpp`, `h_gengage.cpp`, `h_mdefeat.cpp`, `h_waypoint.cpp`). |
| **Ground Vehicles & Infantry** | `GroundClass` | `GNDAIClass` (`src/sim/ground/gndai.cpp`) | Tanks, APCs, artillery, trucks, towed guns (`truckDrawable`), foot squads (`isFootSquad`), and air-defense/SAM units (`isAirDefense`, `isEmitter`, `allowSamFire`, `nextSamFireTime`). SAM/AAA batteries link to a shared battalion fire-control radar vehicle via `battalionFireControl` (`FindBattalionFireControl()`). Throttled by `thoughtRate` / `processRate` timers. Key files: `grndmain.cpp`, `gndai.cpp`, `gndapi.cpp`, `campgrnd.cpp`, `target.cpp`, `weapon.cpp`. |
| **Naval Vessels (Ships)** | `GroundClass` (`isShip = 1`) | `GNDAIClass` | There is no separate 3D `ShipClass`; naval vessels deaggregated from a campaign `TaskForceClass` (`src/campaign/camptask/navunit.cpp`) run as `GroundClass` entities with the `isShip` bitfield set. |
| **Static Objective Features** | `SimFeatureClass` (`SimStaticClass`) | — | Buildings, bridges, runways, power plants, and static radars deaggregated from `ObjectiveClass`. |

### 9.4 Player and Non-Player Weapons

All weapons inherit from `SimWeaponClass` (`src/sim/include/simweapn.h`, a `SimMoverClass` subclass) and are stored on vehicles via `SMSBaseClass` / `SMSClass` (`src/sim/include/sms.h`). **Player, AI aircraft, helicopters, and ground/SAM units share the same underlying munition simulation classes** — the difference is **who selects, aims, and triggers them**:

| Weapon Class | Module | Key Simulation Files | Notes |
| --- | --- | --- | --- |
| **`MissileClass`** | `src/sim/missile/` | `missmain.cpp`, `launch.cpp`, `seeker.cpp`, `guidance.cpp`, `fcs.cpp`, `aero.cpp`, `engine.cpp`, `eom.cpp`, `atmos.cpp`, `pitch.cpp`, `yaw.cpp`, `gains.cpp`, `apprch.cpp`, `status.cpp`, `mavdisp.cpp`, `misldisp.cpp` | Full miniature airframe/seeker simulation for A-A missiles, A-G missiles (AGM-65/HARM), and SAMs: propulsion, 6-DOF/pitch-yaw guidance, IR/radar/optical seekers, fuzing, and sensor display feeds (`mavdisp.cpp`). |
| **`BombClass`** | `src/sim/bomb/` | `bombmain.cpp`, `bombfunc.cpp`, `lau.cpp`, `readin.cpp`, `chaffmain.cpp`, `flaremain.cpp`, `debrismain.cpp` | Unguided, LGB, and JDAM/smart bombs (with `PB`/`TOO` modes in `SMSBaseClass`), rocket pods (`lau.cpp`), plus countermeasures (`chaffmain.cpp`, `flaremain.cpp`) and debris (`debrismain.cpp`). |
| **`GunClass`** | `src/sim/guns/` | `guns.cpp`, `gunsfunc.cpp`, `shells.cpp`, `tracers.cpp` | Aircraft cannons, helicopter guns, AAA, and ground vehicle main guns/machine guns; handles ballistic shells, tracers, and hit detection (`TRACER_HIT_GROUND`, etc.). |

#### Player vs. Non-Player Weapon Control

| Aspect | Player Aircraft | AI Aircraft / Helicopters | Ground / SAM / Naval (`GroundClass`) |
| --- | --- | --- | --- |
| **Stores Management** | `SMSClass` (`MasterArmState`, jettison modes, hardpoints, MFD `SmsDrawable`) | `SMSClass` (same stores/hardpoint model) | `SMSBaseClass` (`GroundClass::Sms`) |
| **Aiming & Release** | Manual via `FireControlComputer` (`src/sim/include/fcc.h`), HOTAS/pickle/trigger | `DigitalBrain` (`gengage.cpp`, `mengage.cpp`, `gndattck.cpp`) / `HeliBrain` (`h_engage.cpp`, `h_mengage.cpp`, `h_gengage.cpp`) | `GroundClass::DoWeapons()` & `RotateTurret()` (`src/sim/ground/weapon.cpp`) |
| **Keep-Alive & Tracking** | Managed inside `SimDriver.Cycle()` / `AircraftClass::Exec()` | Same (`AircraftClass::Exec()` / `HelicopterClass::Exec()`) | `GroundClass::WeaponKeepAlive()` (`weapon.cpp`) updates in-flight shells/tracers and SAM radar linking (`battalionFireControl`, `VEH_USES_UNIT_RADAR`). |
| **Remote / Networked** | Replicated via VU2 entity creation + fire/damage/death messages (`FalconDamageMessage`, `FalconDeathMessage`) | Same | Same (`FiremsgsendTime` throttles gun-fire message spam). |

### 9.5 Sensors (Radar, RWR, IRST & Visual)

All sensors inherit from `SensorClass` (`src/sim/include/sensclas.h`), which itself inherits from `MfdDrawable` so sensors can render directly onto cockpit MFD pages. Each `SimMoverClass` owns a `sensorArray` updated every tick.

| Sensor Family | Base / Key Classes | Directory | Key Files & Notes |
| --- | --- | --- | --- |
| **Radar** | `RadarClass` → `RadarDopplerClass` (plus specialized subclasses) | `src/sim/radar/` | `radar.cpp` (base), `radardoppler.cpp` (full APG-68-style A-A/A-G Doppler radar), `bscope.cpp` (A-A B-scope display), `gmscope.cpp` (ground-mapping radar scope), `modes.cpp`, `state.cpp`, `detect.cpp`, `beam.cpp`, `beamrider.cpp`. Simplified/role-specific variants: `radardigi.cpp` (AI aircraft), `radar360.cpp`, `radaragonly.cpp`, `radarmissile.cpp` (active radar missile seekers), `radarsuper.cpp`. |
| **RWR & Anti-Radiation** | `RwrClass` | `src/sim/rwr/` | `rwr.cpp` (base), `playerrwr.cpp`, `alr56.cpp` (ALR-56M RWR), `vehrwr.cpp` (vehicle/AI RWR), `detect.cpp`, `tracklst.cpp`. Also houses HARM targeting/seeker sensors: `harmpod.cpp`, `harmseeker.cpp`, `easyhts.cpp`, `advancedhts.cpp`. |
| **IRST (Infrared)** | `IrstClass` | `src/sim/irst/` | `irst.cpp`, `detect.cpp` — passive infrared search and track detection. |
| **Visual & Laser Pod** | `VisualClass` | `src/sim/visual/` | `visual.cpp` (base), `eyeball.cpp` (line-of-sight visual acquisition), `laserpod.cpp` (targeting/laser designator pod). |

> **Note:** On the ground, SAM/AAA batteries can share a battalion fire-control radar vehicle via `GroundClass::battalionFireControl` (`FindBattalionFireControl()`), gated by `VEH_USES_UNIT_RADAR`.

### 9.6 Cockpit, HUD, MFDs & ICP

Cockpit presentation spans three simulation modules plus the 3D virtual cockpit helpers in `OTWDrive`:

| Area | Key Classes / Base | Directory | Key Files & Notes |
| --- | --- | --- | --- |
| **2D Cockpit** | `CockpitManager` (`src/sim/include/cpmanager.h`) | `src/sim/cockpit/` | Panel/surface/object management (`cpmanager.cpp`, `cppanel.cpp`, `cpsurface.cpp`, `cpobject.cpp`, `button.cpp`), instruments & gauges (`cpadi.cpp`, `cphsi.cpp`, `cpdial.cpp`, `cpgauge.cpp`, `cpdigits.cpp`, `cpmachasi.cpp`, `cpded.cpp`, `cpindicator.cpp`, `cplight.cpp`, `cpchev.cpp`, `cplift.cpp`, `cptext.cpp`), callbacks (`cb*.cpp`), mirrors (`cpmirror.cpp`), kneeboard (`kneeboard.cpp`, `cpkneeview.cpp`), cursor/popups (`cpcursor.cpp`, `popcb.cpp`, `popmenu.cpp`), cockpit audio (`cpsound.cpp`). |
| **3D Virtual Cockpit** | `OTWDriverClass` / `VDial` | `src/sim/otwdrive/` | `vcock.cpp` (virtual cockpit rendering and head/eye positioning, including VR stereo), `vdials.cpp` (3D dial textures/geometry). |
| **HUD** | `HudClass : DrawableClass` (`src/sim/include/hud.h`), `HudDataType` | `src/sim/displays/` | Core HUD (`hud.cpp`) plus mode-specific symbology: navigation (`navhud.cpp`), A-G (`gndhud.cpp`), guns (`gunhud.cpp`), missiles (`mislhud.cpp`), and helpers (`helpers.cpp`). Drawn inside a stencil region (`IRenderer::SetHudStencil`) so HUD symbology clips cleanly to the combiner glass and does not draw over canopy bars. |
| **MFDs & SMS Display** | `MFDClass`, `MfdDrawable : DrawableClass` (`src/sim/include/mfd.h`) | `src/sim/displays/` | Core MFD controller (`mfd.cpp`), SMS stores pages (`sms.cpp`, `smsdraw.cpp`, `bombsms.cpp`, `gunsms.cpp`, `mslsms.cpp`, `invsms.cpp`), and page drawables: `MfdMenuDrawable` (`menumfd.cpp`), `BlankMfdDrawable` (`blankmfd.cpp`), `TestMfdDrawable` (`testmfd.cpp`), `DteMfdDrawable` (`dtemfd.cpp`), `FlcsMfdDrawable` (`flcsmfd.cpp`), `FlirMfdDrawable` (`flirmfd.cpp`), `LantirnDrawable` (`lantirn.cpp`, `lantmfd.cpp`), `WpnMfdDrawable` (`wpnmfd.cpp`), `TgpMfdDrawable` (`tgpmfd.cpp`), `HadMfdDrawable` (`hadmfd.cpp`). Sensor pages (`Radar`, `Rwr`, `Irst`, `Visual`) and `FireControlComputer` also derive from `MfdDrawable`. |
| **ICP & DED** | `ICPClass` (`src/sim/include/icp.h`) | `src/sim/icp/` | Up-front controller logic driving DED pages and scratchpad: `icp.cpp`, `scratchpad.cpp`, `icpcni.cpp`, `icpcomm.cpp`, `icpcrus.cpp`, `icpdlink.cpp`, `icpiff.cpp`, `icpils.cpp`, `icplist.cpp`, `icpmark.cpp`, `icpstpt.cpp`, `icpalow.cpp`, `icpfack.cpp`, `icpbackup.cpp`, `icpenter.cpp`, `icpnumbers.cpp`. |

> **RTT Rendering Note:** Cockpit MFDs and display atlases render to offscreen RTT targets (`ImageBuffer`), which require a depth buffer for 3D viewer overlays and rely on `IRenderBackend::SceneW()/SceneH()` to restore `gScreenSize` back to the scene target afterward.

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

---

## 15. Class Catalog & Relationship Diagrams

This section details the core classes in each subsystem (with their exact inheritance bases and source headers) followed by Mermaid `classDiagram` relationship diagrams.

---

### 15.1 Core Entity, Networking & VU2

| Class | Header | Base Class | Responsibility |
| --- | --- | --- | --- |
| `VuEntity` | `src/vu2/include/vuentity.h` | — | Root replicated world object: holds `VU_ID`, position/orientation, entity type, lifecycle state, and event dispatch hooks. |
| `FalconEntity` | `src/falclib/include/falcent.h` | `VuEntity` | FreeFalcon base entity adding dirty-bit replication tracking (`dirty_falcent`, `dirty_classes`, `dirty_score`), `falconFlags` (`FEC_HASPLAYERS`, `FEC_INVULNERABLE`, etc.), and `falconType` (`FalconCampaignEntity`, `FalconSimEntity`, etc.). |
| `VuTargetEntity` | `src/vu2/include/vusessn.h` | `VuEntity` | Network-addressable message destination. |
| `VuSessionEntity` | `src/vu2/include/vusessn.h` | `VuTargetEntity` | Represents a connected player/host session (callsign, team, game membership, latency/stats). |
| `VuGroupEntity` | `src/vu2/include/vusessn.h` | `VuTargetEntity` | Logical multicast group of target entities. |
| `VuGameEntity` | `src/vu2/include/vusessn.h` | `VuGroupEntity` | Represents an active multiplayer game session (`VuPlayerPoolGame` specializes the lobby pool). |
| `VuGlobalGroup` | `src/vu2/include/vusessn.h` | `VuGroupEntity` | Broadcast group containing all active sessions. |
| `VuDriver` | `src/vu2/include/vudriver.h` | — | Drives entity kinematics/state updates (`VuDeadReckon` → `VuDelaySlave` for remote entities, `VuMaster` for locally owned entities). |
| `VuCollection` | `src/vu2/include/vucoll.h` | — | Abstract container for `VuEntity` pointers; specialized by `VuLinkedList` (`VuFilteredList`, `VuOrderedList`, `VuLifoQueue`, `VuFifoQueue`), `VuHashTable` (`VuFilteredHashTable`, `VuDatabase`, `VuAntiDatabase`), `VuRedBlackTree`, and `VuGridTree`. |

```mermaid
classDiagram
    class VuEntity {
        #VuFlagBits flags_
        #VU_TIME lastUpdateTime_
        +Id() VU_ID
        +Type() ushort
        +Domain() VU_BYTE
        +OwnerId() VU_ID
        +IsLocal() VU_BOOL
        +XPos() BIG_SCALAR
        +YPos() BIG_SCALAR
        +ZPos() BIG_SCALAR
        +SetPosition(x, y, z)
        +SetDelta(dx, dy, dz)
        +SetYPR(yaw, pitch, roll)
        +SendCreate() VU_SEND_TYPE
    }
    class FalconEntity {
        -int dirty_falcent
        -int dirty_classes
        -int dirty_score
        -uchar falconFlags
        #char falconType
        -calc_dirty_bucket(dirty_score) int
    }
    class VuTargetEntity {
        #VuCommsContext bestEffortComms_
        #VuCommsContext reliableComms_
        #int dirty
        +IsTarget() VU_BOOL
        +HasTarget(id) VU_BOOL
        +InTarget(id) VU_BOOL
        +SendMessage(msg) int
        +GetMessages() int
        +FlushOutboundMessageBuffer() int
        +SetCommsHandle(ch, bufSize, packSize)
    }
    class VuSessionEntity {
        -ulong domainMask_
        -VU_SESSION_ID sessionId_
        -VU_ADDRESS address_
        -char* callsign_
        -VU_BYTE loadMetric_
        +SessionId() VU_SESSION_ID
        +Callsign() char*
        +Game() VuGameEntity*
        +JoinGroup(newgroup) VU_ERRCODE
        +LeaveGroup(group) VU_ERRCODE
        +JoinGame(newgame) VU_ERRCODE
    }
    class VuGroupEntity {
        #char* groupName_
        #ushort sessionMax_
        #VuOrderedList* sessionCollection_
        #int selfIndex_
        +IsGroup() VU_BOOL
        +SessionCount() int
        +AddSession(session) VU_ERRCODE
        +RemoveSession(session) VU_ERRCODE
        +SessionInGroup(session) VU_BOOL
    }
    class VuGameEntity {
        #ulong domainMask_
        #char* gameName_
        +IsGame() VU_BOOL
        +DomainMask() ulong
        +GameName() char*
        +AddSession(session) VU_ERRCODE
        +RemoveSession(session) VU_ERRCODE
    }
    class VuPlayerPoolGame {
        +SaveSize() int
        +Save(stream) int
        +Distribute(ent) VU_ERRCODE
    }
    class VuGlobalGroup {
        #VU_BOOL connected_
        +HasTarget(id) VU_BOOL
        +Connected() VU_BOOL
        +SetConnected(conn)
    }

    class VuDriver {
        #VU_TIME lastUpdateGameTime_
        #VuEntity* entity_
        +NoExec(timestamp)
        +Exec(timestamp)
        +Handle(event) VU_ERRCODE
        +ResetLastUpdateTime(time)
        +Entity() VuEntity*
    }
    class VuDeadReckon {
        #BIG_SCALAR drx_, dry_, drz_
        #SM_SCALAR d_drx_, d_dry_, d_drz_
        #SM_SCALAR dryaw_, drpitch_, drroll_
        #SM_SCALAR d_dryaw_, d_drpitch_, d_drroll_
        +ExecDR(timestamp)
        #Reset()
    }
    class VuDelaySlave {
        #VU_TIME lastRemoteUpdateTime_
        #SM_SCALAR dd_drx_, dd_dry_, dd_drz_
        #VU_TIME predictedTime_
        +Exec(timestamp)
        +NoExec(timestamp)
        +Handle(posUpdateEvent) VU_ERRCODE
    }
    class VuMaster {
        +Exec(timestamp)
        +ExecModel(timestamp) VU_BOOL
        -ResetToSendIfTime()
    }

    class VuCollection {
        -VuMutex mutex_
        -bool registered
        +Register()
        +Unregister()
        +Handle(msg) VU_ERRCODE
        +Insert(entity) VU_ERRCODE
        +Remove(entity) VU_ERRCODE
        +Find(eid) VuEntity*
        +Purge(all) uint
        +Count() uint
        +Type() VU_COLL_TYPE
    }
    class VuLinkedList {
        #VuEntityBinList l_
        +Purge(all) uint
        +Count() uint
        +Find(entityId) VuEntity*
        +Type() VU_COLL_TYPE
    }
    class VuFilteredList {
        #VuFilter* filter_
        +Handle(msg) VU_ERRCODE
        +Insert(entity) VU_ERRCODE
        +Remove(entity) VU_ERRCODE
        +ForcedInsert(entity) VU_ERRCODE
    }
    class VuOrderedList {
        +Insert(entity) VU_ERRCODE
        +ForcedInsert(entity) VU_ERRCODE
        +Type() VU_COLL_TYPE
    }
    class VuHashTable {
        #uint capacity_
        #uint key_
        #VuLinkedList* table_
        +Find(entityId) VuEntity*
        +Remove(entityId) VU_ERRCODE
        +Purge(all) uint
        +Count() uint
        #getIndex(id) uint
    }
    class VuDatabase {
        -VuHashTable* dbHash_
        +Handle(msg) VU_ERRCODE
        +HandleMove(ent, c1, c2)
        +Insert(entity) VU_ERRCODE
        +Remove(entity) VU_ERRCODE
        +SilentRemove(entity) VU_ERRCODE
        +Find(entityId) VuEntity*
        +Purge(all) uint
    }
    class VuRedBlackTree {
        -RBMap map_
        -VuKeyFilter* filter_
        +Key(ent) VU_KEY
        +Insert(entity) VU_ERRCODE
        +ForcedInsert(entity) VU_ERRCODE
        +Remove(entity) VU_ERRCODE
        +Find(entityId) VuEntity*
    }
    class VuGridTree {
        #VuRedBlackTree** table_
        #VuBiKeyFilter* filter_
        #uint rowcount_
        #VU_KEY bottom_, top_, rowheight_
        #VU_BOOL suspendUpdates_
        +Move(entity, c1, c2) VU_ERRCODE
        +SuspendUpdates()
        +ResumeUpdates()
        +Row(key1) uint
    }

    VuEntity <|-- FalconEntity
    VuEntity <|-- VuTargetEntity
    VuTargetEntity <|-- VuSessionEntity
    VuTargetEntity <|-- VuGroupEntity
    VuGroupEntity <|-- VuGameEntity
    VuGameEntity <|-- VuPlayerPoolGame
    VuGroupEntity <|-- VuGlobalGroup

    VuDriver <|-- VuDeadReckon
    VuDeadReckon <|-- VuDelaySlave
    VuDeadReckon <|-- VuMaster
    VuEntity o-- VuDriver : driven by

    VuCollection <|-- VuLinkedList
    VuLinkedList <|-- VuFilteredList
    VuFilteredList <|-- VuOrderedList
    VuCollection <|-- VuHashTable
    VuHashTable <|-- VuDatabase
    VuCollection <|-- VuRedBlackTree
    VuCollection <|-- VuGridTree
    VuDatabase o-- VuEntity : indexes
    VuGroupEntity o-- VuOrderedList : sessions
    VuHashTable o-- VuLinkedList : buckets
    VuGridTree o-- VuRedBlackTree : rows
```

---

### 15.2 Campaign Engine

| Class | Header | Base Class | Responsibility |
| --- | --- | --- | --- |
| `CampBaseClass` | `src/campaign/include/campbase.h` | `FalconEntity` | Base strategic entity with theater grid coordinates, team ownership, spotting flags, and aggregation/deaggregation state (links to 3D `SimBaseClass` components when inside the player bubble). |
| `ObjectiveClass` | `src/campaign/include/objectiv.h` | `CampBaseClass` | Static theater infrastructure (airbases, factories, refineries, power plants, ports, depots, bridges, SAM sites) connected by road/rail links. |
| `UnitClass` | `src/campaign/include/unit.h` | `CampBaseClass` | Mobile strategic unit holding vehicle rosters, supply/fuel, waypoints (`WayPointClass`), orders, and a `UnitDriver` (`VuMaster` subclass). |
| `AirUnitClass` | `src/campaign/include/airunit.h` | `UnitClass` | Base for air units; specialized by `PackageClass` (mission package), `FlightClass` (tactical flight of 1–4 aircraft), and `SquadronClass` (airbase squadron roster & airframes). |
| `GroundUnitClass` | `src/campaign/include/gndunit.h` | `UnitClass` | Base for land forces; specialized by `BrigadeClass` (parent command) and `BattalionClass` (maneuver/artillery/SAM battalion). |
| `TaskForceClass` | `src/campaign/include/navunit.h` | `UnitClass` | Naval surface/carrier group. |
| `TeamClass` | `src/campaign/include/team.h` | `FalconEntity` | National/faction state: supply, fuel, and replacement pools, diplomatic relations, and `TeamDoctrine`. |
| `CampManagerClass` | `src/campaign/include/manager.h` | `FalconEntity` | Base AI theater planner; specialized by `AirTaskingManagerClass` (`ATM`), `GroundTaskingManagerClass` (`GTM`), and `NavalTaskingManagerClass` (`NTM`). |
| `CampaignClass` | `src/campaign/include/cmpclass.h` | — | Top-level campaign state, time/clock, save/load, and theater metadata. |

```mermaid
classDiagram
    class FalconEntity {
        +Id() VU_ID
        +OwnerId() VU_ID
    }
    class CampBaseClass {
        -CampaignTime spotTime
        -short spotted
        -short camp_id
        -Control owner
        -TailInsertList* components
        -VU_ID deag_owner
        +GetCampId() short
        +GetSpotted() short
        +GetComponents() TailInsertList*
        +MakeCampBaseDirty(bits, score)
        +Save(stream) int
    }
    class ObjectiveClass {
        -CampObjectiveTransmitDataType obj_data
        +CampObjectiveStaticDataType static_data
        +CampObjectiveLinkDataType* link_data
        +ATCBrain* brain
        +Deaggregate(session) int
        +Reaggregate(session) int
        +ApplyDamage(cwfm, uchar) int
        +GetDetectionRange(mt) int
    }
    class UnitClass {
        -fourbyte roster
        -fourbyte unit_flags
        -GridIndex dest_x, dest_y
        -VU_ID cargo_id, target_id
        -uchar tactic, losses
        -ushort current_wp
        +UnitClassDataType* class_data
        +WayPoint wp_list
        +GetRoster() fourbyte
        +GetTactic() uchar
        +GetCurrentWaypoint() ushort
    }
    class AirUnitClass {
        +IsFlight() bool
        +IsPackage() bool
        +IsSquadron() bool
    }
    class FlightClass {
        +AssignPilots()
        +GetUnitSquadron() Squadron
        +GetTotalVehicles() int
    }
    class PackageClass {
        +AddFlight(flight)
        +GetMissionRequest()
    }
    class SquadronClass {
        +GetPilotData(pilot)
        +GetTotalStores()
    }
    class GroundUnitClass {
        +GetOrders()
        +GetFormation()
    }
    class BrigadeClass {
        +GetElement(i) Unit
    }
    class BattalionClass {
        +GetFullStrength()
        +MoveUnit()
    }
    class TaskForceClass {
        +GetRadarMode()
    }
    class TeamClass {
        -short initiative
        -ushort supplyAvail, fuelAvail, replacementsAvail
        +Team who
        +short stance[NUM_TEAMS]
        +ATM atm
        +GTM gtm
        +NTM ntm
        +TeamDoctrine doctrine
    }
    class CampManagerClass {
        +Team owner
        +DoCalculations()
    }
    class AirTaskingManagerClass {
        +AssignMission()
        +BuildPackage()
    }
    class GroundTaskingManagerClass {
        +AssignOrders()
    }
    class NavalTaskingManagerClass {
        +TaskNavalUnits()
    }
    class UnitDriver {
        +ExecModel(timestamp) VU_BOOL
    }
    class VuMaster {
        +Exec(timestamp)
        +ExecModel(timestamp) VU_BOOL
    }
    class CampaignClass {
        +CampaignTime CurrentTime
        +CampaignTime TimeOfDay
        +volatile ulong Flags
        +VuThread* vuThread
        +MissionEvaluationClass* MissionEvaluator
        +uchar* CampMapData, SamMapData, RadarMapData
        +char TheaterName[], Scenario[], SaveFile[]
    }
    class WayPointClass {
        +GetLocation(x, y, z)
        +GetWPArrivalTime()
        +GetWPAction()
    }
    class TeamDoctrine {
        +GetRule(type)
    }

    FalconEntity <|-- CampBaseClass
    FalconEntity <|-- TeamClass
    FalconEntity <|-- CampManagerClass

    CampBaseClass <|-- ObjectiveClass
    CampBaseClass <|-- UnitClass

    UnitClass <|-- AirUnitClass
    AirUnitClass <|-- FlightClass
    AirUnitClass <|-- PackageClass
    AirUnitClass <|-- SquadronClass

    UnitClass <|-- GroundUnitClass
    GroundUnitClass <|-- BrigadeClass
    GroundUnitClass <|-- BattalionClass

    UnitClass <|-- TaskForceClass

    CampManagerClass <|-- AirTaskingManagerClass
    CampManagerClass <|-- GroundTaskingManagerClass
    CampManagerClass <|-- NavalTaskingManagerClass

    VuMaster <|-- UnitDriver
    UnitClass *-- UnitDriver : kinematics
    UnitClass *-- WayPointClass : route
    TeamClass *-- TeamDoctrine : doctrine
    PackageClass o-- FlightClass : coordinates
    BrigadeClass o-- BattalionClass : commands
    CampaignClass o-- TeamClass : manages
    CampaignClass o-- CampManagerClass : schedules
```

---

### 15.3 Tactical Simulation, Vehicles, Weapons, AI & Avionics

| Class | Header | Base Class | Responsibility |
| --- | --- | --- | --- |
| `SimBaseClass` | `src/sim/include/simbase.h` | `FalconEntity` | Root 3D tactical entity: holds `DrawableObject*`, link to parent `CampBaseClass*`, special/non-local data, damage/death message handlers. |
| `SimFeatureClass` | `src/sim/include/simfeat.h` | `SimStaticClass` | Deaggregated static objective features (buildings, bridges, runway segments, radars). |
| `SimMoverClass` | `src/sim/include/simmover.h` | `SimBaseClass` | Moving 3D entity with velocity/DOF/switch state and attached `SensorClass` array. |
| `SimVehicleClass` | `src/sim/include/simveh.h` | `SimMoverClass` | Controlled vehicle with `BaseBrain*`, `FireControlComputer*`, `SMSBaseClass*`, `RadioClass*`, `PilotInputs*`, and `WayPointClass*`. |
| `AircraftClass` | `src/sim/include/aircrft.h` | `SimVehicleClass` | Fixed-wing aircraft owning `AirframeClass*`, `SMSClass*`, `DigitalBrain*` (or `TankerBrain*`), `GunClass*`, and `FackClass*` (faults). |
| `HelicopterClass` | `src/sim/include/helo.h` | `SimVehicleClass` | Rotorcraft owning `HeliMMClass*` and `HeliBrain*`. |
| `GroundClass` | `src/sim/include/ground.h` | `SimVehicleClass` | Ground vehicle/SAM/air defense unit with turret/gun/missile support. |
| `AirframeClass` | `src/sim/include/airframe.h` | — | 6-DOF aerodynamics, engine, roll, and landing gear physics model (`AeroData`, `AuxAeroData`, `EngineData`, `RollData`, `GearData`). |
| `SimWeaponClass` | `src/sim/include/simweapn.h` | `SimMoverClass` | Base munition; specialized by `MissileClass`, `BombClass`, and `GunClass`. |
| `EjectedPilotClass` | `src/sim/include/simeject.h` | `SimMoverClass` | Ejected pilot / parachute entity. |
| `BaseBrain` | `src/sim/include/simbrain.h` | — | Abstract AI pilot/controller; specialized by `DigitalBrain` (fixed-wing AI), `HeliBrain`, and `TankerBrain`. |
| `MfdDrawable` | `src/sim/include/mfd.h` | `DrawableClass` | Base drawable for cockpit avionics pages rendered onto MFDs. |
| `SensorClass` | `src/sim/include/sensclas.h` | `MfdDrawable` | Base sensor model; specialized by `RadarClass` and `RwrClass` (and IR/visual sensors). |
| `FireControlComputer` | `src/sim/include/fcc.h` | `MfdDrawable` | Weapon delivery/targeting computer (A-A / A-G modes, symbology, release cues). |

```mermaid
classDiagram
    class FalconEntity {
        +Id() VU_ID
        +falconType
    }
    class SimBaseClass {
        -VuBin~CampBaseClass~ campaignObject
        +SimBaseSpecialData specialData
        #float strength, maxStrength
        +float pctStrength
        +DrawableObject* drawPointer
        +WeaponKeepAlive()
        +JoinFlight()
    }
    class SimStaticClass {
        +Init(initData)
    }
    class SimFeatureClass {
        +Wake() int
        +Sleep() int
    }
    class SimMoverClass {
        #int numDofs, numSwitches
        #float* DOFData
        +SensorClass** sensorArray
        +int numSensors
        +SimObjectType* targetPtr, targetList
        +GetVt() float
        +GetKias() float
        +Init(initData)
    }
    class SimVehicleClass {
        #BaseBrain* theBrain
        +PilotInputs* theInputs
        +SOI curSOI
        +WayPointClass* curWaypoint, waypoint
        +SendFireMessage(...)
        +InitWeapons(type, num)
        +SOIManager(newSOI)
        +Brain() BaseBrain*
    }
    class AircraftClass {
        +AirframeClass* af
        +DigitalBrain* dbrain
        +SMSClass* Sms
        +GunClass* Guns
        +Exec() int
        +ApplyDamage(msg)
    }
    class HelicopterClass {
        +HeliMMClass* hf
        +HeliBrain* hBrain
        +SMSClass* Sms
        +GunClass* Guns
        +Exec() int
    }
    class GroundClass {
        +GNDAIClass* gai
        +SMSBaseClass* Sms
        +GroundClass* battalionFireControl
        +bool isAirDefense, isEmitter, isShip
        +DoWeapons() BOOL
        +RotateTurret()
        +WeaponKeepAlive()
    }
    class SimWeaponClass {
        +Start(...)
        +Exec() int
    }
    class MissileClass {
        +Launch()
        +RunSeeker()
        +RunGuidance()
    }
    class BombClass {
        +Start(pos, vel)
        +Exec() int
    }
    class GunClass {
        +Exec() int
        +FireShell()
    }
    class EjectedPilotClass {
        +Exec() int
    }

    class AirframeClass {
        +int simpleMode
        +Exec()
        +SimpleModel()
        +Reinit()
        +SetSimpleMode(mode)
    }
    class BaseBrain {
        +Exec()
    }
    class DigitalBrain {
        +SelectFlightModel() int
        +Exec()
    }

    class DrawableClass {
        +Display(display)
    }
    class MfdDrawable {
        +Display(display)
        +DisplayExit()
    }
    class SensorClass {
        +SensorData dataProvided
        +SimMoverClass* platform
        +SetPower(state)
        +IsOn() BOOL
        +SetDesiredTarget(target)
        +ClearSensorTarget()
        +CurrentTarget() SimObjectType*
    }
    class RadarClass {
        +SetMode(mode)
        +Exec(targetList)
    }
    class RwrClass {
        +Exec(targetList)
    }
    class FireControlComputer {
        +SetMasterMode(mode)
        +Exec(target, targetList)
    }

    FalconEntity <|-- SimBaseClass
    SimBaseClass <|-- SimStaticClass
    SimStaticClass <|-- SimFeatureClass
    SimBaseClass <|-- SimMoverClass
    SimMoverClass <|-- SimVehicleClass
    SimMoverClass <|-- SimWeaponClass
    SimMoverClass <|-- EjectedPilotClass

    SimVehicleClass <|-- AircraftClass
    SimVehicleClass <|-- HelicopterClass
    SimVehicleClass <|-- GroundClass

    SimWeaponClass <|-- MissileClass
    SimWeaponClass <|-- BombClass
    SimWeaponClass <|-- GunClass

    BaseBrain <|-- DigitalBrain
    AircraftClass *-- AirframeClass : flight physics
    SimVehicleClass o-- BaseBrain : AI / control
    SimVehicleClass o-- FireControlComputer : targeting
    SimMoverClass o-- SensorClass : sensors

    DrawableClass <|-- MfdDrawable
    MfdDrawable <|-- SensorClass
    MfdDrawable <|-- FireControlComputer
    SensorClass <|-- RadarClass
    SensorClass <|-- RwrClass
```

---

### 15.4 Rendering, Shaders & OpenXR VR

| Class | Header | Base Class | Responsibility |
| --- | --- | --- | --- |
| `IRenderBackend` | `src/graphics/dxengine/irenderbackend.h` | — | API-neutral window/swap-chain/present surface (`g_pRenderBackend`): `Init`, `Release`, `Resize`, `BeginFrame`, `BindBackBuffer`, `ClearDepth`, `SetViewportRect`, `ResolveMsaaToBackBuffer`, `Present`, `BlitBitmap565`, `SetGScreenSize`, `SceneW`/`SceneH`. |
| `D3D12Backend` | `src/graphics/dxengine/d3d12backend.h` | `IRenderBackend` | Direct3D 12 device, DXGI flip swap chain, per-frame fences, MSAA resolve, and VR view-instancing array target. |
| `VulkanBackend` | `src/graphics/vulkan/vulkanbackend.h` | `IRenderBackend` | Vulkan device/swapchain (SDL3 surface or headless), VMA allocator, `VK_KHR_multiview` (2-view stereo / 4-view quad-views), descriptor-indexing bindless terrain, `VK_EXT_mesh_shader`. |
| `IRenderer` | `src/graphics/dxengine/common/irenderer.h` | — | API-neutral scene pass & state interface: camera/view/proj/world matrices, fog/chroma/alpha/stencil/NVG/IR state, `BeginScreenPass`, `BeginObjectPass`, `BeginTerrainPass`. |
| `D3D12Renderer` | `src/graphics/dxengine/d3d12/d3d12renderer.h` | `IRenderer` | D3D12 implementation of `IRenderer` using DXIL pipelines (`ffemu.hlsl` + `ffterrain.hlsl`). |
| `VulkanRenderer` | `src/graphics/vulkan/vulkanrenderer.h` | `IRenderer` | Vulkan implementation of `IRenderer` using embedded SPIR-V shaders from `ffshaders.manifest`. |
| `D3D12TextureManager` | `src/graphics/dxengine/d3d12/d3d12texturemanager.h` | — | Manages D3D12 GPU textures/SRVs, RTT targets, and optional NVTT 3 offline DDS authoring (`SaveBCnDDS`). |
| `VulkanTextureManager` | `src/graphics/vulkan/vulkantexturemanager.h` | — | Manages Vulkan textures, bindless descriptor arrays, and offscreen RTT targets. |
| `OpenXRBackend` | `src/graphics/dxengine/openxrbackend.h` | — | PIMPL wrapper over OpenXR instance/system/session/swapchains; drives `BeginStereoFrame`/`BeginEye`/`EndEye`/`EndStereoFrame`, menu quad layer (`RunMenuFrame` / `RunVulkanMenuFrame`), D3D12 view-instancing (`ViewInstancingActive()`), and Vulkan `PreInitVulkan()`. |

```mermaid
classDiagram
    class IRenderBackend {
        <<interface>>
        +Init(hWnd, w, h, depth, fs) bool
        +Release()
        +Resize(w, h) bool
        +IsValid() bool
        +BeginFrame(argbClear)
        +BindBackBuffer(clearDepth)
        +ClearDepth()
        +SetViewportRect(x, y, w, h)
        +ResolveMsaaToBackBuffer()
        +Present(vSync)
        +BlitBitmap565(src, w, h)
        +SetGScreenSize(w, h)
        +SceneW() int
        +SceneH() int
    }
    class D3D12Backend {
        -ID3D12Device* m_pDevice
        -ID3D12CommandQueue*
        -IDXGISwapChain3*
        -ID3D12Fence*
        +Init(hWnd, w, h, depth, fs) bool
        +BeginFrame(argbClear)
        +Present(vSync)
    }
    class VulkanBackend {
        +InitHeadless(w, h) bool
        +ReadbackColor(dstRgba)
        +MultiviewSupported() bool
        +BindlessSupported() bool
        +MeshShaderSupported() bool
        +CmdDrawMeshTasks(cmd, groupsX)
        +EnsureSceneTarget(w, h, nViews) bool
        +BeginSceneMultiview(argbClear)
    }

    class IRenderer {
        <<interface>>
        +Init(shaderDir) bool
        +Release()
        +SetViewportSize(w, h)
        +SetView(m4x4)
        +SetProj(m4x4)
        +SetWorld(m4x4)
        +SetFog(argb, start, end)
        +SetStencil(mode, ref)
        +SetHudStencil(mode)
        +BeginScreenPass()
        +BeginObjectPass()
        +BeginTerrainPass()
        +SetNvgMode(on)
        +SetIRGrey(on)
    }
    class D3D12Renderer {
        +Init(shaderDir) bool
        +BeginObjectPass()
        +BeginTerrainPass()
    }
    class VulkanRenderer {
        +Init(shaderDir) bool
        +BeginObjectPass()
        +BeginTerrainPass()
    }
    class D3D12TextureManager {
        +SaveBCnDDS(file, flags, bgra, w, h) bool
        +SyncRenderQueue(queue)
    }
    class VulkanTextureManager {
        +CreateTexture(...)
        +CreateOffscreenRtt(...)
    }
    class OpenXRBackend {
        +PreInitVulkan(instExts, devExts) bool
        +Init(device) bool
        +Shutdown()
        +IsInitialized() bool
        +IsSessionRunning() bool
        +IsQuadViews() bool
        +ViewInstancingActive() bool
        +BeginStereoFrame() int
        +BeginEye(eye, outRtv, outW, outH) bool
        +EndEye(eye)
        +RunMenuFrame(src565, w, h) bool
        +RunVulkanMenuFrame(src565, w, h) bool
    }

    IRenderBackend <|-- D3D12Backend
    IRenderBackend <|-- VulkanBackend
    IRenderer <|-- D3D12Renderer
    IRenderer <|-- VulkanRenderer

    D3D12Renderer --> D3D12Backend : records to
    D3D12Renderer --> D3D12TextureManager : samples
    VulkanRenderer --> VulkanBackend : records to
    VulkanRenderer --> VulkanTextureManager : samples
    OpenXRBackend ..> D3D12Backend : D3D12 swapchain / VI
    OpenXRBackend ..> VulkanBackend : Vulkan multiview
```

---

### 15.5 Orchestration & UI95 Framework

| Class | Header | Base Class | Responsibility |
| --- | --- | --- | --- |
| `SimulationLoopControl` | `src/sim/include/simloop.h` | — | Static master controller for `Stopped`/`StartingSim`/`RunningSim`/`StartingGraphics`/`RunningGraphics` transitions and thread synchronization handles. |
| `SimulationDriver` | `src/sim/include/simdrive.h` | — | Global `SimDriver` orchestrating active sim entities, player vehicle attachment, bubble rebuilds, and ATC updates. |
| `OTWDriverClass` | `src/sim/include/otwdrive.h` | — | Global `OTWDriver` managing `RenderOTW`, `RViewPoint`/`TViewPoint`, `CockpitManager`, `Canvas3D`, padlock/external cameras, and the per-frame 3D render loop. |
| `CockpitManager` | `src/sim/include/cpmanager.h` | — | Manages 2D/3D cockpit panels, instruments, switches, and clickable regions. |
| `C_Handler` | `src/ui95/chandler.h` | — | Top-level UI95 window manager (`WHLIST` of active windows, `CBLIST` callbacks, input dispatch, and composite rendering to `ImageBuffer`). |
| `C_Window` | `src/ui95/cwindow.h` | — | UI95 window container holding layout bounds, flags, scrollbars, and a list of child `C_Base` controls. |
| `C_Base` | `src/ui95/cbase.h` | — | Base class for all UI95 widgets/controls (buttons, lists, text, maps, trees, sliders). |

```mermaid
classDiagram
    class SimulationLoopControl {
        +SimLoopControlMode currentMode
        +HANDLE wait_for_start_graphics
        +HANDLE wait_for_stop_graphics
        +HANDLE wait_for_sim_cleanup
        +HANDLE wait_for_graphics_cleanup
        +int sim_tick
        +StartSim()
        +StopSim()
        +StartGraphics()
        +StopGraphics()
        +Loop()
        +StartLoop()
    }
    class SimulationDriver {
        +SimBaseClass* playerEntity
        +FalconPrivateList* objectList
        +FalconPrivateList* campObjList
        +Startup()
        +Cleanup()
        +Enter()
        +Exit()
        +Cycle()
        +GetPlayerAircraft() AircraftClass*
    }
    class OTWDriverClass {
        +RenderOTW* renderer
        +CockpitManager* pCockpitManager
        +RViewPoint* viewPoint
        +Enter()
        +Exit()
        +Cycle()
        +SetOwnshipPosition(x, y, z)
        +SplashScreenUpdate(phase)
    }
    class CockpitManager {
        +Exec()
        +DisplayBlit()
        +DisplayDraw()
        +HandleEvent(event)
    }
    class C_Handler {
        +WHLIST* Root_
        +CBLIST* UserRoot_
        +HANDLE OutputThread_, ControlThread_, TimerThread_
        +StartOutputThread()
        +StartControlThread(sleeptime)
        +StartTimerThread(interval)
        +DoOutputLoop()
        +Update()
        +CopyToPrimary()
        +ProcessUserCallbacks()
    }
    class C_Window {
        +long x_, y_, w_, h_
        +long Flags_
        +C_Base* Controls_
        +AddControl(ctrl)
        +RefreshWindow()
    }
    class C_Base {
        +long ID_
        +long Type_
        +long x_, y_, w_, h_
        +Refresh()
        +Draw(surface, clip)
        +Process(ID, HitType)
    }
    class ImageBuffer {
        +Lock() void*
        +Unlock()
        +Copy(src, srcRect, dstRect)
    }
    class IRenderBackend {
        +BlitBitmap565(src, w, h)
        +Present(vSync)
    }

    SimulationLoopControl --> SimulationDriver : drives sim thread
    SimulationLoopControl --> OTWDriverClass : drives graphics thread
    OTWDriverClass *-- CockpitManager : cockpit UI
    OTWDriverClass --> IRenderBackend : presents 3D frame
    C_Handler o-- C_Window : manages
    C_Window o-- C_Base : contains
    C_Handler --> ImageBuffer : composites UI
    ImageBuffer --> IRenderBackend : BlitBitmap565
```

---

## 16. Key Runtime Sequence Diagrams

### 16.1 Per-Frame 3D Flight & Render Loop

```mermaid
sequenceDiagram
    participant Timer as TimerThread
    participant Loop as SimLoop (SimulationLoopControl)
    participant Input as SimInput / HOTAS / VR
    participant Sim as SimDriver
    participant AC as AircraftClass / AirframeClass
    participant OTW as OTWDriver
    participant GPU as IRenderer / IRenderBackend

    Timer->>Timer: Advance vuxRealTime & vuxGameTime
    Loop->>Input: InputCycle()
    Loop->>Loop: RebuildBubble(forced)
    Loop->>Sim: FalconEntity::DoSimDirtyData(vuxRealTime)
    Loop->>Sim: CampEnterCriticalSection() -> SimDriver.Cycle()
    Sim->>AC: Exec() -> af->Exec()
    AC->>AC: Minor-frame loop (6-DOF) or SimpleModel()
    Loop->>Sim: CampLeaveCriticalSection()
    Loop->>OTW: OTWDriver.Cycle()
    OTW->>GPU: BeginFrame() / BeginObjectPass() / BeginTerrainPass()
    OTW->>GPU: Cockpit, MFD RTTs, HUD (with stencil)
    OTW->>GPU: ResolveMsaaToBackBuffer() & Present()
```

### 16.2 AI / Enemy Flight Model Switching

```mermaid
sequenceDiagram
    participant Sim as SimDriver
    participant AC as AircraftClass
    participant Brain as DigitalBrain
    participant AF as AirframeClass

    Sim->>AC: Exec()
    AC->>Brain: Exec()
    Brain->>Brain: SelectFlightModel()
    alt On ground OR non-combat (Waypoint / Loiter / Takeoff / Landing)
        Brain->>AF: SetSimpleMode(SIMPLE_MODE_AF)
        AC->>AF: Exec()
        AF->>AF: SimpleModel() (once per major frame)
    else Combat / threatPtr != NULL / ejected / dying / RTB
        Brain->>AF: SetSimpleMode(SIMPLE_MODE_OFF)
        opt Transitioning from SIMPLE_MODE_AF
            AF->>AF: Reinit()
        end
        AC->>AF: Exec()
        AF->>AF: SimLibMinorPerMajor loop -> FCS + Aero + EOM
    end
```

### 16.3 Weapon Launch & Damage Replication

```mermaid
sequenceDiagram
    participant Ctrl as Player (FCC) / DigitalBrain / GroundClass
    participant SMS as SMSClass / SMSBaseClass
    participant Weap as MissileClass / BombClass / GunClass
    participant Net as VU2 / Comms
    participant Target as Target Entity (Local or Remote)

    Ctrl->>SMS: Select weapon & check MasterArm / release cue
    Ctrl->>Weap: Launch() / Start() / FireShell()
    Ctrl->>Net: SendFireMessage(...) (throttled for guns via FiremsgsendTime)
    loop Each simulation tick
        Weap->>Weap: Exec() (seeker, guidance, aero, EOM / ballistic tracer)
        opt GroundClass weapons
            Ctrl->>Weap: WeaponKeepAlive()
        end
    end
    Weap->>Target: Impact / proximity fuse check
    Weap->>Net: Send FalconDamageMessage
    Net->>Target: ApplyDamage(damageMessage)
    opt pctStrength <= 0
        Target->>Net: Send FalconDeathMessage
    end
```

### 16.4 Campaign Tick & Bubble Deaggregation

```mermaid
sequenceDiagram
    participant Camp as CampaignThread
    participant Sync as ThreadManager Events
    participant Sim as SimLoop Thread
    participant VU as VuDatabase
    participant Obj as ObjectiveClass / UnitClass
    participant SimEnt as SimBaseClass (3D)

    Camp->>VU: vuThread->Update(20)
    Camp->>Camp: SendRequestedData() & DoCampaignDirtyData()
    Camp->>Camp: DoCompressionLoop() & Advance CurrentTime
    Camp->>Camp: DoCampaignLoop() / UpdateRealUnits(deltatime)
    Camp->>Sync: campaign_signal_sim()
    Sync-->>Sim: Wake / proceed
    Sim->>Sim: RebuildBubble(forced)
    alt Entity entered player bubble
        Sim->>Obj: Deaggregate(session)
        Obj->>SimEnt: Spawn 3D entities (Aircraft / Ground / Feature)
        Obj->>Obj: Link components list
    else Entity left player bubble
        Sim->>Obj: Reaggregate(session)
        Obj->>SimEnt: Sleep() & remove from sim lists
    end
    Sim->>Sync: sim_signal_campaign()
```

### 16.5 Sensor Detection & MFD / HUD Rendering

```mermaid
sequenceDiagram
    participant Mover as SimMoverClass
    participant Sensor as RadarDoppler / Rwr / Irst / Visual
    participant FCC as FireControlComputer
    participant MFD as MFDClass / MfdDrawable
    participant RTT as Offscreen RTT (ImageBuffer)
    participant OTW as OTWDriver / IRenderer

    Mover->>Sensor: Exec(targetList)
    Sensor->>Sensor: Detect / track / update lockedTarget
    Sensor->>FCC: Provide target & cueing data
    OTW->>RTT: Bind MFD atlas RTT target
    MFD->>Sensor: Display(display) (B-scope / GM / RWR)
    MFD->>FCC: Display(display) (HSD / attack symbology)
    RTT-->>OTW: Restore gScreenSize via SceneW()/SceneH()
    OTW->>OTW: SetHudStencil() & HudClass::Display()
    OTW->>OTW: Composite cockpit & displays onto scene
```

### 16.6 OpenXR VR Stereo Frame Loop (Turbo Mode)

```mermaid
sequenceDiagram
    participant App as OTWDriver / SimLoop
    participant XR as OpenXRBackend
    participant Wait as xrWaitThread
    participant Runtime as OpenXR Runtime
    participant GPU as D3D12Backend / VulkanBackend

    App->>XR: BeginStereoFrame()
    XR->>Wait: XrWaitGated() (consume pre-waited frame state)
    Wait-->>XR: XrFrameState
    XR->>Runtime: xrBeginFrame()
    XR->>Wait: XrRequestPreWait() (overlap wait N+1 with frame N)
    Wait->>Runtime: xrWaitFrame(N+1)
    alt Single-pass (D3D12 View Instancing / Vulkan Multiview)
        App->>GPU: Draw world once into N-slice array swapchain
    else Per-eye loop
        loop Each eye (2 stereo or 4 quad-views)
            App->>XR: BeginEye(eye, outRtv, w, h)
            App->>GPU: Render scene with per-eye view/proj matrices
            App->>XR: EndEye(eye)
        end
    end
    App->>XR: EndStereoFrame()
    XR->>Runtime: xrEndFrame(projection layer)
```
