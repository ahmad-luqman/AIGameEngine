# Third-party dependencies, fetched at configure time and pinned to exact tags/commits.
# Never float a dependency on a branch: every entry below must name a tag or a commit SHA.
# After adding or upgrading one, run scripts/generate_notices.py: exported games ship its license.

include(FetchContent)

set(FETCHCONTENT_QUIET ON)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

include(DependencySources)
suevite_use_dependency_sources("${CMAKE_CURRENT_LIST_FILE}")

# Some dependencies still declare cmake_minimum_required < 3.5, which CMake 4.x rejects.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

# A compiler launcher (ccache, sccache in CI) cannot cache MSVC objects that write their debug information into a shared
# PDB (/Zi): embed it in each object (/Z7) instead. Set before any target exists, it applies to dependencies and Suevite
# alike.
if(MSVC AND CMAKE_CXX_COMPILER_LAUNCHER AND NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
	set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
endif()

# Third-party code is built without our warning flags and never as shared libraries.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# ---------------------------------------------------------------------------------------------
# Declarations
# ---------------------------------------------------------------------------------------------

FetchContent_Declare(glfw
	SYSTEM
	GIT_REPOSITORY https://github.com/glfw/glfw.git
	GIT_TAG 3.4
	GIT_SHALLOW TRUE)

FetchContent_Declare(glm
	SYSTEM
	GIT_REPOSITORY https://github.com/g-truc/glm.git
	GIT_TAG 1.0.3
	GIT_SHALLOW TRUE)

# Vulkan headers are pinned here and shared with nvrhi so every platform compiles against the same API version.
FetchContent_Declare(VulkanHeaders
	SYSTEM
	GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
	GIT_TAG v1.4.352
	GIT_SHALLOW TRUE)

FetchContent_Declare(nvrhi
	SYSTEM
	GIT_REPOSITORY https://github.com/NVIDIA-RTX/NVRHI.git
	GIT_TAG 6b96fb03e07539f08327aea76c56d55f1de9d906)

FetchContent_Declare(spdlog
	SYSTEM
	GIT_REPOSITORY https://github.com/gabime/spdlog.git
	GIT_TAG v1.17.0
	GIT_SHALLOW TRUE)

FetchContent_Declare(entt
	SYSTEM
	GIT_REPOSITORY https://github.com/skypjack/entt.git
	GIT_TAG v3.16.0
	GIT_SHALLOW TRUE)

FetchContent_Declare(json
	SYSTEM
	GIT_REPOSITORY https://github.com/nlohmann/json.git
	GIT_TAG v3.12.0
	GIT_SHALLOW TRUE)

FetchContent_Declare(jolt
	SYSTEM
	GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
	GIT_TAG v5.6.0
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR Build)

FetchContent_Declare(sol2
	SYSTEM
	GIT_REPOSITORY https://github.com/ThePhD/sol2.git
	GIT_TAG v3.5.0
	GIT_SHALLOW TRUE)

FetchContent_Declare(doctest
	SYSTEM
	GIT_REPOSITORY https://github.com/doctest/doctest.git
	GIT_TAG v2.5.3
	GIT_SHALLOW TRUE)

# Sources without a usable CMake project: populated only; library targets are defined below where needed.
# SOURCE_SUBDIR points at a directory that does not exist so FetchContent never calls add_subdirectory.
# AMD FSR 1.0.2: unmodified MIT-licensed headers. AMD-derived SPIR-V ships in our binaries;
# THIRD_PARTY_NOTICES.txt carries the notice. This source-only shader dependency has no CMake library target.
FetchContent_Declare(fsr1
	SYSTEM
	GIT_REPOSITORY https://github.com/GPUOpen-Effects/FidelityFX-FSR.git
	GIT_TAG a21ffb8f6c13233ba336352bdff293894c706575
	GIT_SUBMODULES "" # sample applications/media are not needed
	SOURCE_SUBDIR _SueviteNoCMake)

FetchContent_Declare(lua
	SYSTEM
	GIT_REPOSITORY https://github.com/lua/lua.git
	GIT_TAG v5.4.9
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR _SueviteNoCMake)

FetchContent_Declare(imgui
	SYSTEM
	GIT_REPOSITORY https://github.com/ocornut/imgui.git
	GIT_TAG v1.92.9-docking
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR _SueviteNoCMake)

FetchContent_Declare(imguizmo
	SYSTEM
	GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
	GIT_TAG 18cef5e031d8c6973d80284c67f60549fafd78c1
	SOURCE_SUBDIR _SueviteNoCMake)

# dev branch after 0.11.25 (bug fixes only): 0.11.25 reads a freed resource-manager node whenever a
# sound fails to load (found by ASan). Move back to a release tag once 0.11.26 ships.
FetchContent_Declare(miniaudio
	SYSTEM
	GIT_REPOSITORY https://github.com/mackron/miniaudio.git
	GIT_TAG 78c8a43a5f99980fa4cbf34ac5720c3f77073c4d
	SOURCE_SUBDIR _SueviteNoCMake)

FetchContent_Declare(meshoptimizer
	SYSTEM
	GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
	GIT_TAG v1.0.1
	GIT_SHALLOW TRUE)

FetchContent_Declare(cgltf
	SYSTEM
	GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
	GIT_TAG v1.15
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR _SueviteNoCMake)

# Basis bundles Zstd 1.4.9, which mishandles Tests/Data/Textures/ZstdRegression.ktx2 (a fuzz find), so the
# transcoder links this pinned libzstd instead. It still compiles against Basis's bundled zstd.h, which is fine: the
# transcoder calls only the stable ZSTD_decompress/ZSTD_isError. The engine also links it, against this pin's own
# zstd.h, for .bpak archives (Core/PackArchive), whose exporter compresses: untrusted input (KTX2 files, archives) still
# only reaches the decoder. Built without the legacy (v0.5-v0.7) frame decoders that Basis's copy also left out.
FetchContent_Declare(zstd SYSTEM
	GIT_REPOSITORY https://github.com/facebook/zstd.git
	GIT_TAG v1.5.7
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR build/cmake)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_COMPRESSION ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_DICTBUILDER OFF CACHE BOOL "" FORCE)

# Portable BC7 encoder/decoder and Basis Universal KTX2 transcoder (ETC1S/UASTC; Zstd from the pin above).
FetchContent_Declare(bc7enc SYSTEM
	GIT_REPOSITORY https://github.com/richgel999/bc7enc_rdo.git
	GIT_TAG b9438627eef73a1157e84201b6fa6eb2ffd6d9f0
	SOURCE_SUBDIR _SueviteNoCMake)
FetchContent_Declare(basisu SYSTEM
	GIT_REPOSITORY https://github.com/BinomialLLC/basis_universal.git
	GIT_TAG v1_60_snapshot_final # c54f46f8aaa44eff1bc6e1d919e61e18b2b8f7d1; fixes LP64 debug overloads
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR _SueviteNoCMake)

FetchContent_Declare(stb
	SYSTEM
	GIT_REPOSITORY https://github.com/nothings/stb.git
	GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20
	SOURCE_SUBDIR _SueviteNoCMake)

# ENet (UDP with reliable and unreliable channels), master after 1.3.18: it adds bounds checks on unreliable fragments
# (657eaf9), fixes undefined behaviour in the fragment count (7c07702) and the byte order of fragment offsets on big-endian
# hosts (5a9c537). Every datagram it parses comes from the network, so those matter. Move to a release tag once 1.3.19
# ships. Its CMake project sets its include directory and feature macros for its own directory only, so the target is
# defined below.
FetchContent_Declare(enet
	SYSTEM
	GIT_REPOSITORY https://github.com/lsalzman/enet.git
	GIT_TAG 5a9c537fd464b3c6d3c55e1d3bd47588faf71b42
	SOURCE_SUBDIR _SueviteNoCMake)

# Ogg Vorbis and Opus decoding (Audio/AudioDecoders). Clips can be anything a game downloads, so vorbis is pinned to master
# after 1.3.7 for its fixes of a use-after-free in ov_pcm_page_seek, undefined shifts and unchecked allocations in the
# codebooks, and opusfile to master after 0.12 for its unchecked allocations. Move to release tags once 1.3.8 and 0.13
# ship. ogg, vorbis and opusfile get targets of their own below: their CMake projects look for each other installed.
FetchContent_Declare(ogg
	SYSTEM
	GIT_REPOSITORY https://github.com/xiph/ogg.git
	GIT_TAG v1.3.6
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR _SueviteNoCMake)
FetchContent_Declare(vorbis
	SYSTEM
	GIT_REPOSITORY https://github.com/xiph/vorbis.git
	GIT_TAG 1b75110b5a2754ba1931d82dd83cb822b266a21d
	SOURCE_SUBDIR _SueviteNoCMake)
FetchContent_Declare(opus
	SYSTEM
	GIT_REPOSITORY https://github.com/xiph/opus.git
	GIT_TAG v1.6.1
	GIT_SHALLOW TRUE)
FetchContent_Declare(opusfile
	SYSTEM
	GIT_REPOSITORY https://github.com/xiph/opusfile.git
	GIT_TAG 6dfd29e7adb87f2e193575fc3fa88cbf1a0b27df
	SOURCE_SUBDIR _SueviteNoCMake)

# ---------------------------------------------------------------------------------------------
# Options for CMake-based dependencies
# ---------------------------------------------------------------------------------------------

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

set(NVRHI_WITH_VULKAN ON CACHE BOOL "" FORCE)
set(NVRHI_WITH_DX11 OFF CACHE BOOL "" FORCE)
set(NVRHI_WITH_DX12 OFF CACHE BOOL "" FORCE)
set(NVRHI_WITH_RTXMU OFF CACHE BOOL "" FORCE)
set(NVRHI_WITH_NVAPI OFF CACHE BOOL "" FORCE)
set(NVRHI_INSTALL OFF CACHE BOOL "" FORCE)
set(NVRHI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(NVRHI_FETCH_VULKAN_HEADERS OFF CACHE BOOL "" FORCE)
set(NVRHI_BUILD_TESTS OFF CACHE BOOL "" FORCE)

set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)

set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)

# Jolt: keep its defaults deterministic and quiet; link only through the Jolt target so JPH_* defines match.
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
# Jolt GPU compute (hair simulation) is unused and needs dxc; keep Jolt CPU-only.
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
# The same simulation on every platform (replays and scene.hash are compared across platforms). Jolt always
# uses its own trig; this also drops FMA, builds Jolt without contraction (/fp:precise instead of /fp:fast on
# MSVC) and makes a few vector operations deterministic, at roughly 8% speed. It only holds when every
# platform builds the same Jolt source with the same defines, hence the exact pin above.
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
# 32-bit object layers: Suevite packs motion type, collision layer and collision mask into them.
set(OBJECT_LAYER_BITS 32 CACHE STRING "" FORCE)
# Jolt adds /Zi to every MSVC configuration, which a compiler launcher cannot cache (see above). Its Debug builds keep
# the debug information CMake's own setting selects; its Release and Dist builds now have none, like the rest.
if(MSVC)
	set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
endif()

# Opus reads its version from git, which fetched sources come without. Plain C everywhere: decoding is a small cost, its
# SIMD picks one architecture where a universal macOS build has two, and the last two options clash with sanitizers and
# with distributions that set them already.
set(OPUS_PACKAGE_VERSION 1.6.1)
set(OPUS_DISABLE_INTRINSICS ON CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_FORTIFY_SOURCE OFF CACHE BOOL "" FORCE)
set(OPUS_STACK_PROTECTOR OFF CACHE BOOL "" FORCE)
# Vorbis includes CTest, which turns this on, and Opus then adds its own tests to ours.
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(VulkanHeaders)
FetchContent_MakeAvailable(glfw glm nvrhi spdlog entt json jolt sol2 doctest
	lua imgui imguizmo miniaudio cgltf stb fsr1 meshoptimizer bc7enc basisu zstd enet
	ogg vorbis opus opusfile)
# A universal macOS build (CMAKE_OSX_ARCHITECTURES with arm64 and x86_64) takes Jolt's arm64 branch, which sets no x86
# flags, so the x86-64 half would get SSE2 only. SSE4.2 and POPCNT are what Jolt's own Xcode builds give it, and every Mac
# the deployment target allows has them; PUBLIC, since Jolt's headers pick its SIMD paths from them (Core.h).
if(CMAKE_OSX_ARCHITECTURES MATCHES "arm64" AND CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
	target_compile_options(Jolt PUBLIC "SHELL:-Xarch_x86_64 -msse4.2" "SHELL:-Xarch_x86_64 -mpopcnt")
endif()
# Jolt's deterministic mode turns contraction off for GCC, clang and MSVC, but not for clang-cl.
if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	target_compile_options(Jolt PRIVATE /clang:-ffp-contract=off)
endif()
# ccache (without sloppiness settings CI does not use) and sccache with MSVC do not cache sources built with a
# precompiled header. Every Jolt source includes Jolt.h itself, so dropping Jolt's only slows uncached builds.
if(CMAKE_CXX_COMPILER_LAUNCHER)
	set_target_properties(Jolt PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
endif()

# ---------------------------------------------------------------------------------------------
# Targets for source-only dependencies
# ---------------------------------------------------------------------------------------------

# Lua 5.4 (compiled as C)
file(GLOB SUEVITE_LUA_SOURCES "${lua_SOURCE_DIR}/l*.c")
list(REMOVE_ITEM SUEVITE_LUA_SOURCES "${lua_SOURCE_DIR}/lua.c" "${lua_SOURCE_DIR}/luac.c" "${lua_SOURCE_DIR}/ltests.c" "${lua_SOURCE_DIR}/onelua.c")
add_library(SueviteLua STATIC ${SUEVITE_LUA_SOURCES})
target_include_directories(SueviteLua SYSTEM PUBLIC "${lua_SOURCE_DIR}")
set_target_properties(SueviteLua PROPERTIES LINKER_LANGUAGE C POSITION_INDEPENDENT_CODE ON)
if(UNIX AND NOT APPLE)
	target_compile_definitions(SueviteLua PRIVATE LUA_USE_LINUX)
	target_link_libraries(SueviteLua PRIVATE m dl)
elseif(APPLE)
	target_compile_definitions(SueviteLua PRIVATE LUA_USE_MACOSX)
endif()

# Dear ImGui (docking branch) + GLFW platform backend. The renderer backend is Suevite's own (nvrhi).
add_library(SueviteImGui STATIC
	"${imgui_SOURCE_DIR}/imgui.cpp"
	"${imgui_SOURCE_DIR}/imgui_demo.cpp"
	"${imgui_SOURCE_DIR}/imgui_draw.cpp"
	"${imgui_SOURCE_DIR}/imgui_tables.cpp"
	"${imgui_SOURCE_DIR}/imgui_widgets.cpp"
	"${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp"
	"${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp")
target_include_directories(SueviteImGui SYSTEM PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends" "${imgui_SOURCE_DIR}/misc/cpp")
target_link_libraries(SueviteImGui PUBLIC glfw)
# GLFW must not pull in OpenGL headers (Suevite is Vulkan-only; GL headers are absent on CI images).
target_compile_definitions(SueviteImGui PUBLIC IMGUI_DEFINE_MATH_OPERATORS GLFW_INCLUDE_NONE)

add_library(SueviteImGuizmo STATIC "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp")
target_include_directories(SueviteImGuizmo SYSTEM PUBLIC "${imguizmo_SOURCE_DIR}/src")
target_link_libraries(SueviteImGuizmo PUBLIC SueviteImGui)

# Header-only single-file libraries; implementations are compiled once inside Suevite.
add_library(SueviteMiniaudio INTERFACE)
target_include_directories(SueviteMiniaudio SYSTEM INTERFACE "${miniaudio_SOURCE_DIR}")

add_library(SueviteCgltf INTERFACE)
target_include_directories(SueviteCgltf SYSTEM INTERFACE "${cgltf_SOURCE_DIR}")

add_library(SueviteStb INTERFACE)
target_include_directories(SueviteStb SYSTEM INTERFACE "${stb_SOURCE_DIR}")

# ENet (compiled as C). The feature macros are what its CMake project would detect on every supported system: POSIX has
# all of them (macOS's poll() is skipped by unix.c itself, which uses select() there); Windows uses win32.c, which needs
# none. HAS_OFFSETOF everywhere: without it ENet computes a field offset through a null pointer, which UBSan reports.
add_library(SueviteEnet STATIC
	"${enet_SOURCE_DIR}/callbacks.c" "${enet_SOURCE_DIR}/compress.c" "${enet_SOURCE_DIR}/host.c" "${enet_SOURCE_DIR}/list.c"
	"${enet_SOURCE_DIR}/packet.c" "${enet_SOURCE_DIR}/peer.c" "${enet_SOURCE_DIR}/protocol.c" "${enet_SOURCE_DIR}/unix.c"
	"${enet_SOURCE_DIR}/win32.c")
target_include_directories(SueviteEnet SYSTEM PUBLIC "${enet_SOURCE_DIR}/include")
set_target_properties(SueviteEnet PROPERTIES LINKER_LANGUAGE C POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(SueviteEnet PRIVATE HAS_OFFSETOF=1)
if(WIN32)
	target_link_libraries(SueviteEnet PUBLIC winmm ws2_32)
else()
	target_compile_definitions(SueviteEnet PRIVATE HAS_FCNTL=1 HAS_POLL=1 HAS_GETADDRINFO=1 HAS_GETNAMEINFO=1 HAS_INET_PTON=1
		HAS_INET_NTOP=1 HAS_MSGHDR_FLAGS=1 HAS_SOCKLEN_T=1)
endif()

# libogg, and libvorbis with vorbisfile but without its encoder's setup (the rest of the encoder is tied to the decoder).
# On systems other than Windows and macOS ogg.h includes a header that its configure step writes.
set(INCLUDE_INTTYPES_H 1)
set(INCLUDE_STDINT_H 1)
set(INCLUDE_SYS_TYPES_H 1)
foreach(bits 16 32 64)
	set(SIZE${bits} int${bits}_t)
	set(USIZE${bits} uint${bits}_t)
endforeach()
configure_file("${ogg_SOURCE_DIR}/include/ogg/config_types.h.in" "${CMAKE_BINARY_DIR}/generated/ogg/ogg/config_types.h" @ONLY)
add_library(SueviteOgg STATIC "${ogg_SOURCE_DIR}/src/bitwise.c" "${ogg_SOURCE_DIR}/src/framing.c")
target_include_directories(SueviteOgg SYSTEM PUBLIC "${ogg_SOURCE_DIR}/include" "${CMAKE_BINARY_DIR}/generated/ogg")
set_target_properties(SueviteOgg PROPERTIES LINKER_LANGUAGE C POSITION_INDEPENDENT_CODE ON)
# An empty ogg_sync_state adds 0 to its null buffer, which C left undefined until C2y and older sanitizers report.
if(SUEVITE_SANITIZE)
	target_compile_options(SueviteOgg PRIVATE -fno-sanitize=pointer-overflow)
endif()

set(SUEVITE_VORBIS_SOURCES analysis bitrate block codebook envelope floor0 floor1 info lookup lpc lsp mapping0 mdct psy
	registry res0 sharedbook smallft synthesis vorbisfile window)
list(TRANSFORM SUEVITE_VORBIS_SOURCES REPLACE "(.+)" "${vorbis_SOURCE_DIR}/lib/\\1.c")
add_library(SueviteVorbis STATIC ${SUEVITE_VORBIS_SOURCES})
target_include_directories(SueviteVorbis SYSTEM PUBLIC "${vorbis_SOURCE_DIR}/include" PRIVATE "${vorbis_SOURCE_DIR}/lib")
target_link_libraries(SueviteVorbis PUBLIC SueviteOgg)
set_target_properties(SueviteVorbis PROPERTIES LINKER_LANGUAGE C POSITION_INDEPENDENT_CODE ON)

# opusfile without http.c: it only ever reads through callbacks.
add_library(SueviteOpusFile STATIC "${opusfile_SOURCE_DIR}/src/info.c" "${opusfile_SOURCE_DIR}/src/internal.c"
	"${opusfile_SOURCE_DIR}/src/opusfile.c" "${opusfile_SOURCE_DIR}/src/stream.c")
target_include_directories(SueviteOpusFile SYSTEM PUBLIC "${opusfile_SOURCE_DIR}/include" "${opus_SOURCE_DIR}/include")
target_link_libraries(SueviteOpusFile PUBLIC SueviteOgg opus)
set_target_properties(SueviteOpusFile PROPERTIES LINKER_LANGUAGE C POSITION_INDEPENDENT_CODE ON)
# Decoding without optimization is several times slower, which a Debug build's audio thread would feel. MSVC cannot mix
# /O2 with the runtime checks of its Debug flags.
if(NOT MSVC)
	target_compile_options(opus PRIVATE $<$<CONFIG:Debug>:-O2>)
	target_compile_options(SueviteVorbis PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
if(UNIX)
	target_link_libraries(SueviteVorbis PUBLIC m)
	target_link_libraries(SueviteOpusFile PUBLIC m)
endif()

# nvrhi's Vulkan backend uses nvrhi's common code; express that so static link order is correct on GNU ld.
target_link_libraries(nvrhi_vk PUBLIC nvrhi)

# The Vulkan loader is opened dynamically at runtime (vulkan.hpp dynamic dispatch), so nothing links against it;
# Suevite only needs the Vulkan::Headers target.

unset(CMAKE_POLICY_VERSION_MINIMUM)

# Tracy is fetched only for explicitly profiled builds. Keep shipping builds independent of its client.
if(SUEVITE_PROFILE AND NOT CMAKE_BUILD_TYPE STREQUAL "Dist")
	set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
	set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
	set(TRACY_ONLY_LOCALHOST ON CACHE BOOL "" FORCE)
	set(TRACY_NO_BROADCAST ON CACHE BOOL "" FORCE)
	# While a profiler is connected, Tracy installs crash handlers (signal handlers on Linux, an unhandled-exception filter
	# on Windows). Sanitizer builds turn them off so the sanitizers report crashes themselves (Core/CrashReporter likewise
	# stays off under AddressSanitizer).
	if(SUEVITE_SANITIZE)
		set(TRACY_NO_CRASH_HANDLER ON CACHE BOOL "" FORCE)
	else()
		set(TRACY_NO_CRASH_HANDLER OFF CACHE BOOL "" FORCE)
	endif()
	FetchContent_Declare(tracy SYSTEM
		GIT_REPOSITORY https://github.com/wolfpld/tracy.git
		GIT_TAG v0.12.2
		GIT_SHALLOW TRUE)
	FetchContent_MakeAvailable(tracy)
endif()

add_library(SueviteTextureCodecs STATIC
	"${bc7enc_SOURCE_DIR}/bc7enc.cpp" "${bc7enc_SOURCE_DIR}/bc7decomp.cpp"
	"${basisu_SOURCE_DIR}/transcoder/basisu_transcoder.cpp")
target_link_libraries(SueviteTextureCodecs PRIVATE libzstd_static)
target_include_directories(SueviteTextureCodecs SYSTEM PUBLIC "${bc7enc_SOURCE_DIR}" "${basisu_SOURCE_DIR}/transcoder")
target_compile_definitions(SueviteTextureCodecs PUBLIC BASISD_SUPPORT_KTX2_ZSTD=1)
# v1_60 uses std::terminate without including <exception>; libc++ 21 stopped including it transitively.
# Supply the missing standard header without patching third-party sources.
if(MSVC)
	target_compile_options(SueviteTextureCodecs PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/FIexception>")
else()
	target_compile_options(SueviteTextureCodecs PRIVATE -fno-strict-aliasing "$<$<COMPILE_LANGUAGE:CXX>:-include>" "$<$<COMPILE_LANGUAGE:CXX>:exception>")
endif()

# File pickers belong only to the editor. Linux uses the portal backend; systems without D-Bus development files
# (found through pkg-config) still build the editor, with typed-path prompts only.
if(SUEVITE_BUILD_EDITOR)
	set(SUEVITE_NATIVE_DIALOGS_AVAILABLE ON)
	if(UNIX AND NOT APPLE)
		find_package(PkgConfig QUIET)
		if(PkgConfig_FOUND)
			pkg_check_modules(SUEVITE_DBUS QUIET dbus-1)
		endif()
		if(NOT SUEVITE_DBUS_FOUND)
			set(SUEVITE_NATIVE_DIALOGS_AVAILABLE OFF)
			message(STATUS "D-Bus development files unavailable; using text-path file prompts")
		endif()
		set(NFD_PORTAL ON CACHE BOOL "Use XDG portal dialogs" FORCE)
	endif()
	if(SUEVITE_NATIVE_DIALOGS_AVAILABLE)
		set(NFD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
		set(NFD_INSTALL OFF CACHE BOOL "" FORCE)
		FetchContent_Declare(nativefiledialog SYSTEM
			GIT_REPOSITORY https://github.com/btzy/nativefiledialog-extended.git
			GIT_TAG v1.2.1
			GIT_SHALLOW TRUE)
		FetchContent_MakeAvailable(nativefiledialog)
	endif()
endif()
