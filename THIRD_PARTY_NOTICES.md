# Third-party notices

bo2-zm-nx (Black Ops II Zombies for the Nintendo Switch) is licensed under the GNU General Public License v3.0
(`LICENSE`). That license covers everything this project wrote: `games/bo2/`, its changes in `sdk/`, `tools/`, the Mesa patch
and the documentation. The port is built on the work of the projects and libraries below. Their code keeps its own
copyright and license notices, exactly as they are, and every one of those licenses is compatible with GPL-3.0.

## Projects this port is derived from

| Project | Used for | License |
|---|---|---|
| [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) v0.10.0 (commit `c94f5eb`) by Tom Clay, with portions from [Xenia](https://xenia.jp) (Ben Vanik and the Xenia contributors) | `sdk/`: code generator, Xbox 360 kernel and runtime, GPU command processing. See `sdk/README.md` for which files are the official release and which are changed | BSD-3-Clause (`sdk/LICENSE`) |
| [ShiftGlue SDK](https://github.com/tclay-pinyon/shiftglue-sdk) (Pinyon, 2026; Tom Clay / Xenia / Pinyon contributors) | `sdk/include/rex/ppc/abi_poison.h`, `reference.h`, `interpreter.h`, `oracle.h`: the recompiler self-checks (ABI-poison call checks and lockstep reference twins), ported from the ShiftGlue research tree. Each file keeps its original copyright and BSD-3-Clause notice | BSD-3-Clause (`sdk/LICENSE`) |
| [Fable II Recomp for macOS](https://github.com/andrew17182/Fable-2-Recomp-macOS) by andrew17182 (commit `6f5459e`), adapting the [XeniOS](https://github.com/xenios-jp/XeniOS) Metal backend (commit `87b176a`) | `sdk/src/graphics/metal/`: the optional native Metal GPU plugin for macOS (`REXGLUE_USE_METAL`, off by default). Its `licenses/` folder holds every notice; `provenance.json` records the sources | MIT (Fable II), BSD-3-Clause (XeniOS, Xenia), MIT (D3D11 tessellator) |
| [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) by hedge-dev and contributors | `tools/xenosrecomp/translator/`: Xenos microcode to HLSL translator | MIT (`tools/xenosrecomp/translator/LICENSE.md`) |
| [xenia-canary](https://github.com/xenia-canary/xenia-canary) (commit `445ce54`) and [rexglue-sdk](https://github.com/rexglue/rexglue-sdk) v0.11.0 (commit `a3e1d82`), read as references | `sdk/src/kernel/`: behaviour of NetDll_getsockopt/getsockname, ObReferenceObject, XeCryptSha384/512 and the other stubs filled in by the stub-impl-called stream, and XamCreateEnumeratorHandle, XamProfileCreateEnumerator, XamUserCreateStatsEnumerator, XamShowMarketplaceDownloadItemsUI, XeKeysGetConsoleID, KeInitializeMutant/KeReleaseMutant from the stub-impl-medium stream, and KeSave/RestoreFloatingPointState, XamShowMessageBoxUIEx, XexUnloadImageAndExitThread from the stub-small-rest stream, and XBDM pool/memory/name/console/thread services plus socket receive/cancel/completion behavior from the stub-backfill-net stream; code is rewritten for this project, not copied | BSD-3-Clause |
| [xenia-canary](https://github.com/xenia-canary/xenia-canary) (commit `445ce54`) and [rexglue-sdk](https://github.com/rexglue/rexglue-sdk) v0.11.0 (commit `a3e1d82`), read as references | `sdk/src/kernel/`: behaviour of NetDll_getsockopt/getsockname, ObReferenceObject, XeCryptSha384/512 and the other stubs filled in by the stub-impl-called stream, and XamCreateEnumeratorHandle, XamProfileCreateEnumerator, XamUserCreateStatsEnumerator, XamShowMarketplaceDownloadItemsUI, XeKeysGetConsoleID, KeInitializeMutant/KeReleaseMutant from the stub-impl-medium stream, and KeSave/RestoreFloatingPointState, XamShowMessageBoxUIEx, XexUnloadImageAndExitThread from the stub-small-rest stream; code is rewritten for this project, not copied | BSD-3-Clause |
| [peggle1-nx](https://github.com/ChanseyIsTheBest/peggle1-nx) by ChanseyIsTheBest (commit `4454890`) | `tools/mac/boot_test.sh`, `tools/mac/make_video.sh`, `tools/mac/compare_video.py` and the `REX_PEGGLE1_VIDEO_*` raw-video format: the boot test and video-compare scripts started from its versions | GPL-3.0 |
| [nxnative](https://github.com/seedds/nxnative) by seedds (PR 2673 `885768440`, `5572329f3`, `f91979ba4`), idea only | `tools/mac/pack_app.py`: signed data bundles under `Contents/PlugIns` reused across re-packs, purgeable-aware free-space check; our own implementation | MIT |
| [XeniOS](https://github.com/xenios-jp/XeniOS) (commit `ad74231f4`), idea only | `sdk/src/audio/xma_decoder.cpp`: `Pause()` skips the fence wait when the worker loop is not running; our own code | BSD-3-Clause |
| [mesa-switch](https://github.com/danfromtico/mesa-switch) by danfromtico (commit `1a8c1a66d6f`), on top of [Mesa](https://mesa3d.org) | The Vulkan driver (NVK) and shader compiler (NAK) for Horizon, linked into the NRO. The official base is fetched by `tools/build_mesa.sh`; this project's changes are `patches/mesa-bo2zm.patch` | MIT (Mesa's licenses per file) |

Parts of `games/bo2/` and `tools/` are derived from GPL-3.0 code, so GPL-3.0 would apply to them in any case; each such file
says so in its header. The upstream code in this repository keeps its own license: the ReXGlue SDK with its Xenia
portions and the Switch layer in `sdk/` under BSD-3-Clause (`sdk/LICENSE`), the translator under MIT
(`tools/xenosrecomp/translator/LICENSE.md`), and Mesa with the changes to it under its per-file licenses (MIT).

## Later upstream ports (hand-ported, BSD-3-Clause)

Changes hand-ported into `sdk/` after v0.10.0 from the upstream ReXGlue SDK (BSD-3-Clause, `sdk/LICENSE`) and Xenia Canary
(BSD-3-Clause). Each commit message names the upstream commit.

| Upstream commit | Change | Where |
|---|---|---|
| ReXGlue SDK `c901aa7` (Tom Clay) | `vmaxuw` code generator builder | `sdk/src/codegen/` |
| ReXGlue SDK `d631595` (Tom Clay, Tiago Lima) | log an exception that `RtlRaiseException` does not handle | `sdk/src/kernel/xboxkrnl/xboxkrnl_debug.cpp` |
| ReXGlue SDK `f05a125` (Tom Clay) | SPIR-V fetch lerp starts from the first sample | `sdk/src/graphics/pipeline/shader/spirv_translator_fetch.cpp` |
| ReXGlue SDK `bc84579` (Tom Clay, WizardOfWor1969) | publish the GPU read pointer when write back is enabled | `sdk/src/graphics/command_processor.cpp` |
| ReXGlue SDK `6937495` (Tom Clay) | `Fiber::Destroy` only clears the current fiber if it is itself | `sdk/src/core/fiber_posix.cpp` |
| ReXGlue SDK `d8a93be` (Tom Clay) | a new FPSCR register starts with host FP exceptions masked | `sdk/include/rex/ppc/context.h`, `sdk/include/rex/platform/fpscr.h` |
| Xenia Canary `c0ea2c443` (Adrian Cassar) | `vpkd3d128` packs a NaN as the field minimum | `sdk/src/codegen/builders/vector.cpp` |
| Xenia Canary `28c265ed7` (Adrian Cassar) | handle `PM4_EVENT_WRITE_CFL` as a fence write | `sdk/src/graphics/command_processor.cpp`, `sdk/src/graphics/packet_disassembler.cpp` |
| ReXGlue SDK `a04d6fc` (Tom Clay) | critical section `lock_count` kept as a big endian guest word | `sdk/src/kernel/xboxkrnl/xboxkrnl_rtl.cpp` |
| Xenia Canary `a4ef31cdf` (Adrian Cassar) | XMA drops a decode position's start subframes | `sdk/src/audio/xma_context.cpp`, `sdk/include/rex/audio/xma/context.h` |
| ReXGlue SDK PR 628 (open upstream) | `dcbz` clears the full 128-byte cache line | `sdk/src/codegen/builders/system.cpp` |
| ReXGlue SDK `b5c771f` | XeKeysConsolePrivateKeySign / SignatureVerification succeed | `sdk/src/kernel/xboxkrnl/xboxkrnl_crypt.cpp` |
| ReXGlue SDK `4dd9c9c` | Recompiled module found through the game partition path | `sdk/src/system/kernel_state.cpp` |
| ReXGlue SDK `5b8e119` | Raw physical view stays read-write when an alias page is protected | `sdk/src/system/xmemory.cpp` |
| Xenia Canary `057f66e57` | XMABlockWhileInUse waits on the context lock | `sdk/src/kernel/xboxkrnl/xboxkrnl_audio_xma.cpp` |
| ReXGlue SDK `23a625e` (Tom Clay) | `vpkd3d128` float16/short4 packs read a copy of vB (VSCR part not taken) | `sdk/src/codegen/builders/vector.cpp` |
| ReXGlue SDK `6384603` `include/rex/ppc/fpu.h` (Tom Clay), from Xenia Canary `f8d431a7b` | bit-exact `vmsum3fp128`/`vmsum4fp128` dot product and the `frsqrte` estimate table | `sdk/include/rex/ppc/dot_product.h` |
| ReXGlue SDK `11742bf` and `6384603` `module_stub.cpp` (Tom Clay) | a function that runs off its end tail-calls the function there; test harness tail-call edges | `sdk/src/codegen/function_graph.cpp`, `sdk/src/codegen/test_support.cpp` |
| ReXGlue SDK `6384603` `tests/ppc/asm` (Tom Clay, Xenia contributors) | PPC instruction test cases | `sdk/tests/ppc/asm/` |

| Xenia Canary `4a863a0e1` (goldislead) | keep a separate base page when mip_min_level is nonzero; base map samples level 0 | `sdk/src/graphics/pipeline/texture/util.cpp`, `sdk/src/graphics/metal/port/rex/graphics/metal/metal_texture_cache.cc`, `sdk/src/graphics/vulkan/texture_cache.cpp` |
| Xenia Canary `344fca758` (bomabomaboma) | 2x1 packed mip tails laid out along X | `sdk/src/graphics/pipeline/texture/util.cpp` |
| Xenia Canary `bc6b7a020` (goldislead) | 2D array and volume mip layout | `sdk/src/graphics/pipeline/texture/util.cpp` |
| Xenia Canary `81e3deaee` (goldislead) | rounded dimensions for packed base slice strides | `sdk/src/graphics/pipeline/texture/util.cpp` |
| Xenia Canary `19da17403` (goldislead) | linear 96bpp mip row pitch | `sdk/src/graphics/pipeline/texture/util.cpp` |
| Xenia Canary `c9c8e483b` (goldislead) | tiled 3D address lower bound | `sdk/include/rex/graphics/pipeline/texture/util.h` |
| Xenia Canary `c332733af` (goldislead) | exact tiled 3D address upper bound | `sdk/src/graphics/pipeline/texture/util.cpp` |
| Xenia Canary `3e9d62ffc` (knuckleslee) | PM4_WAIT_IB_PFD_COMPLETE is skipped instead of ending the ring buffer | `sdk/src/graphics/command_processor.cpp` |
| Xenia Canary `92ada8ebc` (Michael Oliver) | two-component scalar operand `b` is Z when the paired vector op uses source 3 | `sdk/src/graphics/pipeline/shader/translator.cpp`, `sdk/src/graphics/pipeline/shader/interpreter.cpp`, `sdk/include/rex/graphics/format/ucode.h`, `sdk/src/graphics/metal/patches/sdk-metal.patch` |
| Xenia Canary `e20f26963` (SaveEditors) | GPU registers start at hardware reset defaults | `sdk/src/graphics/register_file.cpp` |
| Xenia Canary `89609297c` (bomabomaboma) | tiled resolve destination offsets below 32bpp | `sdk/src/graphics/util/draw.cpp`, `sdk/src/graphics/metal/patches/sdk-metal.patch` |
| Xenia Canary `d8731edc9` (goldislead) | volume resolve slice spacing from RB_COPY_SURFACE_SLICE | `sdk/src/graphics/util/draw.cpp`, `sdk/src/graphics/metal/patches/sdk-metal.patch` |
| Xenia Canary `16e1eb8e2` (goldislead) | 64bpp clear values: RB_COLOR_CLEAR_LO is the low dword | `sdk/include/rex/graphics/util/draw.h`, `sdk/src/graphics/metal/port/rex/graphics/metal/metal_render_target_cache.cc`, `sdk/src/graphics/vulkan/render_target_cache.cpp`, `sdk/src/graphics/d3d12/render_target_cache.cpp`, `sdk/src/graphics/metal/patches/sdk-metal.patch` |
| Xenia Canary `9e9d3cdd3` (goldislead, has207) | out-of-bounds vertex fetch words read as 0 (re-expressed in our MSL translator) | `sdk/src/graphics/metal/port/rex/graphics/metal/metal_msl_translator.cc` |

| ReXGlue SDK PR 531 `44322407` (Drew Atz; open upstream) | Compared only: its single-object SignalAndWait / set-reset fixes were already here; the multi-object queued wait is our own, after the same idea | `sdk/src/core/threading_posix.cpp`, `sdk/tests/unit/core/thread_wait_test.cpp` |
| Xenia Canary `59496965b` (Adrian) | SetThreadName checks the exception record's parameter count | `sdk/src/kernel/xboxkrnl/xboxkrnl_debug.cpp` |
| ReXGlue SDK PR 638 `4202e25` (beeeeswax; open upstream) | XMA ignores a loop end inside the packet header | `sdk/src/audio/xma_context.cpp`, `sdk/include/rex/audio/xma/context.h` |

## Libraries

Libraries used by the SDK, the NRO and the code generator, fetched from the submodules of ReXGlue SDK v0.10.0
(`tools/fetch_thirdparty.py`):

| Library | License |
|---|---|
| [FFmpeg](https://ffmpeg.org) (libavcodec, libavutil: the WMV3 decoder for movies, the VP8 decoder for the loading videos), from `wmarti/FFmpeg` at `0604b464c7cb` | LGPL-2.1-or-later (configured without GPL parts) |
| [libusb](https://libusb.info) (USB access for SDL's Xbox 360 wireless receiver driver; the unmodified Homebrew dynamic library is bundled with each macOS app) | LGPL-2.1-or-later |
| [libmspack](https://www.cabextract.org.uk/libmspack/) by Stuart Caie (LZX decompression) | LGPL-2.1 |
| [glslang](https://github.com/KhronosGroup/glslang) | BSD-3-Clause and others (see its LICENSE.txt) |
| [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Apache-2.0 |
| [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers), [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | MIT, Apache-2.0 |
| [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | MIT |
| [fmt](https://github.com/fmtlib/fmt), [spdlog](https://github.com/gabime/spdlog) | MIT |
| [xxHash](https://github.com/Cyan4973/xxHash) | BSD-2-Clause |
| [SIMDe](https://github.com/simd-everywhere/simde) | MIT |
| [toml++](https://github.com/marzer/tomlplusplus) | MIT |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT |
| [o1heap](https://github.com/pavel-kirienko/o1heap) | MIT |
| [utfcpp](https://github.com/nemtrif/utfcpp) | BSL-1.0 |
| [CLI11](https://github.com/CLIUtils/CLI11) | BSD-3-Clause |
| AES-128 by LuoPeng (`thirdparty/aes_128`) | MIT |
| [zstd](https://github.com/facebook/zstd) (`tools/build_zstd_switch.sh`) | BSD-3-Clause |
| [libnx](https://github.com/switchbrew/libnx) and the devkitA64 runtime (newlib, libstdc++) | ISC; newlib and GCC runtime licenses |

### FFmpeg and libmspack (LGPL)

These files of the SDK's third-party tree are modified; the modified copies are in `sdk/thirdparty`:

- `FFmpeg/libavcodec/fft_template.c` and `FFmpeg/libavcodec/mdct_template.c`: cache of the permutation and cosine tables
- `FFmpeg/config.h`, plus `FFmpeg/config_switch_aarch64.h`, `FFmpeg/config_bo2zm_wmv3.h` and `FFmpeg/config_bo2zm_vp8.h`
  (new): the configuration for AArch64 Horizon and for a build limited to the WMV3 and VP8 decoders
- `ffmpeg-overlay/codec_list.c`: registers the WMV3 and VP8 decoders
- `CMakeLists.txt`: builds the libraries for the Switch

The rest of FFmpeg and libmspack is the unmodified upstream source at the commits pinned by ReXGlue SDK v0.10.0.

## Artwork in the program

The home screen's credits line (`games/bo2/src/ui/credits`, drawn by `tools/make_credits.py`; details in its README):

| Part | Source | License / terms |
|---|---|---|
| GitHub's mark | The `mark-github` path of [Octicons](https://github.com/primer/octicons) by GitHub | MIT License (Octicons). The mark is GitHub's trademark, used as [GitHub's logo guidelines](https://github.com/logos) allow (pointing to a GitHub profile, unmodified) |
| Roboto Medium (the text's glyphs) | Google, as Dear ImGui carries it in `misc/fonts` | Apache License 2.0 |

## Build-time tools (not shipped)

The shader library is built on the user's machine from their own game data with the translator above and
[DirectXShaderCompiler](https://github.com/microsoft/DirectXShaderCompiler) from the Vulkan SDK (University of
Illinois/NCSA Open Source License, with LLVM's license terms).

## Trademarks

Call of Duty and Call of Duty: Black Ops II are trademarks of Activision Publishing, Inc. Nintendo Switch is a
trademark of Nintendo. Xbox 360 is a trademark of Microsoft. GitHub and the GitHub mark are trademarks of GitHub, Inc. This project is not affiliated with or endorsed by any of them.

XAM title classifiers in `sdk/src/kernel/xam/title_id_utils.h` and their wrappers in `xam_info.cpp` are adapted from the already credited Xenia Canary `title_id_utils.h` / `xam_info.cc` (BSD-3-Clause; original notices retained).

Crypto backfill continuation: `XeCryptBnQwNeModInv` and `XeCryptBnQwNeModMul` in
`sdk/src/kernel/xboxkrnl/xboxkrnl_crypt.cpp` are adapted from xenia-canary
`src/xenia/kernel/xboxkrnl/xboxkrnl_crypt.cc` (BSD-3-Clause, Ben Vanik and Xenia contributors).
PKCS1 block formatting/verification is an original implementation from a written behaviour
specification; SHA224 initialization follows FIPS 180-4. No ExCrypt code was imported.
