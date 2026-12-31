# FreeFalcon

A campaign based, multiplayer, open source flight simulator.

## About FreeFalcon

FreeFalcon was once a project to mod the original Microprose Falcon 4.0
Combat Simulator. Most of the development was done from a small group of
people dedicated to the scene. Now we're going open source, and anybody can
contribute.

## Documentation & Manuals

- [Falcon 4.0 - Original Manual.pdf](Falcon%204.0%20-%20Original%20Manual.pdf) — Original Falcon 4.0 pilot and reference manual.
- [ARCHITECTURE.md](ARCHITECTURE.md) — Engine architecture, subsystems, and runtime diagrams.

## Build Instructions

This is a summary of the requirements and steps to build and run FreeFalcon
(`FFViper.exe`) on Windows. For additional background, see
[our documentation](https://github.com/FreeFalcon/docs).

### Prerequisites

- **Visual Studio 2026 Community Edition** (MSVC `v145` C++ toolset + Windows 10/11 SDK).
- **LunarG Vulkan SDK** (`winget install KhronosGroup.VulkanSDK`). Ensure the
  `VULKAN_SDK` environment variable points to the installed SDK (restart Visual
  Studio after installing so it picks up the new variable).
- **NuGet packages** (in `packages\`):
  - `Microsoft.Direct3D.DXC` (`1.9.2602.24`) — restored via NuGet.
  - `OpenXR.Loader` (`1.1.61`) — not published on nuget.org; download
    `OpenXR.Loader.1.1.61.nupkg` from the
    [Khronos OpenXR-SDK-Source `release-1.1.61`](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/tag/release-1.1.61)
    GitHub release and extract it into `packages\OpenXR.Loader.1.1.61\`.
- **NVIDIA Texture Tools 3.2.5 (Optional):** Only needed for offline DDS
  authoring (`SaveBCnDDS`). If not installed, the build automatically falls back
  to the no-op stub and skips linking `nvtt30205.lib`.
- **WiX Toolset (Optional):** Only needed if you want to load and build the
  Installer project. Without it, the core solution still builds normally.

### Compiling

1. Open `FreeFalcon.sln` in Visual Studio 2026.
2. Select **`Debug | x64`** (or **`Release | x64`**) and build the solution or
   the `Falcon4` project.
   - Or from the command line:
     ```powershell
     msbuild FreeFalcon.sln -p:Configuration=Debug -p:Platform=x64 -m -v:minimal
     ```
3. The output executable (`FFViper.exe`) and runtime DLLs (`dxcompiler.dll`,
   `dxil.dll`, `OpenAL32.dll`, `openxr_loader.dll`) are placed in
   `Falcon4___x64_Debug\` (or `Falcon4___x64_Release\`).

### Setting Up Game Data & Running

FreeFalcon requires **FreeFalcon 6.0** game assets (not stock Steam Falcon 4.0
or Falcon BMS):

1. Download the FreeFalcon 6.0 archive
   ([`FF6d.7z`](https://github.com/Montezuma1973/freefalcon-central/releases/download/assets-ff6d/FF6d.7z)
   from the
   [`assets-ff6d` release](https://github.com/Montezuma1973/freefalcon-central/releases/tag/assets-ff6d),
   which contains `FreeFalcon6.0_Installer.exe` and `Source.FF5`) and extract
   `Source.FF5` (a 7-Zip archive) to a game directory such as `C:\FreeFalcon6`.
2. Copy the contents of `src\installer\res\` into your FreeFalcon directory
   (adds updated UI, textures, and setup files).
3. Create a `freefalcon.ini` file in your FreeFalcon directory (no Windows
   Registry edits or admin rights required):
   ```ini
   [FreeFalcon]
   baseDir=C:\FreeFalcon6
   theaterDir=C:\FreeFalcon6\terrdata\korea
   objectDir=C:\FreeFalcon6\terrdata\objects
   misctexDir=C:\FreeFalcon6\terrdata\misctex
   movieDir=C:\FreeFalcon6
   curTheater=Korea
   ```
4. **To run directly:** Copy `FFViper.exe` and the runtime DLLs
   (`dxcompiler.dll`, `dxil.dll`, `OpenAL32.dll`, `openxr_loader.dll`) from
   `Falcon4___x64_Debug\` into `C:\FreeFalcon6` and launch `FFViper.exe`.
5. **To debug in Visual Studio:** Set `Falcon4` as the startup project, open
   **Properties → Debugging → Working Directory**, set it to `C:\FreeFalcon6`,
   and press **F5**.

### Recent Build & Portability Changes

- **Portable Windows SDK / MSVC toolset targeting:** Updated all `.vcxproj`
  files from pinned `WindowsTargetPlatformVersion` `10.0.28000.0` and
  `VCToolsVersion` `14.51.36231` to `10.0` (latest installed Windows SDK) and
  the installed `v145` MSVC toolset.
- **Optional NVTT 3 dependency:** Guarded `<nvtt/nvtt.h>` with `__has_include`
  in `src/graphics/dxengine/d3d12/d3d12texturemanager.cpp` and made
  `nvtt30205.lib` conditional in `Falcon4.vcxproj` via `Exists(...)`.
- **File-backed configuration (`freefalcon.ini`):** Updated
  `F4GetRegistryString`, added `F4SetRegistryString` and `F4GetRegistryDword`
  in `src/falclib/f4find.cpp`, and migrated startup (`winmain.cpp`), theater
  selection (`theaterdef.cpp`), and pilot logbook (`logbook.cpp`) to read/write
  `freefalcon.ini` (in the working directory or next to `FFViper.exe`), falling
  back to the Windows Registry (`HKLM\SOFTWARE\WOW6432Node\MicroProse\Falcon\4.1`)
  if no `freefalcon.ini` is present.

Also, if you are planning on sending patches, be sure that you set Visual
Studio to use spaces instead of tabs! This setting is located at
Tools -> Options... -> Text Editor -> C/C++ -> Tabs, select "Insert spaces".

## Adding new resources to the game directory

Inside installer folder there's res subfolder that contains new textures, setup pages
and other files needed to run the game correctly. copy contents of that folder into
the game folder.

## Building the Installer

For patch installer build run build_patch.cmd from installer directory. It will 
take exe from game dir and other files from res subfolder inside installer dir.

## Testing, Debug & Cheat Controls

Command-line flags are parsed in `src/ui/src/winmain.cpp`, and runtime knobs live
in `ffviper.cfg` (`src/ui/src/f4config.cpp`).

### Cheats & Gameplay Test Flags

| Flag | Effect |
| --- | --- |
| `-UA` | Unlimited ammo (`gUnlimitedAmmo++`). |
| `-ef` | Toggles **EyeFly** free-camera mode (`eyeFlyEnabled`). |
| `-repair` | Sets `RepairObjective = 1` (repairs campaign objectives). |
| `-armageddon` | Sets `DestroyObjective = 1` (destroys campaign objectives). |
| `-tacedit` | Enables full Tactical Engagement editing (`gTacticalFullEdit = 1`). |
| `-smoke` | Keeps smoke trails (`flag_keep_smoke_trails = TRUE`). |
| `-C` | Clears manual objective flags (`ClearObjManualFlags = 1`). |
| `-g<N>` | Overrides `GraphicSettingMult` (minimum 1). |

### Debug & Assertion Flags

| Flag | Build | Effect |
| --- | --- | --- |
| `-noassert` | `DEBUG` only | Disables `F4SetAsserts` / `ShiSetAsserts`. |
| `-nowarning` | `DEBUG` only | Disables `ShiSetWarnings`. |
| `-hardcrash` | `DEBUG` only | Forces hard crashes on asserts (`F4SetHardCrash` / `ShiSetHardCrash`). |
| `-resetpilots` | `DEBUG` only | Clears pilot info (`gClearPilotInfo = 1`). |
| `-log` | All | Enables frame-rate logging (`log_frame_rate = TRUE`). |
| `-mono` / `-nomono` | All | Enables/disables text-mode monochrome debug output. |
| `-file` / `-event` | All | Toggles sim file/event logging (`SimDriver.doFile` / `doEvent`). |
| `-nocockpitverifier` | All | Skips cockpit verification. |
| `-writesndtbl` / `-writemissiontbl` | All | Dumps sound / mission tables. |

### Display, Audio, Network & Startup Flags

- **Display / Startup:** `-window`, `-nomovie`, `-hires`, `-noloader`, `-norsc` / `-usersc`, `-enumswdev`, `-notnl`.
- **Input / Audio:** `-nosound`, `-nopete`, `-norudder`, `-nosmoothing`, `-numhats <N>`, `-head`, `-lgbk <callsign>`.
- **Network Simulation:** `-latency <ms>`, `-drop <pct>`, `-bandwidth <n>` (`-bw`), `-mtu <n>`, `-ip <addr>`, `-port <n>`, `-session <n>`, `-hostidx <n>`, `-alive <ms>`, `-noUIcomms`, `-time`.

### Runtime `ffviper.cfg` & Debugger Knobs

- **Render / VR:** `UseD3D12`, `UseQuadViews`, `VrViewInstancing`, `g_bXrTurboMode`, `VrControllers`, `VrHandSkeleton`, `VrHandDump`, `VrRayFlipH` / `VrRayFlipV`, `VrDisplayIpd`.
- **Fuel debug global:** `gFuelState` (`src/sim/airframe/airframe.cpp`) refills the player's fuel when set non-zero via debugger/runtime.
- **Campaign / Map:** `LogCampMenu`, `CampFlotLine`, `CampMapFromTerrain`, `SupplyInterdiction`, `CampaignPackageTakeoffLock`.

## Contributing

You can contribute to the project in various ways.

 * If you're a programmer, go ahead, fork us and hack away! If you feel that
   you have something good going, send a pull request and we'll talk about
   getting your code into the main source tree.
 * If you're not a programmer, not to worry! Just let us know if you find any
   bugs or have any suggestions in the issue tracker.

## Legal

FreeFalcon doesn't have the cleanest history regarding its terms of use, but
that all ends here. The code is now licensed under the rather liberal BSD
2-clause license; for the first time in its history, FreeFalcon is truly free.
See the LICENSE.md file for the full text of the license.
