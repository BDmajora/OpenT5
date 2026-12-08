# Software Maintenance, Portability and Correctness Roadmap

## 1. Engineering objectives

Maintain and improve the existing repository through:

The active targets are x86-64 Linux, and Windows/ReactOS through the same Vulkan and OpenGL backends (Direct3D was removed on 2026-12-07).

- ISO C and C++20 compliance.
- Compiler portability across MSVC, GCC and Clang.
- Native 64-bit correctness.
- Elimination of undefined behavior.
- Platform-independent interfaces.
- Modern graphics backend support.
- Resource lifetime and synchronization correctness.
- Automated regression testing.
- Reproducible builds and diagnostics.
- Accurate technical documentation.

Preserve existing architecture, source history and working-tree changes. Respect third-party source and asset licensing.

This maintenance roadmap measures independently testable engineering outcomes. Full application launch is not a completion requirement for component-level maintenance.

## 2. Operating rules

1. Work directly within the existing repository.
2. Do not move, extract or delete components without an engineering requirement and explicit authorization.
3. Preserve existing functionality and Git history.
4. Investigate actual defects before making speculative changes.
5. Write regression tests that reproduce defects before implementing fixes wherever practical.
6. Continue independent maintenance tasks when another component is blocked.
7. Use original synthetic fixtures for standalone tests.
8. Distinguish verified behavior from assumptions.
9. Do not introduce empty implementations or suppress diagnostics merely to obtain passing builds.
10. Keep this roadmap synchronized with verified results.

### Status categories

Every item below carries one of these labels (see section 14):

- **Implemented and verified** - a test or a measurement in this document demonstrates it.
- **Implemented but unverified** - the change is in the tree and compiles; nothing exercises it yet.
- **Partially implemented**
- **Known defect**
- **Not implemented**
- **Externally blocked** - needs an SDK, OS or hardware this environment does not have.
- **Outside the current maintenance scope**

## 3. Current engineering baseline

### Native Linux executable (2026-11-26)

The x86-64 Linux engine compiles and links with Clang through the root CMake target.
`./run.sh linux` produces `build/linux-native/bin/BO1Zombies`. When the sibling
Black Ops data directory is present, the target stages its game archives,
fastfiles, videos and localization metadata in `bin/`. Set `GAME_DIR` for a
different source or configure with `-DBO1_GAME_DATA_DIR=` for a compiler-only build.
The CMake install rule installs the ELF alone. `tools/play_zombies.sh` uses the
staged data by default and saves profiles under the user's XDG data directory.
Launching the ELF directly from another directory resolves its adjacent game data.

The Linux startup banner identifies the native architecture and a missing data
directory produces a diagnostic. Streamed audio expands the 56-byte on-disk
header into the native layout. The renderer calls the RHI directly for device
initialization, pipeline state, resources, draws and presentation. World vertex
stream 2 and glass buffers are managed through the renderer's resource queue
so they have a current GL context. The asset copy was compared with the source
by checksum.

The executable links against Linux system libraries, including SDL3, Vulkan and EGL.
Earlier runtime checks used Mesa software rendering; the evening batch of 2026-11-25
(section 15) repeated them on an NVIDIA RTX 5070, including a windowed client with sound.

### Previous component baseline (2026-11-24)

Measured 2026-11-24 on Linux x86-64 (kernel 7.3), 24 cores, Ubuntu clang 22.1.8, GCC 15.3.0, Python 3.14.8, SDL 3.4.14,
Vulkan headers/loader 1.4.357, GPU NVIDIA GeForce RTX 5070 (Vulkan 1.4.351, OpenGL 3.3) and Mesa llvmpipe (Vulkan 1.4.354).

### 64-bit compilation (`tools/posix_build.py`, front-end only, `-Werror=int-to-pointer-cast`)

| Configuration | Start of batch | End of batch |
| --- | --- | --- |
| clang, Release (`-O1 -DNDEBUG`) | 1223 / 1240 OK, 17 failing, 175 errors | **1241 / 1241 OK** |
| gcc, Release | not measured | **1241 / 1241 OK** |
| clang, Debug (`--config debug`: `-O0 -g`, assertions on) | not measured | **1241 / 1241 OK** (3 Debug-only pointer truncations fixed first) |
| gcc, Debug | not measured | **1241 / 1241 OK** |

The unit count rose by one: `src/physics/phys_generic_avl_map.cpp` (see section 8 of the batch log). The 17 failures were
all pointer-width casts: `fx_load_obj`, `cg_newDraw_mp`, `cl_main_mp`, `brush_edges`, `g_scr_vehicle`, `g_spawn_mp`,
`r_bsp_load_obj`, `r_water_sim`, `rb_postfx`, `ik_import`, `live_counter`, `live_fileshare_search`, `live_meetplayer`,
`live_steam`, `live_win`, `cm_load_obj`, `xanim_load_obj`.

Compiling clean is not correctness. Most 64-bit defects in this code base compile without a diagnostic; sections 7 and 15
describe the three AST audits that find them and their current result (0 findings in all 1241 units, both configurations).

The latest Clang diagnostic run found 963 implicit 64-to-32 bit conversion diagnostics in
241 of 1,255 units, down from 983 diagnostics in 244 units in the same checkout before
the ZIP, filesystem and audio-context changes. The diagnostic count includes repeated
diagnostics from shared headers. See the latest batch for the command and scope.

### Linkage (`python3 tools/posix_build.py --always --link`, then `python3 tools/link_report.py`)

The 2026-11-24 pre-link audit recorded the unresolved symbols below. The native executable now links through CMake.

Before this batch the link could not even start: the response file listed object paths unquoted and the checkout path
contains a space (fixed). With every object built (about 24 s) and the renderer archives from `make -C tests/rhi renderer-libs`:

| Class | Unresolved symbols in the 2026-11-24 audit | Current status |
| --- | --- | --- |
| Win32 API called directly by engine units (files, threads, events, critical sections, time, window, clipboard, ...) | 154 | **Partially implemented**. The Linux client uses the compatibility implementation in `src/platform/posix/`. Some engine callers still depend on Win32 interfaces. |
| Windows-only and optional SDKs (Bink 16, XAudio2/XAPO 13, DirectSound 13) | 42 | **Partially implemented**. POSIX playback uses software XAudio2 and SDL. FFmpeg supplies Bink 1 and whole-clip xWMA decoding on Linux. Some DirectSound functionality remains open. |
| libvpx encoder (`src/libs/libvpx-1.5.0` is not in the unit list) | 8 | **Partially implemented**. The POSIX adapter loads the libvpx runtime when available. |
| CubeMapGen (`src/CubeMapGenLib`, editor only, excluded by `posix_build.py`) | 7 | **Outside the current maintenance scope** |
| Portable renderer (`rhi::`, then with the D3D9 front) | 0 (9 before the archives were supplied) | **Implemented and verified** |
| Declaration/definition mismatches (a name defined with other parameter types) | 0 (4 fixed) | **Implemented and verified** (`link_report.py --check`) |
| Anything else | 0 | - |

Link ABI defects fixed in this batch: `find_gjkcc_info` and `create_gjkcc_info` (`unsigned int` in the header,
`uintptr_t` in the definition), `render_xmodel_chull` and `render_brushmodel_chull` (`unsigned int key` truncating an entity
address), `generic_avl_map_add` / `generic_avl_map_destroy` (declared, never defined), and the vtables of
`bdDownloadInterceptor` and `broad_phase_terrain_query_callback` (interface bases with an undefined key function).

### Regression and test baseline

Commands run from the repository root. `make -C tests check` runs every suite that needs no window; `make -C tests check-gpu`
runs the window and SDL GPU suites; `make -C tests check-audit` adds the project-wide audits.

| Suite | Command | Result 2026-11-24 |
| --- | --- | --- |
| RHI null / Vulkan / OpenGL, headless (includes the vertex-format colour matrix) | `make -C tests/rhi check` | PASS (NVIDIA RTX 5070); the matrix FAILED on Vulkan before the format-map fix |
| RHI on the software Vulkan driver | `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json make -C tests/rhi check check-sdl` | PASS (llvmpipe) |
| RHI windows (SDL3) | `make -C tests/rhi check-sdl` | PASS |
| RHI graphics menu and fallback | `make -C tests/rhi check-menu` | PASS |
| RHI via SDL GPU, headless | `make -C tests/rhi SDL_GPU=1 check` | PASS |
| RHI via SDL GPU, real Wayland surface | `make -C tests/rhi SDL_GPU=1 SDL_TEST_DRIVER=wayland check-sdl check-menu check-sdl-gpu` | PASS |
| RHI via SDL GPU on an offscreen surface | `make -C tests/rhi SDL_GPU=1 check-sdl` (offscreen driver) | FAIL "This surface does not support presenting": NVIDIA has no `VK_EXT_headless_surface`; a driver limitation, not a defect (use `SDL_TEST_DRIVER=wayland`) |
| Zone stream loader | `make -C tests/zone check` | PASS |
| PCM playback and capture | `make -C tests/snd_out check` (SDL dummy audio driver) | PASS |
| Bit-field numbering, zlib stream setup, Huffman tables, asset entry pool index | `make -C tests/layout check` | PASS (clang; gcc ASan+UBSan) |
| Generic AVL map | `make -C tests/physics check` | PASS (clang; gcc ASan+UBSan) |
| All of the above under gcc ASan+UBSan | `make -C tests check-san` | PASS (RHI with `detect_leaks=0`, see section 12) |
| Audio under gcc ThreadSanitizer | `make -C tests check-tsan` | PASS |
| RHI window suites under the Khronos validation layer plus synchronization validation | `make -C tests/rhi VALIDATION_LAYER_LIB=<steamrt64>/libVkLayer_khronos_validation.so check-validation` | PASS, 26 suites, 0 validation messages (NVIDIA, offscreen); the SDL GPU build on Wayland, run by hand with the same environment, also 0 messages (27 suites) |
| Audit detectors on synthetic fixtures | `python3 tests/audit/run_audit_tests.py` | PASS |
| Audits over every translation unit, Release and Debug | `python3 tests/audit/run_audit_tests.py --project` | PASS (3 audits x 2 configurations, 0 findings) |

### Rendering infrastructure

The standalone RHI builds as a native 64-bit library.

Current architecture:

- Vulkan is the default backend.
- OpenGL provides an alternative backend.
- SDL3 supplies portable window management.
- Null rendering supports dependency-free testing.
- Direct3D 10/11/12: **Outside the current maintenance scope** (removed 2026-12-07 by the owner's decision: Windows and ReactOS run Vulkan or OpenGL). SDL GPU remains for Metal.

Fixes reported in earlier batches (verified again by the runs above):

- Vulkan adapter and presentation queue selection.
- Device creation failure cleanup.
- Swapchain recreation.
- OpenGL framebuffer cache invalidation.
- Resources destroyed while GPU operations remain in flight.
- Presentation synchronization.
- Window lifetime management.

### Outstanding graphics defects

- SDL GPU packed vertex color mismatch on NVIDIA: **not reproduced**; now covered by a regression test. The earlier check in
  `r_device_test` (`CheckPackedVertexInputs`) already passed for `UByte4N_BGRA` and `UByte4`. This batch added `CheckPackedColorMatrix`
  (`tests/rhi/r_device_test.cpp`): eight vertex formats (`UByte4N_BGRA` D3DCOLOR, `UByte4N`, `UByte4`, `Short4`, `Short4N`, `UShort4N`,
  `UDec3`, `Float4`) times three colours with a different byte in every channel, alpha included, rendered into an A8R8G8B8 target on every
  backend with the same translated shaders. It passes on SDL GPU (NVIDIA, Wayland), OpenGL, native Vulkan (NVIDIA and llvmpipe).
  **Implemented and verified** for these formats; `Half2/4`, `Short2*`, `UShort2N`, `Dec3N` are not in the matrix.
- Native Vulkan vertex formats: **Implemented and verified** (a defect found and fixed this batch; the matrix above reproduced it before the fix). The Vulkan backend mapped
  D3D9 `UBYTE4`, `SHORT2`, `SHORT4` and `UDEC3` (integers that D3D9 hands to the shader as floats) to the `UINT/SINT` attribute formats while
  the translated shaders declare float inputs, so the shader read reinterpreted bits (the test read back 0x00000000 for `UByte4` instead of
  the colour). The engine's skinned-mesh blend indices use `UBYTE4`. They now map to `R8G8B8A8_USCALED`, `R16G16_SSCALED`,
  `R16G16B16A16_SSCALED` and `A2B10G10R10_USCALED_PACK32` (all mandatory vertex-buffer formats); OpenGL already converted them to floats.
- SPIR-V target environment: **Implemented and verified** on NVIDIA and llvmpipe. SDL GPU shaders compile for Vulkan 1.0 / SPIR-V
  1.0 (`SpirvTarget::Vulkan10`, "SDL creates a Vulkan 1.0 instance"), the Vulkan backend for Vulkan 1.1 / SPIR-V 1.3; both targets
  are part of the shader cache key and `shader_cache_test` passes. Not run on AMD, Intel or Apple drivers.
- Direct3D 11 and Direct3D 12: removed (2026-12-07); see section 15.
- Platform-specific minimized-window behavior: **Not verified** beyond the Linux Wayland/X11 and offscreen cases.
- Remaining resource lifetime and synchronization edge cases: **Partially implemented**; see section 8.

## 4. Phase 0 - Regression infrastructure

- [x] Establish reproducible compiler and test baselines (section 3; commands recorded).
- [x] Add portable test runners (`make -C tests check`, `check-gpu`, `check-audit` and `check-san`). The root CTest fast suite passes 37/37.
- [x] Record deterministic results for independently testable algorithms (Huffman round trip, zlib round trip, AVL map against `std::map`, bit-field numbering, zone stream).
- [x] Add synthetic serialization fixtures (zone stream image, Huffman bit stream, zlib stream; audit fixtures in `tests/audit/fixtures/`).
- [x] Add malformed-input and boundary-condition tests (zone stream, loose physics presets, PCM queues, and RHI readback and allocation tests).
- [x] Establish compiler diagnostic baselines (section 3).
- [x] Add sanitizer configurations: gcc AddressSanitizer + UndefinedBehaviorSanitizer for the layout, physics, zone stream, audio and RHI suites (`make -C tests check-san`, about 40 s once built), gcc ThreadSanitizer for the audio suite (`make -C tests check-tsan`), and the Vulkan validation layers for the RHI window suites (`make -C tests check-validation VALIDATION_LAYER_LIB=...`). clang's sanitizer runtimes are not installed here.
- [x] Verify Debug and Release builds independently (`posix_build.py --config debug|release`, both compilers).
- [x] Record compiler, SDK and dependency versions (section 3).

Completion criteria: reproducible component tests with meaningful failure diagnostics. Met for the suites listed above.

## 5. Phase 1 - Compiler portability

Maintain standard C and C++20 compatibility.

- [ ] Centralize compiler-specific attributes and calling conventions (`src/platform/pcompat.h` defines the bridge; `__cdecl`, `__declspec` and Hex-Rays types remain throughout the source).
- [ ] Replace inappropriate compiler extensions with standard equivalents. `centity_s` now holds an anonymous struct of bit fields inside a union (a compiler extension in standard C++, accepted by clang, gcc and MSVC).
- [ ] Use fixed-width integer types where representation matters.
- [ ] Replace nonportable alignment attributes with `alignas`.
- [x] Centralize debug-break functionality. POSIX uses the compiler or architecture-specific bridge in `pcompat.h`. The `DebugBreak` regression verifies delivery of `SIGTRAP` on Linux.
- [ ] Resolve two-phase lookup issues.
- [ ] Resolve invalid implicit conversions.
- [ ] Correct const qualification.
- [ ] Audit signed arithmetic and overflow (component UBSan coverage exists. The full engine runs on Linux and has no complete sanitizer pass).
- [ ] Audit strict-aliasing violations (the build uses `-fno-strict-aliasing`; the sources still alias freely).
- [ ] Enable appropriate compiler warnings. The scan runs `-Wno-everything` plus individual error classes. See the batch log for the latest `-Werror=shorten-64-to-32` result.
- [ ] Validate MSVC, GCC and Clang configurations independently. Clang and GCC build the Linux engine. MSVC is **Externally blocked** here, and the root Windows target still builds 32-bit `/machine:x86`.

Completion criteria: supported components compile consistently across available compilers. Met for clang and gcc.

## 6. Phase 2 - Platform abstraction

Maintain narrow platform-independent interfaces.

Architecture:

- `src/platform/`: filesystem, threading, synchronization, memory, timing and sockets.
- `src/gfx_rhi/`: graphics devices and GPU resources.
- `src/snd_out/`: PCM playback and capture.
- `src/input/`: input events and controller management.
- `src/online/`: optional service interfaces.

The Linux executable uses the POSIX Win32 compatibility layer for file, memory,
threading and timing services. The layer has standalone regression tests. SDL
supplies the window, PCM and controller interfaces. Migration of engine callers
to narrower interfaces is **Partially implemented**.

### Filesystem

- [ ] UTF-8 path handling. The POSIX bridge test writes and enumerates a UTF-8
  filename and reopens it through the wide-character API. Engine-level path
  handling outside that bridge still needs an audit.
- [ ] Portable path normalization.
- [ ] Case-sensitive filesystem compatibility. The POSIX bridge resolves mixed ASCII case on case-sensitive filesystems. It invalidates cached directory spellings when a relative directory path resolves to a different inode. The regression covers mixed-case directory and file names and a working-directory change.
- [x] File enumeration and metadata for Linux asset lookup. File lists use
  native pointer widths and enough hunk space for the native pointer table.
  Archive and loose-file queries passed in the engine. Fixtures cover long
  names, mixed-case matching and directory read failures.
- [ ] Correct file offset widths. The POSIX Win32 bridge is tested on a sparse
  file above 4 GiB. A rejected 32-bit seek preserves the position, and positioned I/O checks the range before converting it to a signed host offset. The engine's signed-length interface rejects larger files
  before narrowing and preserves the stream position. Callers that need large
  files still require a wider interface.
- [ ] Error handling and resource cleanup. Copying a file onto its case-folded name or a hard link preserves the original contents. A failed `ReadFileEx` submission leaves the completion queue alone, and delete-on-close retains the original parent directory. Other filesystem operations still need review.

### Threading

- [ ] Standard C++20 synchronization where appropriate.
- [ ] Correct atomic operations.
- [x] Thread-local storage in the POSIX bridge and platform thread context. The bridge test covers per-thread isolation and freeing and reallocating an index while another thread is still using its previous slot.
- [ ] Worker lifecycle management. The POSIX bridge publishes a created thread's ID before returning its handle, rejects overflowing stack sizes, and retains owned mutexes through thread exit. Engine-wide worker shutdown still needs verification.
- [x] Native-width thread affinity. The engine retains the process affinity mask and uses only its enabled CPUs for lane selection. The regression covers sparse masks and CPUs above index 31, as well as a failed worker creation followed by a retry.
- [ ] Shutdown synchronization.
- [ ] Race detection and stress tests. The Win32 bridge and console reader pass under GCC ThreadSanitizer. Engine-wide worker coordination still needs coverage.

### Memory

- [x] Portable reserve, commit, protect and release in the POSIX bridge (`win32_compat_test`).
- [ ] Alignment correctness. The per-client hunk blocks now use `alignof` of their element type; `FX_AllocMem` and `XAnimTempAlloc` align to the structures they hold.
- [ ] Allocation failure handling.
- [ ] Overflow-safe allocation arithmetic. The POSIX virtual-memory bridge, global allocator and engine hunk reject wrapping sizes. Hunk allocation failure preserves both arena cursors, and decommitting temporary blocks preserves pages shared with the opposite arena. The RHI checks texture pitch and slice arithmetic. Engine-wide allocation review remains open.

### Timing and sockets

- [x] Monotonic clock implementation in the POSIX bridge (`QueryPerformanceCounter` and elapsed waits in `win32_compat_test`).
- [ ] Portable socket error handling. POSIX errors now retain their system
  descriptions, socket handles retain their native width, and a failed bind
  releases the handle. The bridge test covers nonblocking and byte-count
  operations. This environment denies UDP socket creation or binding.
- [ ] Timeout correctness. The POSIX condition-variable wait holds a monotonic deadline across signals. Other wait and network timing paths still need verification.
- [ ] Resource cleanup.

Completion criteria: independently tested platform services without unnecessary operating-system dependencies. Not met.

## 7. Phase 3 - Native 64-bit correctness

The compiler cannot see most 64-bit defects in this code base. Three AST tools (libclang through ctypes, no Python bindings needed) replace
hand grepping; both run over every translation unit in about 15 s, both support `--config debug` (assertion bodies are compiled
only without `NDEBUG`), `--filter`, `--json` and `--file`, and exit 1 while anything is reported.

- `tools/audit_size_literals.py`: calls that move or clear memory (`memset`, `memcpy`, `memmove`, `Com_Memset`, `Com_Memcpy`),
  allocate (`Hunk_*`, `Z_Malloc`, `Alloc`, `Material_Alloc`, `malloc`, ...) or sort (`qsort`, `bsearch`) with a byte count or
  element size that is a literal. It compares the literal with the native `sizeof` of the destination and reports `OVERFLOW`,
  `PARTIAL`, `MISMATCH`, `ELEMSIZE`, `ALLOC` and `SORTSIZE`. A deliberate prefix clear carries `// audit:size-ok <reason>`.
  First full run: 156 findings. Extending its allocator list afterwards (`CM_Hunk_Alloc`, `UI_Alloc`, `Z_VirtualAlloc`, `TempMallocAlignStrict`, `XAnimTempAlloc`,
  `StringTable_Alloc`, ...) found 13 more (11 real, 2 intentional 16-bit index sizes now marked). Now: 0.
- `tools/audit_raw_offsets.py`: accesses written as `*(T *)((char *)p + N)`, `*((T *)p + N)` and `((T *)p)[N]` on a structure
  pointer. It parses every unit twice (native, and `-m32 -malign-double -mms-bitfields` as in `tools/layout32.py`), finds the
  members each layout puts at the offsets, and reports every access whose members differ, with the `offsetof` to use.
  First full run: 224 findings. Now: 0.
- `tools/audit_ptrdiff_scale.py`: index arithmetic written as a byte difference scaled by a literal element size,
  `((char *)item - (char *)base) / 96` or `>> 4`, where the element holds pointers and so is not the size it had in the exe. It reports
  `PTRDIFF` when the literal differs from the native `sizeof`, looking at both operands (the base may be a different type than the item).
  First run: 15 findings, 12 of them wrong indices (below), 3 intentional granularity or by-design handle scales that were rewritten with
  named constants. Now: 0. The converse form, `(char *)base + 40 * index`, is not detected (tried; too many member-array strides) and is found
  by reading `grep -n "(char \*)" ... + N \*` hits by hand.
- `tools/layout32.py` remains the way to map an unknown 32-bit offset to a member by hand.
- `tests/audit/run_audit_tests.py` checks both detectors on synthetic fixtures (every marked line found, nothing else) and gates the
  project.

Defect classes found and fixed in this batch (each was silent; none produced a compiler diagnostic):

- Under-allocated or short-cleared per-client state: `clientActive_t` (3,113,472 bytes native, 3,105,024 allocated), `cg_s`,
  `fake_centity_s`, `weaponInfo_s`, `Destructible`, `IKState` (client and server), `FxSystemContainer`, `FxMarksSystem`,
  `cachedClient_s` (server snapshot cache), `client_t` family, flame lists (`Flame_List_Init` strides 112/100/140/116 against
  136/128/176/144 bytes: the flamethrower free lists were overlaid wrongly), `gentity_s` / `gclient_s` strides passed to
  `SV_LocateGameData` (760 / 10720 against 840 / 10976), `searchpath_s`, `rope_t`, `GfxImage`, `Material`, `MaterialTechniqueSet`, BSP world
  structures (`GfxCell`, `GfxPortal`, `GfxSurface`, `GfxLightRegion`, `GfxAabbTree`, `GfxStaticModelDrawInst`, ...), XAnim/XModel loader
  structures, `Scr_WatchElement_s` and the script debugger tables.
- Index arithmetic that kept the exe's element size (`audit_ptrdiff_scale.py`): the asset registry stored `(byte offset >> 4)` as hash and
  override links but read them back as `g_assetEntryPool[index]`, and the pool entry is 24 bytes (16 in the exe), so every link pointed at another
  entry (`tests/layout/asset_entry_index_test` shows the old formula wrong for 2046 of 2048 entries); the static-model cache leaf index (`/ 8`, leaf
  is 16 bytes); the contact-manifold bridge count (`>> 4` of 24-byte bridges) together with its bump allocator (4-byte pointer elements, 4-byte
  alignment, 16-byte bridges: the sorted point array overlapped the next allocation); the collision brush index hint (`/ 96`, `cbrush_t` is 104);
  DevGui menu handles (`/ 40` and `* 40` against 48-byte items); UI local variable lookup (12-byte stride into 24-byte entries).
- Under-allocation in loaders the first audit could not see: collision map (`MapEnts` 12 of 24 bytes, `cNode_t` 8 of 16, `CollisionPartition` 20 of 24,
  `cLeafBrushNode_s` 20 of 24 in four related expressions, `cStaticModel_s` 80 of 88), UI list boxes (`MenuRow` 24 of 40, `MenuCell` 12 of 16), string
  tables (`StringTableCell` 8 of 16, `StringTable` 20 of 32).
- Partial clears of structures that grew: `huffman_t` (19476 of 32800 bytes), `trace_t`, `DynEntityDef`, `pmove_t` (600 of 3968),
  `playerState_s` copy in the server snapshot (9892 of 10152), `FxFlagOutputSet`, `SnapshotInfo_s`, `fileHandleData_t`,
  `GraphFloat`, `sunflare_t`, `DObj` skeleton part bits, `CameraShakeSet`, thumbnail info (`numTags` left uninitialised).
- Pointer arrays sized or moved with 4-byte elements (`memmove`, `memcpy`, `qsort`, `Alloc(4 * n)`).
- Pointer fields read or written as `unsigned int` (generic script fields, FX default-effect relocation, stream-2 usage lists,
  portal offsets, favourite and recent-server blobs, ShellExecute result).
- `deflateInit2_` / `inflateInit2_` called with the stream size 52: the vendored zlib refuses any size but `sizeof(z_stream)`, so
  on 64-bit every network and storage compression call failed (**Implemented and verified**: `tests/layout/zlib_stream_test`).
- Packed flag words reached through raw offsets (`*((unsigned int *)cent + 201)`, 218 sites in `centity_s`, `flameGeneric_s`,
  `GfxStaticModelDrawStream`): they read another member on 64-bit. The structures now expose the same word (`flagBits`) or the named
  bits; `tests/layout/bitfield_layout_test` checks the bit numbering the masks assume.
- One out-of-bounds write found by UBSan: `Huff_initNode` stored `loc[257]` into a 257-entry array.

Detection limits (not covered, so not guaranteed clean): bump-allocator arithmetic on a `char *` cursor (`cursor += 4 * count` for a pointer array, found by reading `phys_contact_manifold.cpp`), raw offsets through a pointer that lost its structure type before the
access (for example a `float *` copied out of a structure), arithmetic on `char *` held across statements, offsets passed to
helper functions, and field tables with literal offsets (convert those with `tools/layout32.py table`). Narrowing conversions are a separate open item.

### Independent verification

- [x] Pointer-width tests (`zlib_stream_test`, `avl_map_test` with keys above 32 bits, `huffman_test`).
- [x] Structure-layout assertions (bit numbering test; the audits compare both layouts for every raw access).
- [x] Integer conversion boundary tests. Fixtures cover sparse file positions above 4 GiB, ZIP offset narrowing, RHI row and slice sizes, and scalar versus SSE float conversion boundaries.
- [x] Allocation overflow tests. The POSIX platform test rejects wrapping commit, reserve, reset, decommit, protection and global allocation requests. The RHI test checks compressed and uncompressed layouts at the 32-bit boundary.
- [x] Index arithmetic with stale element sizes (`audit_ptrdiff_scale.py`, `asset_entry_index_test`).
- [ ] Serialization round-trip tests using original fixtures (zone stream, Huffman and zlib done; demo, save game and network messages not).
- [x] ASan and UBSan configurations (gcc, layout and physics suites, RHI suite).
- [x] Compiler warning regression checks (the scans and the three audits are the gate).

### Remaining runtime verification

The native Linux engine launches. The tests below still require targeted fixtures or gameplay coverage:

- FX conversion arithmetic and alignment (`FX_Convert`, `FX_LoadFailed`), the per-client memory sizing (`SV_/CG_/FX_AllocateClientMemory`),
  the BSP loader, the raw `.xanim_bin` loader (`XAnimLoadFile`, typed sort arrays), `RB_GenericFilterFX` and the water simulation record
  (**Implemented but unverified**).
- `G_ClearVehicleInputs` now names `NitrousVehicle::m_owner` and `mVehicleController.m_cmd` for the raw node offsets the decompile used; the
  mapping was inferred from the member list and the callers, not checked against a retail binary (**Implemented but unverified**).
- `generic_avl_map_add` / `generic_avl_map_destroy` are implemented from what their four callers require (allocate a node, link it, return
  the node; unlink, free, return the stored pointer); tested only on synthetic keys (**Implemented and verified** as a container,
  **unverified** against retail behaviour).
- Single-player save games write the native `actor_s` image (`src/game_sp/g_sp_save_actor.inl`); saves from the exe are not readable
  (**Known defect**, SP campaign only).

Completion criteria: resolved supported diagnostics, documented outstanding failures and passing independent correctness tests. Met for the
compile diagnostics and the audits; the narrowing class is open.

## 8. Phase 4 - Rendering infrastructure

Maintain the portable RHI architecture and existing backend interfaces.

### Vulkan

- [x] Adapter and presentation queue selection improvements.
- [x] Swapchain lifecycle regression coverage.
- [x] Failed device initialization cleanup.
- [x] NVIDIA Wayland and X11 presentation verification (re-run 2026-11-24 on Wayland).
- [x] Additional synchronization stress tests (timestamp queries destroyed or reused while pending, and exhaustion and recycling of all 4,096 query slots).
- [x] Fault-injection coverage for initialization failures (command pools, descriptor pools, fences, query pools, samplers and initial image upload). See `vulkan_failure_test`.
- [ ] Minimized-window and zero-extent behavior on additional platforms.

### OpenGL

- [x] Framebuffer cache invalidation improvements.
- [x] Swapchain resize regression coverage.
- [ ] Context loss and recreation tests. Recreating OpenGL devices and restarting Linux display and renderer settings are covered. Driver-reported context loss remains unverified.
- [x] Resource deletion stress tests (120 submissions per device exercise destruction of uploaded buffers and render targets in `device_lifecycle_test`).
- [x] Additional format and sampler validation. A pixel readback test checks luminance and alpha swizzles, channel order, point and linear filtering, wrap, clamp and mirror on OpenGL, Vulkan and SDL GPU Vulkan. It also checks a custom border color on OpenGL.

### SDL GPU

- [x] NVIDIA packed vertex color discrepancy: not reproduced; four-channel regression matrix passes (section 3).
- [x] Correct uniform buffer layout and alignment where necessary (`sdlgpu_layout_test` passes).
- [x] Resolve SPIR-V target environment mismatch (**Implemented and verified**; section 3).
- [x] Verify the Vulkan shader reflection and binding layouts. The layout test
  reads uniform sizes and sampler bindings from compiled SPIR-V. It verifies
  sparse two-dimensional, cube and volume textures on native Vulkan and their
  packed bindings on SDL GPU. Direct3D has separate validation items.
- [x] Test descriptor and uniform-buffer size boundaries. The triangle test reads the last vector of the 4 KiB custom vertex block, verifies that an oversized upload preserves the valid data, and checks rejection of a vertex sampler outside the four bindable slots.
- [x] Resource lifetime under repeated submission on the SDL GPU Vulkan route. `device_lifecycle_test` runs the same 120-frame resource churn and periodic readback on software Vulkan. D3D12 runtime verification remains open.

Treat suspected causes as hypotheses until regression tests verify them.

### Direct3D 11 and 12

**Outside the current maintenance scope.** Removed on 2026-12-07 (src/gfx_rhi/d3d11, the SDL GPU Direct3D 12 route,
the HLSL emitter and tools/windows_rhi_tests.sh). Windows and ReactOS use the Vulkan and OpenGL backends.

- [ ] Verify shader compilation.
- [ ] Verify resource state transitions.
- [ ] Verify synchronization and presentation.

### Backend selection

- [x] Explicit backend selection (`graphics_menu`, `device_selection_test`).
- [x] Automatic fallback (`graphics_menu --check-fallback` with Vulkan disabled falls back to OpenGL; the SDL GPU build prints "SDL_HINT_GPU_DRIVER vulkan unsupported!" while doing so, which the test expects).
- [x] Preservation of the last working configuration.
- [x] Correct window-provider lifecycle.
- [x] Meaningful errors when an unavailable backend is requested.
- [x] Persistent graphics settings.
- [x] Standalone graphics menu regression coverage (`check-menu`).
- [x] In-process graphics API restart on the Linux front end (`tests/runtime/linux_renderer_restart_test.py`).
- [x] SDL window resize and fullscreen transitions on the Linux dummy and
  offscreen drivers. Changing the render settings preserves a manually resized
  window when the requested windowed resolution is unchanged.

### Graphics tests

Run the existing standalone test suites:

```sh
make -C tests/rhi check
make -C tests/rhi check-sdl
make -C tests/rhi check-menu
make -C tests/rhi SDL_GPU=1 check
make -C tests/rhi SDL_GPU=1 SDL_TEST_DRIVER=wayland check-sdl check-menu check-sdl-gpu
```

Validate the CMake configuration:

```sh
cmake -S src/gfx_rhi -B build/renderer
cmake --build build/renderer --config Release
ctest --test-dir build/renderer -C Release --output-on-failure
```

Without CMake, `make -C tests/rhi renderer-libs` builds the same two archives into `build/renderer/` for the engine link.

Test hardware drivers and software implementations independently: done for NVIDIA (Vulkan, OpenGL, SDL GPU) and llvmpipe (Vulkan).

NVIDIA offscreen presentation limitations must be distinguished from actual implementation defects. Use real Wayland or X11 surfaces when the headless surface extension is unavailable.

Vulkan validation layers (Khronos, Steam runtime copy, loaded through a generated manifest and `VK_ADD_LAYER_PATH`): **Implemented and verified**
with `make -C tests/rhi VALIDATION_LAYER_LIB=<path> check-validation`. The target fails on any "Validation Error/Warning", `VUID-` or `SYNC-` line.
Coverage: the Vulkan backend through `rhi_triangle_test`, `device_lifecycle_test`, `r_device_test`, the window variants and the
graphics menu (the 2026-11-24 runs also included the D3D9 front suite, removed on 2026-11-26): RTX 5070 26 suites and SDL GPU on Wayland 27 suites
then, 0 messages. Current counts are in the 2026-11-26 batch log. A deliberate misuse
(`vkCreateBuffer` with size 0) printed two `VUID` errors with the same environment, so the layer does report here. Synchronization validation is requested
with `VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT`. A control recorded two fills of the same Vulkan buffer without a barrier and reported `SYNC-HAZARD-WRITE-AFTER-WRITE`. The software-driver runs produced no validation messages across 22 native and 20 SDL GPU suites.
The runs cover triangle and menu rendering, repeated backbuffer readback and resize, and full timestamp-query pool exhaustion and recycling on native Vulkan.

Completion criteria: supported graphics backends pass independent rendering, resource lifetime, synchronization and presentation tests.
Vulkan, OpenGL and the SDL GPU Vulkan route meet these criteria on this machine. D3D11 and D3D12 runtime verification remains open.

The Windows x64 build in `build/windows-directx` contains `r_device_test.exe`,
`device_lifecycle_test.exe` and the SDL3 runtime. On a host where Wine can start
its server, run the generated tests with
`ctest --test-dir build/windows-directx -R 'direct3d11|direct3d12' --output-on-failure`.
The same executables can be run directly under Proton with arguments `d3d11`
and `d3d12`; the lifecycle executable also accepts `d3d11-sdl` and `d3d12-sdl`
to exercise presentation in a hidden window. Build the suite against an SDL3
Windows SDK with `RHI_D3D11=ON` and `RHI_SDL=ON`.

## 9. Phase 5 - Audio and input

### Audio

- [x] Standalone SDL3 PCM playback and capture infrastructure (re-run: `make -C tests/snd_out check`, PASS).
- [x] Queue boundary testing (PCM input validation, queue limits and rejection of oversized requests).
- [ ] Device hot-plug handling. SDL streams use the default recording and playback device IDs. Physical migrations remain unverified.
- [x] Format negotiation (alternate application sample rates and channel counts exercised with the SDL dummy driver).
- [x] Playback and capture synchronization (concurrent streams tested for queue progress, stop and restart with the SDL dummy driver).
- [ ] Portable mixer interfaces. The software XAudio2 adapter uses the portable SDL PCM stream. Recreating the mastering voice clears pending audio and opens the replacement format. The test changes from stereo at 48 kHz to mono at 44.1 kHz.
- [x] Resource lifetime stress tests (16 consecutive simultaneous capture/playback cycles for the standalone PCM interface).

The native Linux engine uses the software XAudio2 adapter and SDL audio. The
streaming loader reads the on-disk sound header through the serialized layout,
and the frontend plays its streamed audio in the SDL dummy-driver smoke test.
The software adapter decodes whole WMA2 xWMA clips with FFmpeg on a background
worker and caches decoded PCM. The fixture checks samples against a reference
decode and repeats playback to exercise the cache.

### Input

- [x] SDL XInput connection, controls and rumble (`xinput_sdl_test`, PASS).
- [x] Keyboard and mouse event handling (SDL event bridge, including letterboxed mouse coordinates).
- [x] Stable controller identifiers (virtual controller identities and occupied slot stability across detach and attach).
- [ ] Hot-plug and disconnect behavior. Virtual-controller tests pass. Physical-device verification remains open.
- [x] Trigger and axis normalization (SDL virtual controller).
- [x] Controller rumble (SDL virtual controller callback).
- [x] Text entry (SDL character event queue and the engine's Latin-1 console input).
- [x] Input event ordering (keyboard, text, mouse buttons and wheel routed through the SDL event bridge).
- [x] Main-thread dispatch of SDL focus, minimize and restore events. The fixture queues transitions consecutively and checks that each event reaches the engine queue with its own focus and minimize state.
- [x] Virtual-controller regression tests.

Completion requires independent audio and input tests and physical-device verification.

## 10. Phase 6 - x86-64 CPU correctness

- [ ] Audit x86-specific intrinsics. Core, script VM, client script and model skinning headers now route through `src/platform/psimd.h`.
- [x] Evaluate SIMDe or equivalent portable SIMD interfaces. The shim selects native intrinsics on x86 and SIMDe elsewhere. CMake detects missing SIMDe headers at configuration on non-x86.
- [ ] Preserve optimized SIMD paths where supported.
- [ ] Implement scalar reference paths for testing. The float-to-integer test now has a scalar reference for the SSE helpers.
- [ ] Audit unaligned access.
- [ ] Audit floating-point assumptions.
- [ ] Compare SIMD and scalar results. `crt_semantics_test` compares both float conversion helpers with the scalar reference under all four rounding modes. Skinning and the other SIMD kernels still need fixture coverage.
- [x] Verify x86-64 builds. The Linux client builds with Clang and GCC, and the Windows RHI tests cross-link with MinGW.

Completion requires verified scalar and SIMD equivalence for the supported x86-64 components.

## 11. Phase 7 - Build-system maintenance

- [x] Maintain CMake and existing Makefile configurations. The native engine build and install are verified. The standalone test suites also run through Make.
- [ ] Audit dependency discovery. SDL3 CTest linkage uses its imported CMake target. Linux RHI optional dependency configurations are tested below. The Windows x64 Direct3D tests cross-link with the SDL3 import library. Target runtime verification remains open.
- [x] Verify compile and link flags (`posix_build.py` Release and Debug, clang and gcc; the response-file quoting defect is fixed).
- [x] Verify standalone component linkage (RHI, zone loader, audio, layout and physics suites link and run).
- [x] Investigate duplicate and unresolved symbols within supported components: 211 unresolved, all classified (section 3); no duplicate-symbol errors were reported by the link.
- [x] Record architecture-specific dependencies (section 3, Linkage).
- [x] Avoid fabricated symbol implementations: the only new definitions are `generic_avl_map_add` / `generic_avl_map_destroy`, written from their callers and tested; nothing was stubbed to silence the linker.
- [x] Verify optional dependency configurations on Linux. All eight combinations of `RHI_VULKAN`, `RHI_OPENGL` and `RHI_SDL` build and pass CTest. Both `RHI_SDL_GPU_VULKAN_TEST=ON` configurations (with and without OpenGL) also pass.
- [x] Verify dependency-free null configurations (`make -C tests/rhi VULKAN=0 OPENGL=0 SDL=0 check`; earlier batch, the null suite still passes inside the default run).
- [x] Record external SDK and toolchain blockers (section 3).

Clang compilation and native Linux linkage are verified. The standalone test suites and native runtime checks are reported in section 3 and the batch log.

## 12. Phase 8 - Reliability and performance

- [x] ASan testing (gcc: layout, physics, RHI suites). The RHI run is `ASAN_OPTIONS=detect_leaks=0 make -C tests/rhi BUILD_DIR=build/asan CXX=g++ CXXFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined" ... check` (PASS, null/Vulkan/OpenGL on the RTX 5070, SDL GPU layout, shader cache, xinput). Leak detection was switched off for it: the NVIDIA driver and loader keep allocations alive at exit, so the result says nothing about leaks in the RHI itself (**Not verified**).
- [x] UBSan testing (gcc: same suites; found and fixed the `Huff_initNode` out-of-bounds write).
- [x] ThreadSanitizer testing where supported: audio suite PASS under gcc TSan (`make -C tests check-tsan`). The RHI has no threads of its own (its only atomics are the temporary-file counter in `glsl_to_spirv.cpp` and the D3D9 front's reference counts). Under TSan the RHI suite passes the null backend, then the NVIDIA driver crashes TSan itself: gdb shows `__sanitizer::SizeClassAllocator64LocalCache::Allocate` with a null thread cache, called from `calloc` in a `libnvidia-glcore.so` thread (a driver thread TSan has no state for). On llvmpipe, `device_lifecycle_test` and `r_device_test` pass and `rhi_triangle_test`/`d3d9_front_test` report one race, entirely between two `libvulkan_lvp.so` threads (a mutex destroyed by lavapipe's queue thread against its worker `llvmpipe-7` locking it; the only RHI frame in either stack is the `vkCreateDevice` call that created the threads). Neither is attributed to the RHI: **Not verified** beyond that, and a suppression list for `libvulkan_lvp.so` would be needed to use TSan on it routinely.
- [x] Vulkan validation layers (section 8).
- [x] Synchronization validation confirmed with a deliberate write-after-write hazard and clean native and SDL GPU suite runs (section 8).
- [x] Repeated component initialization and shutdown (`device_lifecycle_test` and `snd_out_test`).
- [x] Allocation failure injection (native Vulkan standalone RHI, including image and buffer memory binding failures and retry).
- [x] Resource exhaustion tests (Vulkan timestamp query pool and bounded SDL PCM queue).
- [x] Long-running RHI stress tests. `make -C tests/rhi check-stress` runs 6,000 frames per device across three device lifetimes per backend. It checks resource creation and repeated pixel readback during submission. The null, OpenGL, Vulkan and SDL GPU Vulkan routes passed on Linux.
- [x] CPU and GPU profiling on Linux. Kino runs verified `bo1_frameperf` CPU frame intervals and GPU timestamps on native Vulkan and OpenGL.
- [ ] Regression performance measurements. A software-driver smoke baseline exists. A controlled comparison on hardware remains open.

Do not claim a defect is resolved solely because it was not reproduced during a single test run.

## 13. Execution order

Independent workstreams may proceed in parallel:

1. Existing regression failures.
2. Compiler diagnostics.
3. Graphics backend correctness.
4. Platform abstraction.
5. Resource lifetime and synchronization.
6. Build infrastructure.
7. Additional backend implementations.
8. Performance and reliability testing.

A blocked workstream does not prevent progress on another independently supported workstream.

Remaining Linux work includes windowed hardware validation of the current
RHI changes, compiler and layout diagnostics, and the Dead Ops Arcade script/entity integration. The arcade level stops resolving scripts at
`objective_set3d` in `maps/_zombietron_scenes.gsc`. The optional `maps/gametypes/tdm.gsc` lookup still reports an absent raw file. Physical input and audio verification and Direct3D runtime checks require their corresponding environments.

## 14. Reporting requirements

For every implementation batch, record:

- Files modified.
- Defects reproduced.
- Root causes established.
- Fixes implemented.
- Regression tests added.
- Exact commands executed.
- Exact pass/fail results.
- Outstanding diagnostics.
- Unverified assumptions.
- External blockers.
- Next actionable maintenance item.

Use the following status categories consistently:

- Implemented and verified.
- Implemented but unverified.
- Partially implemented.
- Known defect.
- Not implemented.
- Externally blocked.
- Outside the current maintenance scope.

Update this roadmap using actual results rather than optimistic completion estimates.

## 15. Batch log

### 2026-12-07 (later) - Direct3D removed; Black Ops II zone reader, image packs and map tab (Town)

- **Implemented and verified.** Direct3D 10/11/12 removed at the owner's request: `src/gfx_rhi/d3d11/` deleted, the SDL GPU
  backend keeps only Metal (and the `RHI_TEST_SDLGPU_VULKAN` test route), the HLSL emitter left `shader/dxso.cpp`,
  `rhi::Backend` is Null/Vulkan/OpenGL/Metal, `r_rhi` offers auto/vulkan/opengl/metal, the pipeline store's shader record
  version is 2 (language numbers changed), `tools/windows_rhi_tests.sh` and the root CMake 32-bit MSVC/d3d9 branch are gone
  (configuring for Windows now stops with a message; the portable branch is the only target). `make -C tests/rhi check`
  PASS and `SDL_GPU=1 make -C tests/rhi check` PASS; `tests/runtime/linux_renderer_restart_test.py` now uses `metal` as
  the backend that is not compiled in.
- **Implemented and verified.** Black Ops II (T6) PC zones: `src/database/t6/t6_fastfile.cpp` (TAff0100 v147, PHEEBs71
  auth header, four Salsa20 streams with the SHA-1 IV chain, raw-deflate XChunks), `t6_xasset.h` generated by
  `tools/t6_structs_gen.py` from OpenAssetTools' T6_Assets.h, `t6_load_gen.inc` generated by `tools/t6_load_gen.py`
  from `t6_zone.cmd` (OpenAssetTools' T6 ZoneCode commands, GPL-3.0, kept in the tree for fixes), `t6_zone.cpp` (8 blocks,
  alias slots, variable-length structs). All 191 zones of the retail PC install parse with every block used to exactly
  its declared size (`make -C tests/t6zone check-all`); Town's zones: zm_transit 3,254 assets (123,771,732 virtual +
  5,632,008 runtime bytes), so_zsurvival_zm_transit 858, zm_transit_patch 1,177, common_zm 1,282.
- **Implemented and verified.** Image packs: `t6_ipak.cpp` (KAPI v0x50000 index, 128-byte block headers, LZO1X commands)
  returns IWI v27 files; all 822 streamed zm_transit textures decode with matching sizes and dimensions (DXT1/3/5, DXN).
  `r_image_load_obj.cpp` reads IWI v27 headers (the v13 fields plus 16 gloss bytes).
- **Implemented and verified.** The build, not the game, reads the Black Ops II install (owner's rule): CMake target
  `bo1_stage_bo2` runs `tools/t6_stage.cpp`, which writes `bin/bo2/zone/*.t6z` (decrypted zone streams, "T6ZS" header)
  and `bin/bo2/images/*.iwi` (958 textures converted from the packs to IWI v13) for Town's four zones in ~9 s, and
  writes nothing when no source changed. `qcommon/com_bo2.cpp` looks only at `<fs_basepath>/bo2`; a zone the Black Ops
  folders lack is opened there and handed to `T6_LoadZoneFile` (`loadzone`, `bo2_zoneinfo <zone>`). The map list's
  BLACK OPS II tab lists Town when it was staged, marked not startable.
- **Not implemented.** Converting Black Ops II assets to the engine's structs: GfxWorld, clipMap, ComWorld, GameWorld path
  nodes, MapEnts (+ addon map ents), materials (techset remap by name: Black Ops II shaders are DXBC and are not
  translated), XModels, then Town's scripts on the engine's own zombiemode, sounds (SndBank) and weapons. Until the world
  converts, Town cannot start.

### 2026-12-07 - World at War maps: silent audio, xWMA, smoke sheets, profiling tools

- **Implemented and verified (headless with sound, disk audio capture).** Audio on World at War maps garbled and then went silent as a round went on (worst on Alcatraz; vanilla maps unaffected). `t4_convert_sound.cpp` left the Black Ops-only alias fields `teamPitchMod` / `teamVolMod` at 0; `SND_GetPitch` / `SND_GetVolume` scale every positioned sound of the listener's own team by them, so the player's 3D sounds ran at the minimum frequency ratio. Weapon foley chained from each shot (`weap_colt_move_plr_l/r`) held its voice for minutes: 29 copies each filled all 64 loaded voices and new sounds could not start. Both fields are now neutral (65535 / 32767). Alcatraz peak voices 64 (pinned for minutes) -> 34; Town 51, Nuketown 42, Spongebob 36; 0 mixer underruns on all four.
- **Implemented and verified.** Imported xWMA loaded sounds (Alcatraz `mod.ff`, 196 clips; Town 212) were decoded by an external FFmpeg process on one worker thread at every play. `FinishSoundBank` now transcodes them once at load, in parallel, to the native MS ADPCM layout (`EncodeMsAdpcmBlock`, `src/sound/ms_adpcm.h`) and caches them in `<fs_homepath>/t4cache/sound` (Alcatraz cold 0.64 s, warm 64 ms). WaW clips encoded without the default WMA2 flags are retried with explicit flag sets (accepted only at the exact packet-table length): undecodable clips 17 -> 7 per map; those play as silence of the right length.
- **Implemented and verified (screenshots).** Every zombie rise on Alcatraz drew hard-edged smoke sheets and "pyramids". Header-only and placeholder WaW images were read from the engine's file of the same name, a different picture (`fxt_smk_gen`: WaW 256x256 2x2 tiles, engine 512x256), so WaW's atlas UVs showed tile borders. WaW's own `.iwi` is now used when its size differs from the engine image (or the engine has none), under a private `t4/img/` name; textures of a WaW material that shadows an engine material keep the engine picture (`fonts/gamefonts_pc`: the engine glyph table garbled every HUD text otherwise, caught and fixed on Town).
- **WaW spot factors.** The engine's `lightSpotFactors` holds spot cookie terms (and is never set for an omni light without a shadow map); WaW shaders read (spotDotScale, spotDotBias, exponent, shadowFade). New runtime constant `CONST_SRC_CODE_T4_LIGHT_SPOTFACTORS` (r_draw_shadowablelight.cpp). No visible change in the tested views.
- **Measured, not a defect found.** Uncapped headless frame rates at 2560x1440 8x MSAA, shadows on (`com_maxfps 1000`; headless clamps 0 to 85): Alcatraz 252, Kino 220, Town 432, Nuketown 260, Spongebob 279 average FPS. Render-thread profiles of WaW maps and Kino have the same shape (draw submission bound; shader compiles ~1.7% on a cold cache). Open: Alcatraz static models (6014) exceed the static model-lighting partition (3072); Alcatraz world brushes facing away from the low sun render near black (textures correct under `r_fullbright`; lightmap statistics comparable to other maps); not confirmed against WaW.
- **Tools.** `BO1_SND_STATS`, `BO1_FRAME_STATS`, `BO1_PROFILE` (`src/platform/posix/sampling_profiler.cpp`, `tools/profile_report.py`; perf is unavailable), `BO1_T4_ALIAS_DUMP`, `BO1_T4_FX_DUMP`, `BO1_T4_IMAGE_LOG`, light grid / lightmap summaries in the converter log, `BO1_T4_PREFER_ENGINE_IMAGES` and `BO1_T4_EXPERIMENT_NOATLAS` / `_FX_ONLY` for A/B runs.
- **Tests.** `make -C tests check` exit 0 (new `tests/sound` `ms_adpcm_test`: tone 65 dB, stereo 56 dB, noise 19 dB SNR). New `make -C tests check-maps`: `tests/runtime/t4_sound_voice_test.py` (fails with the alias fix reverted: pool full 45 s, one alias 30 voices) and `tests/runtime/t4_render_test.py` (fails with `BO1_T4_PREFER_ENGINE_IMAGES=1`). Not verified: windowed play on the user's desktop.

### 2026-12-02 (later) - Front-end room, free look, custom maps and mods, map list and lobby pages, menu lifetime crashes

- **Implemented and verified (headless).** The front-end room turns red with the zombie in the window and the chair's free look works. SP `Menus_AddToStack` / `Menus_RemoveFromStack` (BlackOps.exe 0x00839910 / 0x00839880) queue `cmd mlvl open|close <menu>` when `ui_menuLvlNotify` is set and `cl_paused` (0x0243FD0C) is 0; the port never sent them, so `maps/frontend.gsc` `menu_message` (extracted from `frontend.ff`) never cleared `ignore_chair_playerlook` (free look clamped to 0 degrees) or set `in_zombie_menu` (red vision `zombie_frontend_default`, the interrogator in the window, zombie footage and music). `Menus_NotifyLevel` (ui_shared.cpp) sends them; with `bo1_zombies` the opening of `main_text` also announces `main_online`. Menus already open when the client becomes active in the front end (returning from a game) are announced once (`UI_FrontEndAnnounceFrame`, CL_Frame). Screenshots: red room and window silhouette on first entry and after returning from a game; the view turns with `bo1_uimouse look`.
- **Implemented and verified (headless).** Custom maps and mods (World at War / BO3 style). `src/qcommon/com_custommaps.{h,cpp}` scans `mods/<name>/[zone/]*.ff` and `usermaps/<map>/[zone/]<map>.ff` beside the executable (fs_basepath) and in the profile (fs_homepath): map zones exclude `mod`, `_load`, `_patch` and localized copies; text from workshop.json, mod.json, description.txt or README.md. `DB_ModXFileHandle`, `DB_BuildOSPath_FromSource`, `DB_BuildOSPath_ForUsermap` and `DB_AddUserMapDir` resolve custom zones (the mods folder was only looked up in fs_homepath with backslash paths); a mod map's `mod.ff` loads with the level; `Com_IsZombieMap` accepts custom maps of any name; starting a mod map sets `fs_game mods/<name>` (`SV_SpawnServer`'s `FS_Restart` applies it) and the front end restores it. The referenced-fastfile list wrote `usermaps//<zone>` for an empty usermap dir; `//` starts a comment for the client's tokenizer, so names and sums differed (`file sum/name mismatch`). Test: Nacht der Untoten moved into `mods/testmap` of a throwaway game folder is listed (workshop.json title), started from the lobby, loads both zones from the mod folder, reaches round 1, returns to the front end with fs_game restored, and quits with exit 0. New test `tests/custommaps` (in `check` and `check-san`) covers the scanner; it found that only the exact-case `usermaps` folder was read when `UserMaps` also existed.
- **Implemented and verified (headless).** Front-end pages as text menus: `data/main/ui/bo1zm.txt` lists `zm_maps.menu` (installed retail maps, then custom maps, 12 per page, preview, source and description), `zm_lobby.menu` (Start Game, Change Map, Field of View, Mods, Settings) and `zm_mods.menu` (gameplay mods toggled into `fs_mods`), generated by `tools/gen_zm_menus.py` in the retail map list's style and filled by the `bo1_zm_*` commands (`src/ui/ui_zm_pages.cpp`). The TV reads Solo Game, Online, Mods, Settings, Quit. Linux builds now stage `data/main/` and `mods/` beside the executable. Keyboard and mouse focus highlight the rows.
- **Defects found on the way and fixed.**
  - `Menu_PostParse` and `Item_PostParse` copied `4 * count` bytes of item / animation-state pointer arrays (32-bit sizes): every text-parsed menu had its second half of items null.
  - In fast-file mode `UI_AddMenu` requires each menu to be a database asset, and `UI_Alloc` takes the hunk, which outlived the list at quit; the text pages are added directly and parsed into an arena the loader owns (`UI_AllocArena_*`, ui_utils.cpp), dropped from the menu list before each re-parse.
  - Leaving a game started from the front end (`disconnect`) crashed painting `main_text` (a null expression call) and again at quit. `main_text` is the persistent ui_mp zone's menu; the Zombies main-menu patch linked `main_online`'s Online script and label expression (front-end zone) into it, which dangled once the front end unloaded. The patch no longer links front-end data; `EvaluateExpression` also refuses an operator with no implementation instead of calling address 0.
  - The menu precompiler joins adjacent string literals: `setLocalVarString "a" "b"` becomes one token (local variable names stay unquoted in menu scripts).
- Exact results: `make -C tests check` exit 0; `tests/custommaps` PASS plain and with ASan+UBSan; `run_audit_tests.py --project` all PASS; the 12 changed engine units pass `posix_build.py --syntax` with Clang and GCC in Release and Debug. Not verified: windowed play on the user's desktop, a real BO1 mod-tools map (the test map is a relocated retail map), usermaps-layout maps in game (scanner test only), and the Mods page with several mods stacked in a game.

### 2026-12-02 - Kernel layer deadlocks, zone streams, ZIP, memory and thread tests, missing-asset audit

- **SuspendThread deadlock (Linux kernel layer).** The suspend signal handler finds a thread through an open-addressed table keyed by thread id modulo 1024. Removing an entry left an empty slot, so a later thread stored past it after an id collision became unfindable: SuspendThread signalled it, the handler found nothing and never acknowledged, and the caller waited forever. Removal now leaves a tombstone. A second race (the target finishing between the signal and its acknowledgement) also hung the caller; the wait now gives up once the target is finished. `tests/platform/win32_kernel_test` reproduces the collision: with the old removal it hangs, with the fix it passes.
- **Fresh profiles never saved the field of view.** `Com_ModFov_SaveShared` wrote `players\bo1_shared.cfg` before the folder existed; `FS_CreatePath` only split on backslashes. Both are fixed; verified on an empty profile (the file now holds `seta bo1_mod_fov "95"`).
- **Missing-asset messages audited** (headless Kino der Toten). `shock/zombie_death.shock` and `shock/electrocution.shock` are not in Kino's fastfiles in retail either (zombie_death ships only with Shangri-La and Dead Ops, electrocution with Call of the Dead, the World at War maps and the front end); `devgui_*.cfg` and `scriptdebugger/help.txt` are developer files retail never shipped. Open: the zombie vision files set the SP revive post effect dvars (`r_reviveFX_brightnessCenter` and 13 more, `r_bloomTweaks`) that the MP renderer does not register, so the downed screen keeps the MP revive look.
- **Thread and stream bounds.** `Sys_GetCurrentThreadName` read past `s_threadNames` for an unregistered thread; `Sys_InitThread`, `Sys_ResumeThread` and the zone stream push, pop and block index had no bounds in release; `Sys_InitWorkerThreadContext` read a null job queue; the zone delay queue, unresolved zone offsets and variable-length heads in runtime blocks kept writing after `Com_Error`.
- **Win32 layer fixes.** `RaiseException` read null parameters; `SystemTimeToFileTime` accepted years outside 1601 to 30827; truncated `_vsnwprintf_s` output was not terminated; a trailing `%` made the whole wide format fail.
- **Memory.** `FreeString` looked the string up in the server table but released it in the caller's; null strings, asset lists and allocation failures in the hunk file registry are handled.
- **New and extended tests** (sanitizer clean): `tests/layout/unzip_test` (ZIP reader 100%), `com_memory_test` (hunk, zone and file data 99.3%), `threads_test` (engine threads and handshakes 100% lines), `tests/zone/zone_records_test` (record expansion, delayed streams, offsets: database stream files 100%), `tests/platform/win32_kernel_test` (94.9%) and `win32_system_test` (95.5%). The remaining lines are OS failure paths (pthread, sem_init, mmap) and code that only runs in forked children.

### 2026-12-01 (night) - Test suites to full line coverage, retail math and string defects, Der Riese power line

- **Der Riese power line.** `Rope_ApplyConstraint` built a centity anchor's world transform with the decompile's assumption that `axis[3][3]` and `origin[3]` sit next to each other on the stack. They do not, so cable ends attached to entities hung from roughly (1, 3, -1). The anchor now builds a real 4x3 matrix. Verified: rope 1 spans (-996, -2049, 306) to 340.
- **New suite `tests/universal`** (in `make -C tests check`, `check-san` and `tools/coverage_all.py`): `q_shared.cpp`, `com_shared.cpp`, `md4.cpp`, `com_math.cpp` and `com_math_anglevectors.cpp`, over 16,000 checks, 100% line coverage, ASan and UBSan clean. Refused assertions are tested through a SIGTRAP counter. Defects found and fixed:
  - `LittleLong64` called itself; clang turned it into a bare `ret`, so `MSG_WriteInt64`/`MSG_ReadInt64` (the Steam id exchange on connect) carried garbage.
  - `QuatSlerp` took `sin(1 - angle * frac)` instead of `sin((1 - frac) * angle)`, which is wrong for any rotation over about 18 degrees (guided missiles, the UI model viewer).
  - `Q_acos` returned pi for inputs just above 1 (a unit dot product with float error), so a zero angle read as 180 degrees.
  - `ParseConfigStringToStructMerged` indexed three locals as one array and wrote 8 KB into one-byte locals; `KeyValueToField` FX fields fell through to the material case and were overwritten.
  - Info strings: `Info_SetValueForKey`(`_Big`) wrote one byte past the buffer at full length and stored truncated pairs (C99 `vsnprintf` never returns -1); `Info_RemoveKey_Big` copied keys of up to 16 KB into an 8 KB stack buffer; `Info_ValueForKey` now compares in place.
  - `Com_sprintfPos` advanced past the buffer on truncation; `Com_sprintf` with size 0 wrote `dest[-1]`; `Com_DefaultExtension` read `path[-1]` and cut paths at 63 characters; `I_stricmpwild` read past the string after `?`; `CanKeepStringPointer` checked two of the four `va` buffers; null compares returned a truncated pointer difference.
  - `Com_Filter`: `[[` never matched a literal bracket, and a range ending in `]]` added a stray `]` to the set.
  - `colorSaturationMatrix` left `[2][3]` uninitialised; `PointToLineDistSq` divided by zero for a point segment; `QuatToAxis` of a zero quaternion gave NaN; `BoxOnPlaneSide` read uninitialised distances for invalid sign bits; flattened row indexing removed from the matrix, plane, winding and graph helpers; orientation helpers are alias safe.
- **Rotating spot lights.** `CG_PrimaryLight` built the spot shadow view matrix before `CG_ClampPrimaryLightDir` changed the direction, so a clamped light's shadow pointed one way and its light another. The matrix is now built after the clamp, and the clamp no longer produces NaN when the light faces exactly away from its reference.
- **DemonWare core** (`tests/demonware`, 810 lines at 100%): byte and bit buffers, byte packer, memory hooks, references, `bdArray`, `bdLinkedList` and `bdQueue` (rewritten as generic templates; they hard-coded one element type and cast pointers to `int`), and `bdCypher3Des` (an 8-byte IV buffer was read as a whole cipher block; use before `init` read an uninitialised CBC state).
- **Tooling.** `tools/coverage_all.py` builds at `-O0` with section garbage collection; `./run.sh tests [quick|full|coverage]` and menu entries run the suites.
- **More modules at 100% line coverage** (sanitizer clean): `memfile.cpp`, `huffman.cpp`, `com_constantconfigstrings.cpp`, `com_stringtable.cpp`, `com_stringtable_obj.cpp`, `q_parse.cpp`. Defects fixed:
  - String tables: the loader's `CellCompare` subtracted full-range hashes, so CSV tables loaded from disk could be sorted inconsistently and the binary search missed rows; `cellIndex` was read as signed 16 bit (negative slots past 32,767 cells); negative rows and columns read before the table; `StringTable_Checksum` ran `strlen` on empty cells; the `\@` escape still localized the text; a missing localization passed null on; the fill pass had no bound.
  - Parser: an unterminated quoted CSV field read past the buffer; an unterminated string left the read position past the terminator; a full kept-quote string wrote past `token`; session overflow and underflow corrupted the session index when `Com_Error` returned; a thread with no parse context got a null context; `Com_Compress(nullptr)` wrote through null. The 0xFF hash-token branch was dead (bytes above 0x7F are whitespace to `SkipWhitespace`) and is removed.
  - Config strings: a null map name reached `Com_IsZombieMap` before validation.


### 2026-12-01 (later) - Light audit: shadowed-light churn, billion-unit FX lights, dvar union reads, Dead Ops Arcade, menu arrows

- **Implemented and verified (headless, NVIDIA, 240 FPS cap, shadows on, 4x MSAA).** The light flicker had three more causes than the 2026-12-01 CSC fixes:
  1. **Shadowed-light selection churn.** `R_AddPotentiallyShadowedLight` ranked spot lights for the `sm_maxLights` shadow maps by this frame's colour. Script-flickered lights changed rank constantly: on Der Riese, light 79 left and re-entered the shadowed set 181 times in 30 s with the camera still. Every change starts a shadow fade, so lit and shadowed patches on walls popped. Primary lights are now ranked by their map colour (dimmed only when a script has nearly switched them off), and a light that already has a shadow keeps it unless another outranks it by 1.3x. The same run now fades only during the first 2 s (1,903 → 224 fading frames, all at load).
  2. **FX lights a billion units wide.** `R_AddOmniLightToScene` clamped radii with `(float)r_dlightMaxFullScreenRadius->current.integer`: the 200.0 float dvar's bits, so 1128792064.0. Every FX light over 200 units (fire, muzzle flash, explosions, power effects) lit the whole screen, took every dynamic-light slot, and blinked as its size crossed 200. On Verrückt, 5,283 frames had 0 such radii after the fix (before: most FX lights). The worst still-camera brightness swing at its spawn fell from 56.7 to 15.7 (intended fire flicker).
  3. `R_GetVisibleDLights` cleared `visLightShadow[lightIndex - 4]`, an out-of-bounds alias of `visLight[lightIndex]`. It is now named.
- **New audit `tools/audit_dvar_types.py`** (gated by `run_audit_tests.py --project`): dvar reads through a union member of another type, minus the decompile's bit-copy idioms. Other real defects it found and that are now fixed:
  - AI yaw acceleration: `-ai_angularYawAccelRate->current.integer` gave −1e9 when turning one way.
  - Aim-assist target bounds, head-icon radius, third-person range, bot FOV and `r_treeScale` (an int read as float bits in the foliage shader constant).
  - `g_gametype` stored through a 32-bit `intVal`, leaving half a string pointer in menu expressions.
  - Eleven sound and debug string dvars tested through `.integer` (the low half of a pointer).
  - `itemSellFactor` read as a bool byte (1.0 reads as off).
  - The MP game-type cycler indexed `gameTypes[]` with the `ui_netGameTypeName` string pointer instead of the `ui_netGameType` int.
  - Now: 0 findings.
- **Still-camera sweep of all ten Zombies maps** (20 lossless frames, 50 ms apart, gun hidden, 240 FPS). Remaining brightness changes are animated materials (Der Riese teleporter), fire FX, Call of the Dead's waterline glow and Ascension's flickering lamps (`_lights.csc`). These are intended effects as far as the scripts show; there is no retail capture to compare.
- **Implemented and verified (headless).** Dead Ops Arcade loads, links every server and client script, and plays: round 1 completes with "Choose Your Path". Added:
  - Server: `objective_set3d`, `Objective_String`, SP-form `objective_add` (text third), `setweapon` / `fire` (shared SP MagicBullet path, `G_SP_FireWeaponFrom`), `ClearDamageIndicator`, `setScoreMultiplier` / `getScoreMultiplier`.
  - Client: `ShowScores` / `HideScores`.
  - The fastfile build-error report skips a common zone that is not loaded (asserted on `common_zombie`).
  - Also fixed two 64-bit corruptions in `Objective_OnEntity` / `Objective_SetColor`: 32-bit negative aliases into `objectivesClientMask` that on 64-bit wrote inside the previous objective.
  - **Not implemented:** 3D objective markers, objective text, and the score-multiplier HUD bar.
  - **Implemented and verified (headless).** Top-down camera: `CG_CalcTopDownViewValues` (`cg_camera.cpp`), ported from the retail SP routine at `BlackOps.exe` 0x00413b50. The dvar globals were found from their names: `player_topDownCamMode` 0xbcd150, `…Offset` 0xbcaf64, `…Angles` 0xbcd0b4, `…CenterPos` 0xbcaeb8. KB selected `CAM_TOP_DOWN` but no code placed the camera, so the view stayed first person.
    - Mode 3 frames players 0-3 plus the arena centre, with retail's constants (1.4x single-player push, spread zoom 200..1800 / 50..600, 200 + 150 pull-back, 5/s easing, 1000-unit snap).
    - Mode 4 is centre + offset; modes 1-2 are player + offset.
    - The Dead Ops beach arena renders from above with the player ring and zombies in view; no errors.
    - Not verified: two or more players (zoom), the 4:3 doubling, and mode 1's yaw source (SP cg+0x8a4e8, mapped to the predicted view yaw).
- **Implemented and verified (headless).** Clicking a choice row's left arrow steps back. Retail went forward on every left click and back only on right click. Anti-aliasing row: right, right, left, left = 1 → 2 → 4 → 2 → 1. Harness: `bo1_uimouse movearrow <menu> <item> left|right`.
- Exact results: `make -C tests check` exit 0; CTest 38/38; `run_audit_tests.py --project` all PASS including the dvar audit; changed units pass `posix_build.py --syntax` with Clang and GCC in Release and Debug; the ten Zombies maps and Dead Ops exit 0 headless.

### 2026-12-01 - Light flicker, client script clock, main monitor, refresh rates, in-game graphics settings, Zombies-only menu

- **Implemented and verified (headless, NVIDIA).** Client-script (CSC) lights blinked on every map. Two causes:
  1. `CG_PrimaryLight` interpolated `currentState` toward `nextState` by `frameInterpolation`, but CSC fake entities are in no snapshot, so `currentState` kept the map's values forever. Lamps switched off by script faded from full to dark every 50 ms and jumped back: logged on Kino as `cur 4.725 next 0.000` on 36 lights for every frame. CSC lights now take their script values directly, and `frameInterpolation` is capped at 1 for every light. After the fix, Kino's 36 lights held one value each over 5,202 frames, apart from light 84, which `_lights.csc` flickers on purpose.
  2. The client script VM converts `wait()` at 60 ticks per second (`cscr_vm.cpp` `OP_wait`), but the cgame ticked it once per rendered frame. `_lights.csc` `fire_flicker` (read from `common.ff`) steps every `wait(0.05)`. On Nacht der Untoten at 200 FPS it stepped every 15 ms (95 changes in 283 frames on all six `fire_flicker` lights). `CG_AdvanceClientScriptClock` now ticks at 60 Hz of cg time. The same lights step every 50 ms, which applies to all CSC waits (music, ambience, effects). Kino, Der Riese and Moon at `com_maxfps 240` reached round 1 with no script errors.
- **Implemented and verified (on the user's desktop, read-only query).** The game opened on the left monitor because the retail `vid_xpos 3 / vid_ypos 22` lies inside whichever monitor sits at the desktop origin, and SDL on Wayland does not know KDE's primary. `src/platform/posix/sdl_video.cpp` reads `kwinoutputconfig.json`, matches the setup to the connected outputs by position and passes KDE's priority order to SDL (`SDL_HINT_VIDEO_DISPLAY_PRIORITY`, video restarted once). `r_monitor` (retail dvar: 0 = main, n = display n) now picks the display; `vid_xpos/vid_ypos` are an offset inside it. A user-set `SDL_VIDEO_DISPLAY_PRIORITY` is left alone. Test: `tests/platform/sdl_video_test` (setup matching, priority order, every truncation of the file, bad indices, deep nesting); `--live` on the user's three-monitor desktop picks the 240 Hz OMEN (DP-1, priority 1), not the 180 Hz portrait monitor at 0,0.
- **Implemented.** The refresh rate list offers 60 to 540 Hz and every connected monitor's rate. A rate above the monitor's sets the frame cap (desktop full screen). Not verified on a monitor above 240 Hz.
- **Implemented and verified (headless).** Graphics settings change during a Zombies game. `options_graphics` greyed video mode, full screen, anti-aliasing, aspect ratio, refresh rate, vsync and graphics API in game (`isingame && (ui_multiplayer || zombiemode)`), and Apply asked to restart the level while a server ran. With `bo1_zombies` those tests read `ui_multiplayer` (0). Pause → Settings → Graphics → video mode → Apply → Yes changed the back buffer from 1280x720 to 1280x1024 on Kino without reloading (`CL_Vid_Restart_f` → `R_CheckResizeWindow`). A new graphics API still applies at the next start.
- **Implemented and verified (headless).** The main menu reads Online, Singleplayer, Settings, Exit (Campaign and Multiplayer removed, Zombies mode always set). Singleplayer opens the Zombies map list and Back returns to the main menu; Settings opens and returns. Online runs retail's online action, which shows "No network connection detected": there is no online service (`online_null.cpp`), so **Not implemented** beyond the menu.
- Tests: `make -C tests check` exit 0 (55 PASS); CTest (Release tree, `-DBUILD_TESTING=ON`) 38/38. The sound and CTest Win32-layer link lists gained `sdl_video.cpp`. `run_audit_tests.py --project`: all audits 0 findings. The 8 changed engine units pass `tools/posix_build.py --syntax` with Clang and GCC in Release and Debug.
- Unverified: windowed full screen on the user's KDE desktop (only the display choice was queried there), refresh rates above 240 Hz, and retail-exact flicker appearance (no reference capture).

### 2026-12-01 - Persistent pipeline cache on every backend, built in the background at start

- **Implemented and verified (Vulkan, OpenGL, SDL GPU on Vulkan; D3D11 and D3D12 under Wine).** `src/gfx_rhi/pipeline_store.{h,cpp}` is shared by all backends: `<fs_homepath>/shader_cache/<vulkan|opengl|d3d11|sdlgpu-vulkan|sdlgpu-d3d12>/` keeps `modules/<id>.bin` (each shader as CreateShader got it, named by content), `pipelines.bin` (one checksummed record per pipeline that built, appended on first use) and keyed packs of driver/compiler output (`programs.pack` GL program binaries, `shaders.pack` DXBC; read on demand, only an index stays in memory). Vulkan also keeps `driver-<vendor>-<device>.bin` (VkPipelineCache data, used only when its header matches). At device creation the recorded pipelines are built in the background and held until CreatePipeline asks: Vulkan and D3D11 on up to 4 worker threads; GL and SDL GPU compile on workers and create driver objects on the render thread in 2 ms slices per frame. Off on CPU rasterizers, with `r_shaderCachePrebuild 0`, and capped by `DeviceDesc::maxPrebuiltPipelines`. Worker-thread logging goes through `ScopedDeferredLog`/`FlushDeferredLogs`.
- **Bugs found by the new tests and fixed:** a damaged record could parse into a pipeline under a key nothing asks for (ParsePipeline now accepts only canonical records); a cached DXBC or GL binary the runtime rejects failed the shader instead of rebuilding it (now rebuilt and replaced, `BlobPack::Replace`, last entry wins on reopen); a rejected `glProgramBinary` left `GL_INVALID_ENUM` set, which made the next `ReadBackbuffer` fail; failed pipelines and shaders were recorded and retried at every start; the Vulkan prebuild could put a module in the wrong stage from a damaged record; Vulkan and GL passed unchecked descriptions to the driver (sample count 3 or 64, depth or compressed formats as colour targets): `PipelineDescValid` now guards every backend and every prebuilt record; the GL program pack cost ~100 MB of heap (now read on demand: 858 -> 681-720 MB in game); `VertexLayout::strides`/`attributes` were uninitialized in a default `PipelineDesc` (garbage strides seen on Windows); old-format `*.spv` and crashed-write temporaries were never removed from `modules/`.
- **Tests:** `tests/rhi/pipeline_store_test` (GPU-free: formats under truncation, bit flips and 70,000 fuzzed records, wrong identities, duplicates, full disk via RLIMIT_FSIZE, read-only files, concurrent writers, claim races, deferred logging), `pipeline_cache_test <backend>` (record, prebuild and draw with pixel checks including constants, textures, two vertex streams, instancing and depth bias; damaged/missing/forged/poisoned cache files; requests during the prebuild; closing mid-prebuild; invalid descriptions), `pipeline_cache_failure_test` (Vulkan fault injection: cache creation, shader modules, pipelines, cache data, threads stalled in the driver). `tools/windows_rhi_tests.sh check` cross-builds them with MinGW and runs D3D11/D3D12 under Wine (links Wine-mono's SDL3.dll 3.4.14). `tools/coverage_report.py` reports gcov line/function/branch coverage (`--only` for selected functions, `--gcov` for MinGW).
- Exact results: `make -C tests check` 54 PASS; `make -C tests/rhi check` 19 PASS and `SDL_GPU=1 check` 16 PASS; Wine: store, D3D11, D3D12 PASS; ASan+UBSan+LSan (system-library leaks suppressed, `tests/rhi/lsan.supp`) and TSan (store) clean; `run_audit_tests.py --project` 0 findings. Line coverage of the cache code: `pipeline_store.cpp` 99.7% (the rest: a closing brace and a file-vanishing race), Vulkan 100%, OpenGL 100%, SDL GPU 93% (Metal-only MSL, D3D12-only and SDL-failure paths; D3D12 paths measured under Wine), D3D11 96%; every function 100%. Game (`zombie_theater`, `r_shaderWarming 1`): Vulkan prebuilt 3,110/3,110 in 0.65 s, 3,051 used, warm pass 1475 -> 534 ms; OpenGL 46 s -> 0.55 s warm pass, 2,813 prebuilt, the rest built by the game from saved binaries; no game pipeline refused by the new validation.

### 2026-12-01 - Menu slider crash, callback slot indexes, monitor choice, refresh rates, frame cap, memory census

- **Implemented and verified.** Dragging any menu slider (the Zombies field of view slider crashed at once, signal 11 at 0xb4) no longer crashes. `Scroll_Slider_ThumbFunc` read the captured item as `p[6]` of a pointer array: byte 24 of `scrollInfo_s` on 32-bit, byte 48 on 64-bit, which in the linked binary is the global `g_editItem` (null). The capture callbacks now take `void *` and read `scrollInfo_s::item`. `tests/runtime/linux_menu_slider_drag_test.py` drives a real thumb drag (pause menu, `bo1_uimouse moveslider`, `bo1_itemkey ... 200 hold`): the old code crashes with the same address, the new code moves `bo1_mod_fov` 65 -> 90.7 -> 120 and `cg_fov` follows.
- **Implemented and verified (audit).** New `tools/audit_fnptr_retype.py` (in `run_audit_tests.py`, fixture `fnptr_retype.cpp`): a constant slot index on a callback parameter that a function-pointer cast retypes. 81 sites in 25 functions; real 64-bit defects fixed with named members: `compare_sentient_sort` (`sentient_sort_t` = pointer + `fMetric`: the AI sight order compared the high half of the sentient pointer), `LiveStats_ComparePersonalBests`, `DynEnt_CompareEntities` (low 32 bits of `xModel`), the three `*FileNotFound` handlers (zeroed 8-byte slots 448-471 instead of `retryInfo`), `LB_CompareXUserStatsRowRanks`, and every `ownerID` read through `data[34]` (also `SV_GetBdUidFromFileInfo` and `SV_GetClientFromFileInfo`, which have no cast). Pointer-free elements are marked `audit:size-ok` with the reason. `Item_IsEditFieldDef` returns 0 for a null item.
- **Implemented and verified (nested KWin, two outputs).** Full screen goes to the display the game measured (the one at `vid_xpos`/`vid_ypos`, else the nearest). Wayland ignores window positions, so the window went to SDL's first output while the mode and refresh rate came from another monitor; when the window is not on the target, `SDL_SetWindowFullscreenMode` is given the target's desktop mode. With `vid_xpos 1300` the window went full screen on `Virtual-1`. On the user's desktop SDL reports the 60 Hz HDMI monitor as primary while KDE's priority 1 is the 240 Hz DP monitor, and (3, 22) lies in no display (the DP monitor starts at y 50).
- **Implemented.** The refresh rate list holds the monitor's rate plus the common lower rates (60, 75, 100, 120, 144, 165, 180, 200, 240, ...); the default is the monitor's rate (retail picked the lowest). Full screen is desktop full screen, so a lower rate paces frames. `com_maxfps` defaults to 0 = the chosen refresh rate; a saved retail default of 85 (about 90 FPS through the whole-millisecond limiter) is moved to 0 once (`bo1_maxfps_profile`). Verified: migration and dvar values in a nested run; not verified on a 240 Hz output.
- **Implemented and verified.** `rhi_stats [seconds]` prints the RHI's live objects, device memory, rings and the C heap. Headless NVIDIA, 5 min of combat from round 5: textures, buffers, device memory (512 MB), rings and descriptor pools flat; pipelines 271 -> 540 and shaders 328 -> 605 as new content appears (a cache; warming builds about 3,160); RSS 1.137 -> 1.174 GB. Windowed with dummy audio, 220 s: 1.14 -> 1.17 GB. No unbounded growth found.
- **Implemented and verified.** Shader warming is skipped on CPU rasterizers (`DeviceCaps::softwareRenderer`: Vulkan device type CPU, or a llvmpipe/softpipe/SwiftShader GL renderer). On llvmpipe warming JIT-compiled about 3,000 pipelines and was OOM-killed at the 6 GB cap in 27 s; now the same run stays at about 1.8 GB for 90 s.
- Exact results: `make -C tests check` exit 0 (49 PASS); the RHI suite under GCC ASan/UBSan with `-fno-sanitize=vptr` PASS (plain `check-san` still stops at the known `sdlgpu_layout_test` vptr link error); `tools/posix_build.py --syntax` with GCC and Clang in both configurations on the changed engine units: OK; `run_audit_tests.py`: 13 fixtures PASS; `run_audit_tests.py --project`: all 13 audits report 0 findings in Release and Debug.
### 2026-11-30 - Network field tables and the "never changes" server errors

- **Implemented and verified.** `Field loopSoundFade changed for archived eType Player Entity` was not a 64-bit offset defect. All rows of the 15 entity tables match `offsetof` in the 64-bit build (`entityState_s` holds no pointers), as do the archived writer's stride and offsets (`svEntity_s` is 360 bytes). A hardware watchpoint on `zombie_cod5_factory` showed map script calling `stoploopsound` with a fade time on the player while no loop sound played. `loopSoundFade` stayed at -250 with `loopSoundId` 0, because only an entity with a loop sound counts it back, so every archived frame differed from the baseline (168 errors in that run). The multiplayer tables mark the field as never changing; retail single-player's tables (`BlackOps.exe`, netfield list at .rdata 0x00A5DB08, 20-byte rows) do not.
- **Implemented and verified.** 32 rows in nine tables that retail single-player sends as changing now have change hint 0. The hint only controls this error; the encoding does not use it. `planeStateFields` has no retail counterpart and is unchanged. The zombie-mode actor table already overrode its one such row (`un3`).
- **Implemented and verified.** `Field faction changed for unarchived eType MG42 Entity` came from the `svc_baseline` write, which deltas each baseline against an all-zero state; two turrets on `zombie_theater` start with faction 2. That write no longer reports. Retail also marks turret faction as never changing, so the row is unchanged.
- **Implemented and verified (offsets).** Four rows still held 32-bit offsets: `killCamEntity`, `killCamTargetEntity` and `deltaTime` in `playerStateFields`, and `deltaTime` in `demoPlayerStateFields`. `objective_t` holds a pointer, so members after `objective[32]` moved by 256 bytes: these rows sent bytes from inside the objective array, and the three members were never sent. They now use `offsetof`. In the linked binary all 1,521 rows of the 22 static tables match the native names and offsets, and the sizes except the `clientStateFields` name and clan tag rows, which send four characters each by design.
- Exact results: `cmake --build build/linux-native --target BO1Zombies --parallel 12`, `make -C tests check` and `python3 tests/audit/run_audit_tests.py --project` passed; the three changed units pass `tools/posix_build.py --syntax` with Clang and GCC in both configurations. Headless, memory-capped runs of `zombie_cod5_factory`, `zombie_cod5_sumpf`, `zombie_coast`, `zombie_theater` and `zombie_cosmodrome` reached the active connection state, exited with status 0 and logged neither error. The other `Error:` lines on factory and theater match the runs from before the change.
- **Implemented but unverified.** Delivery of the three player-state members during killcam or demo playback, which no run exercised.

### 2026-11-30 - Zombies display modes, field of view, shadows, loading screens and load time

- **Implemented and verified.** Applying video settings no longer exits the game: `Material_UpdatePicmipSingle`, `R_FreeLostImage`/`R_RebuildLostImage` and `UI` weapon preloading read asset members through 32-bit offsets. The front-end TV text survives a renderer restart, and the Graphics API menu row restarts into the chosen backend.
- **Implemented and verified.** A new profile and "Default System Settings" start full screen at the desktop resolution. The shipped `configure_mp.csv` set `r_mode` to 1024x768 for any GPU it does not list; its `r_mode` column is now ignored. `R_EnumDisplayModes` adds the desktop resolution and `r_fullscreen` defaults to 1.
- **Implemented and verified.** Zombies `cg_fov` is no longer cheat protected, typed or bound values persist in `bo1_mod_fov`, a console line naming a command or dvar runs without a slash, and the graphics menu has a 65-120 field of view slider.
- **Implemented and verified (Vulkan).** Shadow maps are sampled with a depth comparison (translator variants plus compare samplers in every backend), new render targets are cleared (Vulkan, OpenGL), Vulkan descriptor pools grow instead of dropping draws, and two validation errors (null vertex buffer, missing point size) are gone. With game time frozen, static world pixels no longer change between frames.
- **Implemented and verified.** Missing `loadscreen_*` art draws black instead of the checkerboard, and the Zombies connect menu omits the multiplayer tip box that showed `MENU_INTEL`.
- **Implemented and verified.** Compiled Vulkan shaders are cached in `<fs_homepath>/shader_cache`, and a cache hit no longer reruns the SPIR-V validator (4.6 s per map; the stored source comparison and checksum remain). Shader warming on `zombie_theater` (RTX 5070): 14.2 s before, 2.3 s on a later load. With both the shader cache and the driver cache empty it takes 53 s, mostly driver pipeline compilation. One map's cache is about 113 MB.
- Game runs used a private virtual KWin session at 2560x1440 with dummy audio, a throwaway profile and a systemd memory cap. Checked: fresh profile, "Default System Settings", menu changes to 800x600, 1920x1080, 2560x1440 and 3840x2160 (full screen and windowed), in-map `vid_restart` to windowed and back, the pause-menu slider (65 to 107), and map load and quit-to-menu screens. Software Vulkan (llvmpipe) grew past 6 GB while warming shaders; do not run the game on it without a memory cap.
- Exact results: `make -C tests check`, `check-tsan`, `python3 tests/audit/run_audit_tests.py --project`: PASS. `python3 tools/posix_build.py --cc gcc --syntax`: 1255/1255. `tests/runtime/linux_renderer_restart_test.py` with `SDL_VIDEO_DRIVER=wayland`: PASS. `dxso_corpus_test` over 6523 shaders, with and without depth comparison: 0 invalid GLSL Vulkan, GLSL 3.30 or HLSL. `rhi_d3d11.cpp` passes a MinGW syntax check.
- `make -C tests check-san`: the non-RHI suites pass; `sdlgpu_layout_test` fails to link under UBSan's vptr check (glslang has no RTTI). The RHI suite passes with `-fno-sanitize=vptr` added.
- `check-validation` under the offscreen driver stops in `check-menu` (no offscreen OpenGL surface). `check check-sdl` offscreen and `check-menu` on nested Wayland both pass under the validation layer with no messages. `SDL_GPU=1` window tests pass on nested Wayland but not offscreen. Native `device_lifecycle_test vulkan-sdl` times out acquiring an image for its hidden window on nested Wayland and passes offscreen.
- **Implemented but unverified.** Depth comparison on Direct3D 11 at run time and on Metal (MSL is not compiled on this host); desktop pixel density other than 1.
- Not changed: automatic aspect ratio still knows only 4:3, 16:10 and 16:9, and video mode rows stay greyed during a solo game.
- Observed, not investigated: the server log repeats `Field loopSoundFade changed for archived eType` errors, possibly a 64-bit archived-snapshot defect. Next actionable item.

### 2026-11-29 - Script mover scale

- **Implemented and verified.** The single-player script table in `src/game_sp/g_scr_sp_entity.cpp` exposes `SetScale` for script models. `src/qcommon/script_mover_scale.h` encodes a positive uniform factor with eight fractional bits and uses zero for default size. `src/qcommon/sv_msg_write.cpp` carries the existing mover scale field in the live single-player snapshot list. `src/cgame_mp/cg_ents_mp.cpp` applies the decoded factor through the static model render path. The standalone layout test covers initial size, fractional scale, full-size reset and invalid values. GCC ASan and UBSan passed the fixture.
- An original script fixture used `codespawn`, `setmodel` and `setscale(3.0)` in a staged Linux run. It logged success, the client entered gameplay, and the process exited with status 0. Static model scale reached the live application path. Pixel-level scale comparison, skinned geometry, collision scaling and demos remain open.
- The Arcade smoke run advanced past `SetScale` and reported `objective_set3d` as an unresolved function. The level never reached an active server state. Next actionable item is to establish the objective-to-HUD interface and exercise it with an original fixture.
- The final Clang and GCC builds linked. The fast CTest suite passed 37/37, `make -C tests check` passed, and `make -C tests/zone check-zones` loaded all 158 staged zones. The zone tool still reports heuristic pointer warnings. The strict narrowing scan remains at 912 diagnostics in 228 translation units.

### 2026-11-29 - Map config strings, compiled script loading and CPU affinity

- **Implemented and verified.** `src/universal/com_constantconfigstrings.cpp` clears the multiplayer constant table for single-player maps. Both the server and client call the same selector with the map name used in the game-state message. `tests/layout/configstrings_test.cpp` verifies multiplayer table use, transitions to single-player, and cleanup after a missing table. A software OpenGL run reached `CL_InitCGame` and a running `zombie_theater`. Neither map smoke run requested the absent multiplayer `configStrings_pc_*_tdm.csv` asset. Arcade still stopped at the unresolved `SetScale` script method.
- **Implemented and verified.** `src/clientscript/cscr_parser.cpp` and `src/clientscript/cscr_compression.h` check the stored compressed size, decoded length, zlib result and text terminator. The parser bounds plain raw-file text and diagnostic buffers. `Scr_CopyFormattedLine` preserves the byte before the destination on empty input. The zlib fixture verifies valid and empty scripts, short headers, bad lengths and a failed checksum. Software OpenGL map runs loaded and parsed the staged scripts. The debugger allocation uses native class alignment and a checked allocation size. Debugger window behavior remains unverified.
- **Implemented and verified.** `src/qcommon/threads.cpp` reads CPU masks at native width and retains the original affinity restriction on larger CPU sets. It validates the worker context and clears its registration after a failed creation so it can retry. `tests/layout/thread_affinity_test.cpp` reproduced the lost upper bits and verifies sparse masks, query failure, invalid contexts and retry behavior.
- `cmake --build build/linux-native` and `cmake --build build/linux-gcc-check` linked. `ctest --test-dir build/linux-ctest -LE slow --output-on-failure` passed 37/37 and `make -C tests/rhi check check-sdl check-menu` passed. The hunk, script source, config-string, affinity and Win32 bridge fixtures passed GCC ASan and UBSan with leak detection disabled. The Win32 bridge passed TSan.
- `python3 tools/posix_build.py --syntax --limit 0 --show -j 8 -- -Werror=shorten-64-to-32` reports 912 diagnostics in 228 of 1,255 units. The check passes for `src/qcommon/threads.cpp`, `src/clientscript/cscr_parser.cpp`, `src/universal/com_memory.cpp`, `src/win32/win_main.cpp` and `src/win32/win_shared.cpp`.
- **Externally blocked.** MinGW cross-links the Windows x64 Direct3D tests. Wine stopped all six before execution. GE-Proton11-14 stopped the D3D11 and D3D12 device tests at the same `wineserver: bind: Operation not permitted` error. Actual Direct3D results and physical desktop, audio and controller checks remain open.

### 2026-11-29 - Hunk allocation, file completion and SDL focus

- **Implemented and verified.** `src/universal/com_memory.cpp` uses the native `VirtualQuery` structure size, counts committed and reserved regions by allocation, and accounts for successful commit, decommit and release operations. Hunk allocation checks size and alignment before moving either cursor. Temporary cleanup keeps shared pages committed until both arenas release them. The memory-touch routine now covers both permanent arenas. `tests/layout/hunk_memory_test.cpp` reproduces the previous accounting and memory-touch omissions and checks page transitions, allocation failures, shared-page lifetime and continued allocation after a rejected request.
- **Implemented and verified.** `src/platform/posix/win32_file.cpp` queues callbacks for completed `ReadFileEx` requests, including EOF, and rejects invalid submissions before they can reach the completion queue. Delete-on-close retains a descriptor for the original parent directory and checks the stored entry identity before unlinking. Known-folder creation verifies that existing path components are directories. `tests/platform/win32_compat_test.cpp` covers all three paths.
- **Implemented and verified.** `src/platform/posix/sys_render_window_sdl.cpp` submits focus and minimize transitions in SDL event order. `src/win32/win_main.cpp` dispatches them on the main thread, including when it pumps events during loading. The SDL event fixture checks a sequence of focus, minimize and restore transitions. The Linux runtime fixture verifies fullscreen, resize, backend changes, fallback and screenshots on software OpenGL and Vulkan.
- **Implemented and verified.** `src/win32/win_shared.cpp` initializes the elapsed clock once and bounds clipboard reads to the console field capacity. Pasted plain text filters control bytes, so embedded control keys cannot issue editor commands or recursively trigger another paste. The platform regression exercises multiline, oversized and empty first-line clipboard contents.
- **Implemented but unverified at runtime.** The headless hitch watchdog uses atomic frame sequence and timestamp fields in `src/win32/win_main.cpp`. Clang and GCC built this path.
- `cmake --build build/linux-native` and `cmake --build build/linux-gcc-check` linked. `ctest --test-dir build/linux-ctest -LE slow --output-on-failure` passed all 35 tests. The project audit passed all 12 audits in Release and Debug. The narrowing check passes for `com_memory.cpp`, `win_main.cpp`, `win_shared.cpp` and `win32_file.cpp`.
- The software OpenGL map smoke run reached a running `zombie_theater` and exited with status 0. The `zombietron` smoke run reproduced the unresolved `SetScale` method and missing resources. A case-insensitive search for null-terminated asset names across all 158 decompressed staged fastfiles found no `maps/gametypes/tdm.gsc`, `maps/gametypes/tdm`, or either map's `configStrings_pc_*_tdm.csv`. `common_mp.ff` contains the string `mp/gridPointsTable.csv`. Asset type and registration remain unverified.
- **Externally blocked.** `cmake --build build/windows-directx` completed. The six `ctest --test-dir build/windows-directx -R direct3d --output-on-failure` cases stopped at `wineserver: bind: Operation not permitted`. Physical display, GPU, audio and controller checks require their devices. The engine-wide warning audit, runtime save verification and worker shutdown review remain open.

### 2026-11-29 - Thread and audio lifecycle, archive reads and texture budget

- **Implemented and verified.** `src/platform/posix/win32_kernel.cpp` retains a mutex reference for its owner, abandons held mutexes when a native or POSIX thread exits, and retains the original timeout when a condition-variable wait receives a signal. Reusing a TLS index clears the previous value in every thread. `CreateThread` rejects oversized stack requests and publishes the thread ID before returning. The corresponding `tests/platform/win32_compat_test.cpp` regressions reproduced the failures before the fixes.
- **Implemented and verified.** `src/platform/posix/win32_file.cpp` keys case-insensitive lookups to directory identity, keeps the stream position after an out-of-range 32-bit seek, and validates positioned file I/O before converting offsets. `src/platform/posix/win32_system.cpp` keeps queried regions inside the original virtual allocation when Linux merges adjacent mappings. Tests use two same-timestamp directories, a sparse file, and adjacent native reservations.
- **Implemented and verified.** `src/qcommon/unzip.cpp` rejects a deflate stream that ends earlier than its declared uncompressed size and checks for a destination before inflating. `tests/layout/zlib_stream_test.cpp` exercises both cases alongside the existing stored and deflated ZIP fixtures. `make -C tests/zone check-zones` loaded 158/158 local zone files. The zone harness still reports heuristic pointer warnings.
- **Implemented and verified.** `src/gfx_d3d/r_streamalloc.cpp` checks texture budgets with 64-bit arithmetic and recognizes the maximum-priority float sentinel. `tests/layout/stream_alloc_test.cpp` covers the budget limit and the forced-texture eviction rule. The ZIP and streaming tests pass with GCC ASan and UBSan.
- **Implemented and verified.** `src/sound/xaudio2_soft.cpp` discards queued samples when the mastering voice is destroyed and reuses the mixer thread when the replacement voice opens. It rejects NaN pitch ratios and treats nonfinite float samples as silence. `tests/sound/xaudio2_soft_test.cpp` covers manual-clock playback, realtime playback through SDL's dummy driver, and mastering-voice recreation across formats.
- **Implemented and verified.** `tl/tl_system.cpp` uses native structures for the memory query. Its default file reader builds paths inside a bounded array, rejects sizes the legacy file interface cannot represent, and checks for complete reads. The platform fixture checks prefixed paths, already-prefixed paths, and rejection of an oversized name and a sparse file above 4 GiB.
- `python3 tests/runtime/linux_renderer_restart_test.py` passed on software OpenGL and Vulkan with the staged asset install. It exercised fullscreen, resizing, renderer restarts and screenshots. `make -C tests/rhi check-validation` passed in native and SDL GPU configurations. The synchronization validation control reported the expected hazard.
- The Linux Clang and GCC targets linked. `ctest --test-dir build/linux-ctest -LE slow --output-on-failure` passed 34 tests, and the separate `audit-project` test passed. `python3 tools/posix_build.py --syntax --limit 0 --show -j 10 -- -Werror=shorten-64-to-32` reported 960 diagnostics across 240 units. `tl/tl_system.cpp` now passes that warning check.
- `tools/play_zombies.sh zombie_theater +set bo1_autoquit 55000 +set r_rhi opengl +set com_maxfps 35` reached a running map and exited normally on software OpenGL. It still reported unresolved stringtables and material techniques.
- **Externally blocked.** `cmake --build build/windows-directx` completed. `ctest --test-dir build/windows-directx -R direct3d --output-on-failure` could not start any of the six Windows tests. Wine and GE-Proton both failed to bind the server socket. This environment provides no desktop GPU, audio or controller devices.
- `zombietron` still reports the unresolved `SetScale` script function and missing asset references. A scan of all 57 staged IWD archives found no entry for `maps/gametypes/tdm.gsc` or the two reported map configuration CSVs. Those files also have no loose copies in the staged `main/` directory. This catalog check does not inspect fastfiles for those names.

### 2026-11-29 - Renderer restart during video playback, memory and filesystem bounds

- **Implemented and verified.** A fullscreen transition could encounter an open video decoder before its worker had initialized the frame planes, causing a `0 x 0` texture allocation. `src/gfx_d3d/r_cinematic.cpp` finishes the current frame job before releasing display resources and services the worker's render queue during the wait. Shutdown also closes the clip after the job finishes. `python3 tests/runtime/linux_renderer_restart_test.py` reproduced the crash before the fix and passed three consecutive runs afterward with the software drivers. The check covers fullscreen and windowed transitions, a custom resolution, OpenGL and Vulkan restarts, backend fallback, and screenshots.
- **Implemented and verified.** `src/platform/posix/win32_system.cpp` bounds virtual page ranges and allocation sizes before modifying memory, rejects a fixed address that rounds to zero, and returns the rounded base callers can release. `src/platform/posix/win32_file.cpp` detects identical files by device and inode before copying. `make -C tests/platform check` passed with 293 checks. It also passed with GCC ASan and UBSan using `ASAN_OPTIONS=detect_leaks=0` and with GCC TSan. LeakSanitizer could not run in this environment.
- **Implemented and verified.** `src/qcommon/unzip.cpp` checks archive offsets before passing them to the signed seek interface. `src/universal/com_files.cpp` bounds path and formatted output lengths and checks suffixes without reading before a short filename. `src/sound/snd_driver_xaudio2.h` decodes its packed 32-bit voice context explicitly. The synthetic ZIP and path fixtures passed in CTest and under ASan and UBSan. `make -C tests/zone check-zones` loaded all 158 files. The harness still reports heuristic pointer warnings, which require separate verification.
- **Implemented and verified.** `src/gfx_rhi/rhi_common.cpp` computes texture sizes with wide intermediate arithmetic, and `src/gfx_d3d/r_device.cpp` rejects staging layouts that exceed its 32-bit byte limit. `tests/rhi/r_device_test.cpp` checks boundary arithmetic and rendered sampler output. `make -C tests/rhi check check-sdl check-menu check-stress` passed on the software drivers. The SDL GPU Vulkan route passed `check check-stress` and `check-sdl check-menu check-sdl-gpu` using the same Vulkan ICD. The sampling checks also passed on the Mesa OpenGL 3.3 path.
- **Implemented and verified.** `tests/layout/crt_semantics_test.cpp` checks the existing SSE conversion helpers against scalar rounding under Clang and GCC, including positive and negative ties, adjacent values, signed boundaries, NaN and infinity.
- Linux Clang and GCC builds link. The fast Linux CTest suite passes 33/33. `python3 tools/posix_build.py --syntax --limit 0 --show -j 12 -- -Werror=shorten-64-to-32` reports 963 conversion diagnostics in 241 units. Other compiler diagnostics, asset references and runtime paths remain open.
- `python3 tools/posix_build.py --syntax --config debug -j 8` passed for all 1,255 translation units. `python3 tests/audit/run_audit_tests.py --project` passed all 12 fixtures and found no violations in the 12 project audits under both Release and Debug.
- A byte-for-byte comparison matched all 265 source archives, fastfiles and cinematics to their staged copies. The source installation has no `en_patch_ui.ff` or `patch_ui.ff`, both of which the frontend probes on restart. Asset resolution beyond staging remains open.
- `tools/play_zombies.sh zombie_theater +set bo1_autoquit 55000 +set r_rhi opengl +set com_maxfps 35` reached a running level and exited successfully on software OpenGL. The run still reported missing stringtables and material techniques. The same smoke check for `zombietron` reproduced the unknown script function `SetScale` and a missing `maps/gametypes/tdm.gsc` resource.
- **Externally blocked.** `cmake --build build/windows-directx` cross-links the updated Windows x64 renderer tests. The six `ctest --test-dir build/windows-directx -R direct3d` cases stop before execution because Wine cannot bind its server socket. Physical GPU, compositor and audio or input hardware checks also require access outside the current test environment.

### 2026-11-28 - Media decoding, presentation recovery and file catalogs

- **Implemented and verified.** The Linux cinematic player uses FFmpeg for
  Bink 1 video and SDL for the first selected audio track. A frontend clip
  decoded during startup. The standalone tests exercised looping, pause,
  resume, stereo PCM capture, an invalid frame, and recovery when audio
  stops arriving. An original fixture checked the Y, U, V and alpha planes
  at 15×17 pixels and confirmed that the stopped decoder was reaped.
- **Implemented and verified.** The software XAudio2 mixer decodes WMA2 xWMA
  clips on a background worker. The PCM fixture matches a reference decode
  on both initial and repeated playback. A Linux gameplay run submitted
  clips through the same fallback. Other WMA variants and fragmented WMA
  buffers remain unsupported.
- **Implemented and verified.** Vulkan swapchain acquisition uses a bounded
  timeout. An injected timeout skips drawing for one frame and the renderer
  recovers on the next frame. The Linux runtime passed the custom resolution,
  fullscreen round trip, backend restart and screenshot checks. The SDL GPU
  Vulkan suite passed with validation enabled.
- **Implemented and verified.** ZIP catalogs retain usable filenames through
  the 255-byte virtual filesystem limit. An oversized name leaves subsequent
  members usable, and a damaged central directory fails before any partial
  catalog is published. Long paths and case-insensitive wildcard queries are
  covered. The native frontend listed both an asset from a staged archive
  and a temporary loose file.
- **Partially implemented.** POSIX socket errors produce readable system
  messages, terminal bind failures stop retries, and native socket handles
  are preserved. The isolated bridge test passes. UDP runtime testing
  requires an environment that permits sockets.
- The Linux executable builds with Clang and GCC. The Windows x64 RHI tests
  cross-link. Archive and media regression tests passed under AddressSanitizer
  and UndefinedBehaviorSanitizer. The software mixer and xWMA fixture passed
  under ThreadSanitizer. The fastfile harness passed 158 of 158 files and
  retains its heuristic pointer warnings.
- **Open.** Native desktop compositor and device checks require access to
  those systems. Some runtime material, image, effect and script references
  are still unresolved. Successful media playback and fastfile stream checks
  cover individual paths through the asset pipeline.

### 2026-11-28 - Linux display settings and archive reads

- **Implemented and verified.** The SDL window requests desktop fullscreen
  after it is shown. In-place graphics changes preserve a window's manually
  resized bounds through fullscreen and back. Changing `r_customMode` applies
  the new render resolution on `vid_restart`. The SDL fixture covers saved
  fullscreen at startup, switching back to windowed mode, changing the window
  size and pointer alignment. The runtime test checks 640×480 and 800×600
  screenshot dimensions, backend restarts and backend recovery.
- **Implemented and verified.** Window presentation and pointer mapping use the
  drawable's pixel dimensions. The RHI keeps the presentation rectangle valid
  at one pixel. OpenGL avoids swapping a minimized or zero-size drawable.
  Vulkan rechecks drawable size even when the surface accepts the old swapchain.
  Native Vulkan, OpenGL and the SDL GPU Vulkan route passed the offscreen RHI
  window tests. Desktop Wayland and X11 connections were denied in this run.
- **Implemented and verified.** ZIP archives can seek forward, rewind and
  reach EOF in deflated and stored entries. A failed seek reaches the streamed
  audio caller before it reads from the old position. Cloned archive handles
  select their own member. The synthetic ZIP regression passes with ASan and
  UBSan, with LeakSanitizer disabled because its process inspection is blocked.
- **Implemented and verified.** File length queries preserve the original
  stream position and report an error if the result exceeds the engine's
  signed integer limit. A sparse-file fixture exercised `INT_MAX` and
  4 GiB plus 17 bytes. Whole-file asset reads reject short reads.
- **Implemented and verified.** Asset lookup handles a missing registry entry
  without constructing a member pointer from null. Vision lookup recognizes
  the configuration value's format before constructing an asset name. The
  Linux runtime test covers the previously malformed path.
- There are 266 staged files matching the source path and size inventory.
  All 158 fastfiles passed the stream-consumption and block-size checks.
  The fastfile harness reports its existing heuristic pointer warnings.
  Clang and GCC built the Linux executable. All 28 CTest cases passed,
  including the full translation-unit audits in Debug and Release. The
  fast cases and targeted audits were rerun as the batch landed.
  The dependency-free, OpenGL-only and Vulkan-only CMake configurations
  passed their respective suites. Forty-eight offscreen lifecycle runs passed
  across Vulkan and OpenGL with the Vulkan validation layer enabled. The
  native executable reached gameplay and exited cleanly in Kino under OpenGL
  and in Five under Vulkan with fullscreen enabled.
- **Open.** Startup still reports unresolved material, image, effect and
  script references. Cinematic playback requires a compatible decoder and
  the software mixer still rejects xWMA.
  FFmpeg's development packages are absent and the package download failed
  DNS resolution. The Windows x64 Direct3D tests cross-link. Wine cannot bind
  its server socket here, so Direct3D execution remains unverified.

### 2026-11-26 - Windows x64 Direct3D renderers

- **Implemented but unverified at runtime.** The native Direct3D 11 backend
  includes COM-managed buffers and textures, HLSL shader compilation, pipeline
  state, render pass clears, draws and resolves, staging readback, queries, and
  a DXGI swap chain with a retained backbuffer. The SDL window provider now
  supplies its HWND and handles presentation separately from the render size.
- Direct3D 11 and 12 reuse the translated packed-vertex and legacy texture
  format handling. The shader test passes glslang HLSL parsing and checks the
  native D3D11 resource registers and SDL D3D12 register spaces.
- MinGW-w64 builds and links the Windows x64 renderer, SDL graphics menu and
  test executables. CTest enumerates six D3D11/D3D12 tests covering direct
  rendering, headless lifecycle and hidden-window presentation. The SDL3
  import library was generated from a local Windows SDL3 DLL's exports.
- **Externally blocked.** The six Direct3D CTest cases all stop during Wine
  startup with `wineserver: bind: Operation not permitted`. Both explicit
  Proton test invocations terminate with `Bad system call`. Neither runtime
  reaches device creation in this environment.

### 2026-11-26 - Renderer restart, resource lifetime and portable runtime checks

- **Implemented and verified.** Linux `vid_restart` can switch the graphics API from
  the front end. Full device destruction unloaded the code fastfiles and freed the
  render command buffers and cinematic state. The restart now rebuilds those
  resources, publishes completed graphics zones before material lookup, and reloads
  the front end through the startup path. The active-map restriction remains in place.
  A stress session alternated OpenGL and Vulkan six times, then loaded Kino and
  captured a JPEG. The repeatable runtime test also checks recovery from an unsupported
  backend request. Run it against a staged Linux build with
  `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json LIBGL_ALWAYS_SOFTWARE=1 python3 tests/runtime/linux_renderer_restart_test.py`.
- **Implemented and verified.** Windowed native Vulkan uses an owned backbuffer when
  readback after presentation is requested. Windowed JPEG and TGA captures decoded at
  640×480 on native Vulkan and OpenGL. A simulated lack of D24S8 exercises native
  D32S8 selection for the engine's depth/stencil attachments.
- **Implemented and verified.** Native Vulkan initialization unwinds partial resources
  and rejects failed required operations. Linear and optimal image allocations use
  separate memory pages. Timestamp queries retire only after the associated frame
  completes. Tests inject Vulkan allocation, creation and binding failures, verify
  cleanup and retries, and fill and recycle the timestamp pool. Khronos validation
  reports zero messages across 21 native Vulkan suites and 20 SDL GPU suites on lavapipe.
- **Implemented and verified.** SDL GPU rejects shaders with vertex sampler indices
  outside its bindable range. An oversized uniform upload used to replace valid state
  and suppress the next draw. The triangle regression now renders with a value from the
  final vector in a 4 KiB uniform slot after attempting an invalid upload.
- **Implemented and verified.** Loose physics presets use native field offsets and
  allocation sizes, validate file lengths and reject malformed records. The standalone
  tests passed ASan and UBSan on GCC with leak detection disabled. The POSIX file API
  passed the sparse-file seek and size regression above 4 GiB.
- **Implemented and verified.** The physical memory arena uses native allocation
  entries during release. Reclamation accounts for low and high arena offsets in
  their respective directions, and the cumulative byte counter no longer wraps
  at 2 GiB. The release regression passes on both arenas. A repeated renderer
  restart and map boot verified increasing, nonnegative totals.
- **Implemented and verified.** SDL pointer events use the displayed picture's
  letterbox geometry. The SDL bridge test covers key, text, wheel, button and window
  event ordering. The virtual-controller suite verifies slot stability on reconnect.
  PCM tests exercise oversized requests and repeated simultaneous playback and capture.
- `cmake --build build/linux-native --target BO1Zombies --parallel 8` and
  the GCC native target build successfully. `make -C tests check` and the
  root CTest fast suite (26/26) pass. The
  full project audit ran 12 detectors in Debug and Release with zero findings
  for their covered patterns. Ten Linux RHI CMake configurations and the Windows
  x64 MinGW null backend build pass. Python audit fixtures use the `fork` start
  method because the sandbox blocks the default forkserver socket.
- The SDL GPU backend translation unit also compiles for Windows x64 with MinGW.
  This covers its D3D shader compilation code at compile time. Linking against SDL
  and executing on a Windows graphics device remain open.
- **Implemented and verified.** `bo1_frameperf` now passes the correct types for its
  32-bit counters on LP64 and bounds-checks the initial render-history lookup.
  The pre-fix JSON showed server frame counts in the trillions. Both 36-second Kino
  runs at 640×480 produced six valid report windows. The last Vulkan window measured
  158.24 ms median CPU frame interval and 130.89 ms median GPU time. OpenGL measured
  179.13 ms and 176.00 ms on the same host. These are software-driver smoke measurements.
- **Externally blocked.** At the time of this batch, the independent D3D11 implementation
  was still open. The Windows x64 Direct3D follow-up above records the current status.
  FFmpeg decoded local samples separately in this batch. The 2026-11-28 entry
  records integration and playback through the Linux frontend.

### 2026-11-26 - Linux loading artwork, display and audio verification

- **Implemented and verified.** The connect menu used the `$levelbriefing`
  placeholder for its background without resolving it to the current map's
  artwork. `src/ui/ui_shared.cpp` now resolves it in both background draw
  paths using the material selected by `UI_SetLoadingScreenMaterial`.
  A map without loading artwork uses the menu's fill color.
- An offscreen capture reproduced the checkerboard in Kino der Toten before
  the fix. After rebuilding with
  `cmake --build build/linux-native --target BO1Zombies --parallel 8`, captures
  from `tools/play_zombies.sh zombie_theater` and
  `tools/play_zombies.sh zombie_pentagon` showed each map's artwork, tips and
  progress bar. Both runs reached gameplay and exited with status 0.
- A saved `r_fullscreen 1` started in fullscreen on SDL's offscreen driver.
  Switching to windowed mode and back through `vid_restart` moved the window
  from 1024×768 to 800×600 and back. The SDL window exposed the resizable
  flag in windowed mode. Desktop fullscreen and maximize were observed in
  the preceding private KDE run. The sandbox blocked repeating that run.
- A 48 kHz stereo recording from SDL's disk audio driver confirmed that the
  rebuilt executable sends audio on both channels after Kino's scripted
  intro fade. The recorded segment peaked at −35.1 dBFS with the quiet
  listening preset. `make -C tests/sound check` passed all 4,995 checks.
  The mixer still reports unsupported xWMA clips (format tag `0x161`).
- `make -C tests check` passed with Python multiprocessing using `fork`
  for the audit fixtures because the sandbox denied the default forkserver
  socket. Both `make -C tests/rhi check check-sdl check-menu` and its
  `SDL_GPU=1` variant passed on software rendering.

### 2026-11-26 - direct RHI conversion and reflection-probe regression

- The engine uses the portable device and resource interfaces directly. The
  Linux build links `librhi.a`, and CMake installs only `bin/BO1Zombies`.
  `./run.sh linux` stages the local game data for testing and play.
- The first direct-RHI build enabled mipmapped cubemaps. The removed adapter's
  capability flags previously limited packed reflection probes to their base
  level. In Der Riese, the same materials, shaders and base-level probe data
  produced flatter metal reflections when the shader could sample the extra
  levels. The engine's cubemap loader now keeps its base-level behavior.
  Lossless Vulkan/llvmpipe captures at 800×600 match 98.55% of the RGB channel
  values in the 103×145 teleporter crop. The mean absolute difference dropped
  from 3.34 to 0.017 on the 0–255 scale.
- SDL GPU pipelines assign consecutive buffer slots to the streams their
  attributes use. The missing-input draw used a fallback buffer in stream 7
  and triggered six Vulkan validation messages for null slots in the gap.
  `r_device_test` still reads the expected fallback value after compacting the
  bindings. The native and SDL GPU `check-validation` runs each passed 20
  suites with zero validation messages on llvmpipe.
- A clean Clang Release configuration built the complete Linux executable and
  standalone CTest targets. Existing warnings outside the changed code remain
  open. The sandbox exposes software rendering for this batch.
- Depth is written only while the depth test is on, as materials expect (the
  OpenGL backend would otherwise write with the test off). The unused
  lost-device and focus-loss test dvars and the lost-device quit path are gone.
  `_Dvar_RegisterLinearRGB` / `_Dvar_RegisterColorXYZ` take floats (they
  received `r_materialXYZ`'s floats as integers).

**Full screen** (**Implemented and verified** on X11 inside a headless
gamescope; **Implemented but unverified** on a desktop Wayland compositor)

- Defect: with full screen on, the picture did not fill the screen. The window
  took the screen's size while Vulkan and SDL GPU drew 1:1 at `r_mode`, leaving
  a small picture in a corner or a black screen. The launcher also passed
  `+set r_fullscreen 0`, discarding the saved choice at every start.
- Fix: the back buffer keeps the requested size and presentation scales it to
  the window (Vulkan now draws offscreen when the sizes differ; SDL GPU no
  longer resizes its back buffer to the window; OpenGL already scaled). Full
  screen and borderless both cover the screen at the desktop's display mode, the
  menu cursor is mapped to picture coordinates, and `tools/play_zombies.sh`
  keeps the saved setting. `r_displayRefresh` no longer changes anything in full
  screen. Regression check: `device_lifecycle_test` requires the back buffer to
  keep the requested size when the window differs.

**Verification, NVIDIA RTX 5070** (every command from the repository root;
game runs headless or inside `gamescope --backend headless`, throwaway
`XDG_DATA_HOME`)

- Before the full-screen change: `posix_build.py --syntax` 1252 / 1252 units in
  clang and gcc, Release and Debug; `make -C tests check`, `check-san`,
  `check-tsan` PASS; all ten maps and the front end exit 0 on Vulkan with both
  compilers; the front end, Kino, Der Riese and Moon exit 0 on OpenGL; the
  windowed client with sound played three maps.
- Final tree: clang and gcc builds; changed engine units rescanned in all four
  configurations; `run_audit_tests.py --project` 36 / 36 PASS;
  `make -C tests check` PASS; CTest 17 / 17;
  `make -C tests/rhi check check-sdl check-menu check-validation` PASS, 20
  suites, 0 validation messages (offscreen); the same on X11 (Vulkan and SDL
  GPU) and on Wayland (SDL GPU) inside gamescope with its Vulkan layer disabled
  (`ENABLE_GAMESCOPE_WSI=0`); front end, Kino, Der Riese, Moon on Vulkan and
  front end, Kino on OpenGL exit 0.
- Der Riese, old D3D9-layer binary against the direct renderer, lossless
  captures 16 s in: static scenery differs by 0.035 on the 0-255 scale (mean).
  Larger differences in other map captures come from random characters and spawn
  points, effects and intro timing.
- Full screen on X11: start in full screen, windowed, 1080p, borderless, back to
  full screen and a map all fill the 2560x1440 output (the old binary showed
  black or a corner image). On gamescope's Wayland server the new and old
  binaries both reach the game about 45 s after a map load and gamescope itself
  fits the picture to the output.
- **Known defect (predates this batch):** `device_lifecycle_test vulkan-sdl`
  hangs on gamescope's Wayland server, with the old backend too, so the native
  Vulkan window suite has no result on gamescope's compositor. Windowed screenshot
  readback and the loading-screen checkerboard were fixed in the follow-up batches above.
- D24S8 originally had no substitute on Vulkan. The following batch verified the
  D32S8 fallback with injected format capabilities. Native AMD verification is open.
- **Not implemented:** a Windows build of the direct renderer; the root
  `CMakeLists.txt` Windows branch still describes the 32-bit Direct3D 9 target.

### 2026-11-25 (evening) - hardware runtime defects: lighting, crashes, audio

Environment: NVIDIA RTX 5070, native Vulkan. Two kinds of run, both with a throwaway
`XDG_DATA_HOME`: the headless client (`+set bo1_headless 1 +set bo1_headless_client 1`,
offscreen, no sound) and the ordinary windowed client inside `gamescope --backend headless`
with `SDL_AUDIODRIVER=dummy`, driven through stdin, under gdb.

**Defects reproduced, root causes and fixes** (**Implemented and verified** unless noted)

1. `make -C tests check` aborted with `std::bad_alloc` in `dx_caps_test`: its engine-flag
   objects had no header dependencies and were stale. `tests/rhi/Makefile` tracks them.
2. Static models drew black: `D3D9VolumeTexture::UnlockBox` freed the CPU copy, so the next
   lock of the model lighting atlas uploaded zeros over every earlier entry. The copy is kept.
   Test: `CheckVolumeRelock` in `tests/rhi/d3d9_front_test.cpp` (failed on null, Vulkan, GL).
3. Startup froze when stdin was a terminal, pipe or socket (`Sys_ConsoleInput` blocked in
   `read`; nothing ever made stdin non-blocking). The reader polls first
   (`src/platform/posix/console_input.cpp`). Test: `tests/platform/console_input_test.cpp`.
   Console lines also lost their last character (`I_strncpyz` size in `win_main.cpp`).
4. The GCC build segfaulted on every map in the sun shadow pass: `movdqa` on a `float[4]`
   read as `float4`, at a field the 64-bit layout moved off a 16-byte boundary. New audit
   `tools/audit_overaligned_cast.py` (60 findings after excluding downcasts, now 0). Several
   sites were also broken decompiled stack aliases (boat force points, ragdoll hang point).
   Related: `Z_Malloc` returned 4-byte aligned blocks (164-byte header, now 176).
5. Shooting static models asserted: the mark point pool bounds were 32-bit byte sizes.
6. Quitting after menu -> map asserted in `SL_CheckLeaks`: `G_ShutdownGame` tested the level
   type with `sv_mapname` already naming the next map, so the front end kept its strings.
7. A graphics API chosen in the options menu was not saved when it was the only change
   (latched dvars did not mark the config modified). The menu text now says it applies at the
   next start.
8. With sound: the stream thread crashed (`snd_stream` and `snd_buffer` arrays allocated with
   32-bit byte sizes). The size audit now covers `_PMem_Alloc`.
9. With sound: playing a patched alias crashed. `SND_ALIAS_FIELDS` held 32-bit offsets, so zone
   sound patches overwrote half of `snd_alias_t::soundFile`. The table uses `offsetof`.

**Exact commands and results**

```sh
make -C tests check                       # PASS
ctest --test-dir build/linux-ctest -LE slow   # 20/20
make -C tests check-san                   # PASS (after fixing an invalid enum load in r_caps.cpp)
make -C tests check-tsan                  # PASS
make -C tests/rhi check-sdl check-menu    # PASS
python3 tests/audit/run_audit_tests.py --project   # 36 PASS (12 fixtures; 12 audits x Release, Debug)
python3 tools/posix_build.py --syntax [--cc gcc] [--config debug]   # 1256/1256 in all four
./run.sh linux                            # builds (Clang); build/linux-gcc-check builds (GCC)
```

**Runtime results**

- Headless, final GCC binary: the front end and the ten Zombies maps ran 20 s each and exited 0.
- Headless soak, GCC under gdb (150-240 s, scripted fire, melee, grenades, movement): all ten
  maps passed; two runs without god mode each went through death, game over and restart twice.
  That binary predates the audio, quit, settings and capability fixes (items 6-9 and `r_caps.cpp`).
- Windowed with sound, under gdb: all ten maps loaded and played in turn with disconnects between
  them; the final Clang binary repeated Kino and Moon. The game exited normally (gamescope itself
  segfaults during its own teardown).
- OpenGL and Vulkan both draw the lit static models in Kino.

**Defects identified in this batch**

- The windowed client could only read its backbuffer during a frame. The follow-up
  batch fixed screenshot readback after presentation.
- The original `vid_restart` skipped renderer recreation while the front-end level
  was running. The follow-up batch verified in-process graphics API switching.
- `R_WaterSimulationSkinMesh` still depends on decompiled stack aliases. A breakpoint on it was
  never hit in spawn-point runs of nine of the Zombies maps (Kino was not checked) or Dead Ops.
- `PhysPresetLoadFile` wrote the 32-bit `PhysPreset` layout. The follow-up batch
  fixed and tested the native layout.
- Dead Ops Arcade still stops at `SetScale`.
- At this point the renderer still used the D3D9 adapter. The 2026-11-26 direct
  RHI conversion replaced that path.

**Unverified assumptions**: audible audio on a real device; keyboard, mouse and gamepad play;
visual parity with the retail renderer (no reference captures); AMD, Intel and Apple drivers.

### 2026-11-25 - staged Linux runtime and compiler fixes

- The Linux build copied 158 fastfiles, 57 IWD archives, 50 videos and
  `localization.txt` from the adjacent game data directory. `rsync -rcn` verified
  their contents. The staged executable reached the frontend from an unrelated
  working directory and wrote its profile and logs to the XDG directory.
- Fresh Clang and GCC CMake build trees linked the native engine. Shared
  partial-access definitions, typed matrix indexing, signed decoder constants
  and native-size JPEG structures removed widespread compiler diagnostics.
  The Clang warning audit still has findings outside the fixed cases.
- `ctest --test-dir build/linux-ctest --output-on-failure -LE slow` passed all 19
  tests. The D3D9 regression checks unsupported swap-chain MSAA requests, and
  the Win32 compatibility test checks that a duplicate thread handle stays valid
  when the original closes. The latter exposed a race with a still-live thread
  object, which now has its lifetime handled independently of its handles.
- The ten standard Zombies maps reached gameplay and exited with code 0 on
  Mesa OpenGL. Kino also completed a 65-second Vulkan run. A live transition
  from Nacht to Five passed. The Linux screenshot command produced decodable
  800×600 JPEG and TGA output through the backbuffer readback path.
- `make -C tests/zone check` and `make -C tests/snd_out check` passed. The separate
  zone-data check opened all 12 selected fastfiles, including localized and
  patch variants of Kino, Five and Nacht.
- Dead Ops Arcade resolves `GetDvarVector` and `ClearAllCorpses`. Its next
  missing script binding was `SetScale`. The hardware and media results for later builds are recorded above.

### 2026-11-25 - native Linux build and map smoke tests

- The build and install produce a single x86-64 ELF. The launcher uses external
  game data and stores player files in the XDG data directory.
- Fastfile aliases to empty 32-bit weapon-model arrays now resolve to native
  null slots. The zone-stream test covers typed aliases, zero-filled raw ranges,
  and out-of-range offsets.
- The D3D9 bridge hashes pipeline and sampler fields explicitly, and releases
  cached pipelines with their shaders. In the OpenGL Kino run the previous cache
  reached 4.02 GiB RSS before the test was stopped. The corrected cache reached
  1.74 GiB and stayed there through autoquit. The 65-second Vulkan Kino run
  reached 1.86 GiB and exited normally.
- Native render commands use the size and alignment of the fields the backend
  reads. This fixed a crash when drawing the front-end frame. The front end also
  completes startup when the optional native Bink runtime is missing.
- The front end and all ten supported Zombies maps reached gameplay and exited
  normally in SDL offscreen OpenGL runs. Kino also passed with Vulkan. Dead Ops
  Arcade direct boot reaches script compilation and stops at `GetDvarVector`.
- The standalone Make suites and SDL renderer window/menu tests passed on Mesa.

### 2026-11-24 - compiler diagnostics, 64-bit audits, linkage, layout tests

**Files modified** (165; the working tree already carried about 400 earlier modifications, which were left alone):

- Tools and build: `tools/posix_build.py` (response-file quoting, `--config`, `--sanitize`, renderer dependencies), new `tools/audit_size_literals.py`,
  `tools/audit_raw_offsets.py`, `tools/link_report.py`, `cmake_files.cmake` (new unit), `CMakeLists.txt` (test registration, unverified).
- Tests: new `tests/Makefile`, `tests/CMakeLists.txt`, `tests/layout/` (Makefile, bit-field, zlib, Huffman), `tests/physics/` (Makefile, AVL map),
  `tests/audit/` (runner, three fixtures), `tests/snd_out/Makefile`, `tests/zone/Makefile` (`SAN`, `clean`), `tests/rhi/Makefile` (`renderer-libs`, `check-validation`).
- New source: `src/physics/phys_generic_avl_map.cpp`. New tools: `tools/audit_ptrdiff_scale.py`. New tests: `tests/layout/asset_entry_index_test.cpp`,
  `tests/audit/fixtures/ptrdiff_scale.cpp`. Also this batch: `src/gfx_rhi/vulkan/rhi_vulkan.cpp` (vertex formats), the asset registry
  (`src/database/db_registry.{h,cpp}`), collision loaders (`src/qcommon/cm_load_obj.cpp`, `cm_staticmodel_load_obj.cpp`, `cm_trace.cpp`), UI (`ui_shared_obj.cpp`,
  `ui_localvars.cpp`), `com_stringtable_obj.cpp`, `devgui.cpp`, `r_staticmodelcache.cpp`, `phys_contact_manifold.cpp`, `fx_archive.cpp`, `fx_system.{h,cpp}`.
- Source by directory (count; `src/gfx_rhi/vulkan/rhi_vulkan.cpp` in addition to the list): gfx_d3d 21, cgame_mp 14, cgame 13, live 12, qcommon 10, physics 9, xanim 7, flame 7, universal 5, clientscript 5,
  EffectsCore 5, ui 4, server_mp 4, game_mp 4, bgame 4, game 3, demo 3, ui_mp 2, sound 2, ik 2, client_mp 2, aim_assist 2, DynEntity 2, and one each in
  tl/jobqueue, vehicle, ragdoll, glass, game_sp, common. The exact list: files newer than the start of the session
  (`find src tl DemonWare tools tests -newer <baseline>`).

**Defects reproduced**

- 17 translation units failing to compile (scan, section 3).
- Link failing before the first object was read (quoted-path defect).
- `Huff_Init` leaving 13 KB of `huffman_t` dependent on previous memory: `huffman_test` FAILS against the old `memset(..., 19476)` and passes with `sizeof`.
- `deflateInit2_`/`inflateInit2_` rejecting the engine's stream size: `zlib_stream_test` asserts `Z_VERSION_ERROR` for 52 and `Z_OK` for `sizeof(z_stream_s)`.
- `generic_avl_map_*` and four declaration/definition mismatches: the link report.
- 156 hard-coded size and 224 raw-offset defects: the two audits (also reproduced on the synthetic fixtures).
- Registry, cache and handle indices computed with the exe's element size (15 audit findings, 12 real) and 11 under-allocations in loaders the first audit could not see; the asset-registry case is reproduced by `asset_entry_index_test`.
- Native Vulkan `UBYTE4`/`SHORT2`/`SHORT4`/`UDEC3` vertex attributes read as integers by float shader inputs: `CheckPackedColorMatrix` read back 0x00000000 instead of 0x7B2EC491.
- Three Debug-only pointer truncations in assertions; one out-of-bounds write (`loc[257]`).

**Root causes**: the decompile carries 32-bit sizes, offsets and pointer-in-int idioms; the port compiles them unchanged where the
types still match. Hex-Rays' stack-slot reuse stored pointers in 32-bit slots (`v85[2 * j]`, `maxBox.u[3]`, `iPass[72]`). Interface bases
were declared with an undefined virtual instead of a pure one. Pointer-sized keys were declared `unsigned int`.

**Fixes** are those in sections 3 and 7. Rewrites rather than casts: `FX_LoadFailed`, `FindCycleBFS`, `R_CalculateVertexStream2Usage`,
`CG_DrawPlayerStance`, `RB_GenericFilterFX`, `CL_WriteDemoFromContinuousStateBuffer`, `SV_/CG_/FX_AllocateClientMemory` (and their `SizeRequired`),
the live blob serialisation, the water draw record, the XAnim sort/emit stage.

**Regression tests added**: `tests/layout/{bitfield_layout,zlib_stream,huffman}_test`, `tests/physics/avl_map_test`, `tests/audit/run_audit_tests.py`
with its fixtures, `CheckPackedColorMatrix` in `tests/rhi/r_device_test.cpp` (reproduced the Vulkan vertex-format defect), and Makefile targets for the audio
test, the engine-link renderer archives, `check-san`, `check-tsan` and `check-validation`.

**Exact commands and results**

```sh
python3 tools/posix_build.py --syntax                       # 1241/1241   (also --cc gcc, --config debug, --cc gcc --config debug)
python3 tools/audit_size_literals.py [--config debug]       # 0 findings in 1241 units
python3 tools/audit_raw_offsets.py   [--config debug]       # 0 findings in 1241 units
python3 tools/audit_ptrdiff_scale.py [--config debug]       # 0 findings in 1241 units (15 on the first run)
make -C tests/rhi renderer-libs && python3 tools/posix_build.py --always --link && python3 tools/link_report.py   # 211 unresolved, 0 mismatches
make -C tests check                                         # all PASS
make -C tests check-san                                     # layout and physics under gcc ASan+UBSan: PASS
make -C tests/rhi check check-sdl check-menu                # PASS
make -C tests/rhi SDL_GPU=1 SDL_TEST_DRIVER=wayland check-sdl check-menu check-sdl-gpu    # PASS
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json make -C tests/rhi check check-sdl    # PASS on llvmpipe
python3 tests/audit/run_audit_tests.py --project            # PASS
make -C tests check-san                                     # layout, physics, zone, audio, RHI under gcc ASan+UBSan: PASS
make -C tests check-tsan                                    # audio under gcc TSan: PASS
make -C tests/rhi VALIDATION_LAYER_LIB=$HOME/.steam/debian-installation/steamrt64/libVkLayer_khronos_validation.so check-validation   # PASS, 0 messages
```

**Outstanding diagnostics**: 1,184 narrowing conversions in 259 units; 211 unresolved link symbols.

**Unverified assumptions**: section 7, "Not verifiable here".

This historical batch was missing platform toolchains and SDKs. The current build and runtime requirements appear in sections 3 and 8.

**Next actionable maintenance item**: the platform layer (section 6), then the narrowing triage.
