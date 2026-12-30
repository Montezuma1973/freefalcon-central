# Memory Safety & Modern C++ Modernization Plan

Branch: **`fix/memory-safety`** (branched from `develop` at `41dc2938`).

Rolling checklist for diagnosing the memory-free crash and incrementally adopting modern C++ memory-safety practices across FreeFalcon (`FFViper.exe`). Check items off (`- [x]`) as they are completed and verified.

---

## Phase 0 — Reproduce & Pinpoint the Current Memory-Free Crash

- [x] **0.1 Capture crash details:** `0xC0000005: Access violation reading location 0x000000007A2B3804` in `ObjectLOD::Free()` (`src/graphics/bsplib/objectlod.cpp:409`) on `TheVbManager.ReleaseModel(((DxDbHeader*)root)->Id);`.
- [x] **0.2 Root-cause analysis:**
  - `offsetof(DxDbHeader, Id) == 4` (`0x...800 + 4 = 0x...804`): `ObjectLOD::Free()` dereferenced `root` solely to read `Id`, but `root` was already a dangling/freed pointer (e.g., freed earlier by `CDXVbManager::Release()` in `CloseACMI()` without calling `ObjectLOD::ReleaseLodList()`, or via a concurrent/duplicate release in the unsynchronized `CacheLoad`/`CacheRelease` ring buffers).
  - `F4IsBadReadPtr()` (`src/tools/isbad/isbad.cpp`) only checks debug fill sentinels (`0xDDDDDDDD`, etc.) and does not validate mapped pages, so it let the stale `root` through.
- [x] **0.3 Fix the root-cause crash:**
  - Cached `DWORD dxModelId` and `bool hasDxModelId` directly on `ObjectLOD` (`src/graphics/include/objectlod.h`, set in `ObjectLOD::Load()`) so `ObjectLOD::Free()` calls `TheVbManager.ReleaseModel(dxModelId)` without ever dereferencing `root`.
  - Synchronized `CacheLoad`/`CacheRelease` ring-buffer operations in `Fetch()`, `Unload()`, `CleanupTable()`, and `UpdateLods()` with an always-initialized `std::mutex` (`s_objectLodQueueMtx`, avoiding `cs_ObjectLOD` init-order crashes when `Loader::MainLoop()` runs before `SetupTable()`) outside disk I/O / `Sleep(20)`, guarded `UpdateLods()` for null tables, and freed `TexBank` in `CleanupTable()`.
  - Added `ObjectLOD::ReleaseLodList()` before `TheVbManager.Release()` in `CloseACMI()` (`src/acmi/src/acmiui.cpp`) and `ID >= MAX_MANAGED_MODELS` bounds checks in `CDXVbManager::SetupModel()` / `ReleaseModel()`.

---

## Phase 1 — Align C++ Standard Across Platforms

Currently Linux (`src/CMakeLists.txt`, `src/platform/ffplatform/CMakeLists.txt`) compiles with **C++17**, while all Windows `.vcxproj` files omit `<LanguageStandard>` and default to **C++14**.

- [x] **1.1 Enable C++17 (`stdcpp17`) in Windows `.vcxproj` files** (added root `Directory.Build.props`, auto-imported by all 66 projects).
- [x] **1.2 Fix any new C++17 compiler errors** across the solution (`src/sim/include/cpmirror.h` + `cpmirror.cpp`: migrated `std::auto_ptr` to `std::unique_ptr` with out-of-line destructor; `Debug|x64` links cleanly with 0 errors).
- [x] **1.3 Verify full `FFViper.exe` build** (`Debug|x64` and `Release|x64` both build and link cleanly with 0 errors under `/std:c++17`; deployed to `C:\FreeFalcon6\FFViper.exe`).

---

## Phase 2 — Audit & Fix Allocator Mismatches / Leaks

> Note: `USE_SH_POOLS` is **not** defined in any `.vcxproj` file (0 matches), so pooled `operator new`/`delete` overrides are currently inactive on Windows.

- [x] **2.1 Fix `wClass` leak in `src/falclib/entity.cpp`:** Migrated `RDRackNode` (`swd`, `wId`, `wClass`) and `RDLoadOrderNode::loadOrder` to `std::vector<int>` (eliminates the `wClass` leak and repeated-tag leaks, removes all 4 manual `malloc`/`free` pairs), and fixed `delete vhc;` → `delete[] vhc;` at line 1621.
- [x] **2.2 Audit & fix `malloc`/`calloc`/`realloc`/`free` vs. `new`/`delete`/`delete[]` mismatches** across `src/` (fixed **100 verified mismatches** across 42 files, including two guaranteed MSVC x64 heap-free crashes on `new O_Output[]` freed with scalar `delete` in `src/ui95/ccustom.cpp:84` and `src/ui95_ext/chistory.cpp:48`, plus `new` freed with `delete[]` in `src/utils/bitio.cpp:68,74` and `new[]` freed with `free()` in `src/tools/tactool/tactool.cpp:196`):
  - [x] `src/falclib/` (`entity.cpp`)
  - [x] `src/campaign/` (`name.cpp`, `objectiv.cpp`, `division.cpp`, `flight.cpp`, `cmpclass.cpp` including `bufhead`, plus `camptool` copies)
  - [x] `src/sim/` (`readin.cpp`, `cphsi.cpp`, `cptext.cpp`, `sijoy.cpp`, `cpmirror.h/cpp`)
  - [x] `src/graphics/` (`tlevel.cpp`, `fartex.cpp`)
  - [x] `src/ui/` and `src/ui95/` (`ui_main.cpp`, `campaign.cpp`, `general.cpp`, `uihash.cpp`, `tac_class.cpp`, `tacref.cpp`, `ccustom.cpp`, `cfill.cpp`, `cfontres.cpp`, `cparser.cpp`, `cresmgr.cpp`, `cresmgr.h`, `cstringrc.cpp`, `imagersc.cpp`, `ooutput.cpp`, `chistory.cpp`)
  - [x] `src/falcsnd/` (`voicemapper.cpp`)
  - [x] `src/comms/` and `src/vu2/` (`vuevent.cpp`, plus `acmihash.cpp`, `acmitape.cpp`, `bitio.cpp`, `tools/`)
- [x] **2.3 Audit `MemPoolFree` / `omni.h` (`MemFree(p)` → `free(p)`) call sites** — verified all `MemFree()` calls live in pure C files (`resmgr.c`, `inflate.c`, `unzip.c`, `lists.c`) paired with `MemMalloc` (`malloc`).
- [x] **2.4 Check `src/falclib/mddriver.cpp:665`** — verified all callers (`MD5File`, `MD5Data`) pass a stack buffer `buf`; `malloc(33)` fallback is standard BSD MD5 API and never called with `NULL` in-tree.

---

## Phase 3 — RAII Wrappers for Legacy OS & Engine Resources

Add lightweight header-only RAII helpers in `src/falclib/include/f4raii.h` (C++17, zero overhead) to eliminate leak-on-early-return and lock/unlock imbalance bugs:

- [x] **3.1 Critical-section & scope guards:** Added `F4ScopedCriticalSection` and generic `F4ScopeExit` in `src/falclib/include/f4raii.h`.
- [x] **3.2 Handle, registry & file guards:** Added `F4ScopedFile`, `F4ScopedHandle`, and `F4ScopedRegKey` in `src/falclib/include/f4raii.h`.
- [x] **3.3 Adopt RAII in high-risk paths first:** Adopted `F4ScopedRegKey` in `src/falclib/f4find.cpp` and `F4ScopedCriticalSection` in `src/graphics/utils/loader.cpp`.

---

## Phase 4 — Smart Pointer Ownership Cleanup (Non-VU2 Objects)

> **Invariant — Do NOT wrap `VuEntity` / `FalconEntity` subclasses in `std::unique_ptr` or `std::shared_ptr`.**
> VU2 manages their lifetime via intrusive refcounting (`VuReferenceEntity` / `VuDeReferenceEntity`) and **`VuBin<T>`**. Wrapping them in standard smart pointers causes double-frees.

- [x] **4.1 Audit raw `VuEntity*` / `FalconEntity*` ownership:** Audited `src/campaign/` and `src/sim/` for raw `delete` on `VuEntity` subclasses (0 violations found).
- [x] **4.2 Convert single-owner heap pointers to `std::unique_ptr` / `std::vector`** in touched non-VU2 modules:
  - [x] `CPMirror` (`src/sim/include/cpmirror.h`, `cpmirror.cpp`): `std::auto_ptr` → `std::unique_ptr` with complete out-of-line destructor.
  - [x] `RDRackNode` / `RDLoadOrderNode` (`src/falclib/entity.cpp`): raw `malloc`/`free` arrays → `std::vector<int>`.
  - [ ] Further incremental conversions (`CockpitManager*`, UI95 internal lists/buffers) as modules are touched.
- [ ] **4.3 Replace remaining manual `malloc`/`free` temporary buffers** with `std::vector<uint8_t>` / `std::vector<T>` incrementally.

---

## Phase 5 — Thread-Safety & Shutdown Lifetime Audit

- [x] **5.1 Fix shutdown deadlocks and unsafe joins:**
  - `src/graphics/utils/loader.cpp` (`Loader::Cleanup`): Fixed AB-BA deadlock where `Cleanup()` held `cs_loaderQ` while spinning on `while (!stopped);` while `MainLoop()` needed `cs_loaderQ` before setting `stopped = TRUE`. Now releases `cs_loaderQ` via `F4ScopedCriticalSection`, signals `WakeEventHandle`, and joins via `WaitForSingleObject(threadHandle, INFINITE)`.
  - `src/ui95/chandler.cpp` (`EndOutputThread`, `EndControlThread`, `EndTimerThread`): Replaced flag-only spinloops with `WaitForSingleObject(..., INFINITE)` before `CloseHandle`.
- [x] **5.2 Audit `OpenXRBackend::xrWaitThread` and `VoiceManager` thread cleanup:**
  - Verified `OpenXRBackend::xrWaitThread` cleanly joins on `xrWaitExit` + `xrWaitCv`.
  - Fixed use-after-free / double-free in `src/falcsnd/voicemanager.cpp` (`CallVoiceThread` / `VMCleanup`): kept `hThread` handle open, joined `hThread` in `VMCleanup()` **before** deleting `falconVoices`/`lhspPtr`/destroying `vmCriticalSection`, nulled `lhspPtr` after delete, and closed `VMWakeEventHandle`.
- [x] **5.3 Replace raw shutdown flags with atomic operations:** Migrated `timerRunning` in `src/falclib/timerthread.cpp` to `std::atomic<bool>` and synchronized `killThread` in `src/falcsnd/voicemanager.cpp` via `InterlockedExchange`.

---

## Phase 6 — Verification

- [x] **6.1 Build verification:**
  - [x] `Release|x64` full solution build & link (`Falcon4___x64_Release\FFViper.exe`) — **0 errors**.
  - [x] `Debug|x64` full solution build & link (`Falcon4___x64_Debug\FFViper.exe`) — **0 errors**, deployed to `C:\FreeFalcon6\FFViper.exe`.
- [ ] **6.2 Runtime smoke test:** Launch `FFViper.exe` against `C:\FreeFalcon6`, enter UI, enter 3D flight, exit 3D, switch theater, and exit cleanly with no crash or heap corruption.
- [ ] **6.3 Update `ARCHITECTURE.md` / `WIP-NOTES.md`** if any invariants or build requirements change.
