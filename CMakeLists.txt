cmake_minimum_required(VERSION 3.25)

# The oldest macOS the engine, its tools and exported games run on (it must be set before project()). Every macOS build
# uses it, so a call into a newer API fails to compile on every machine instead of failing at run time on an older Mac.
# Exported Info.plists state it (LSMinimumSystemVersion), and scripts/ci-universal-vulkan.sh builds the release's Vulkan
# loader for it, reading the value from the set() line below: keep it a literal there. 13.3 is the first with the whole
# C++20 library Suevite uses (floating-point std::to_chars among it); the MoltenVK release that script pins declares an
# older minimum (12.0 at v1.4.2). A value given with -D or MACOSX_DEPLOYMENT_TARGET wins; an empty one (what CMake caches
# by itself, or an empty variable) does not.
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
	set(CMAKE_OSX_DEPLOYMENT_TARGET "13.3" CACHE STRING "Minimum macOS version" FORCE)
endif()

project(Suevite
	VERSION 0.1.0
	DESCRIPTION "Suevite - a simple, production-grade 3D game engine"
	LANGUAGES C CXX)

# The engine was called Basalt until PR #76, then Breccia until it became Suevite. A tree configured under an old name
# keeps its options under that prefix, which nothing reads: an ASan tree would quietly build without sanitizers, so
# such a configure stops here. The internal list of dependency source paths moves to its new name first (a failed
# configure still writes the cache), so suevite_use_dependency_sources clears the FetchContent entries it lists rather
# than taking them for hand-set ones.
foreach(oldPrefix IN ITEMS BASALT BRECCIA)
	if(DEFINED CACHE{${oldPrefix}_DEPS_SOURCE_PATHS})
		set(SUEVITE_DEPS_SOURCE_PATHS "$CACHE{${oldPrefix}_DEPS_SOURCE_PATHS}"
			CACHE INTERNAL "NAME=path of each source taken from SUEVITE_DEPS_SOURCE_DIR")
		unset(${oldPrefix}_DEPS_SOURCE_PATHS CACHE)
	endif()
	if(NOT "$ENV{${oldPrefix}_DEPS_SOURCE_DIR}" STREQUAL "")
		message(WARNING "${oldPrefix}_DEPS_SOURCE_DIR is no longer read since the engine was renamed Suevite: "
			"set SUEVITE_DEPS_SOURCE_DIR instead.")
	endif()
endforeach()
get_cmake_property(cacheVariables CACHE_VARIABLES)
list(FILTER cacheVariables INCLUDE REGEX "^(BASALT|BRECCIA)_")
if(cacheVariables)
	list(JOIN cacheVariables ", " renamedOptions)
	message(FATAL_ERROR "This build tree predates the engine's rename to Suevite and still sets ${renamedOptions}. Delete "
		"the tree, or configure it again with -U \"BASALT_*\" -U \"BRECCIA_*\" and the same options under their SUEVITE_ names.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type (Debug, Release, Dist)" FORCE)
endif()

# "Dist" is the shipping configuration: optimized, no asserts, no editor-only code paths.
set(CMAKE_CXX_FLAGS_DIST "${CMAKE_CXX_FLAGS_RELEASE}" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_DIST "${CMAKE_C_FLAGS_RELEASE}" CACHE STRING "" FORCE)
set(CMAKE_EXE_LINKER_FLAGS_DIST "${CMAKE_EXE_LINKER_FLAGS_RELEASE}" CACHE STRING "" FORCE)

option(SUEVITE_PROFILE "Enable Tracy CPU profiling (compiled out in Dist)" OFF)

option(SUEVITE_BUILD_EDITOR "Build the Suevite editor" ON)
option(SUEVITE_BUILD_RUNTIME "Build the Suevite runtime (exported game player)" ON)
option(SUEVITE_BUILD_TESTS "Build Suevite unit tests" ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(Sanitizers)
include(Coverage)
include(Dependencies)
include(CompilerWarnings)
include(Shaders)

add_subdirectory(Suevite)

if(SUEVITE_BUILD_EDITOR)
	add_subdirectory(Suevite-Editor)
endif()

if(SUEVITE_BUILD_RUNTIME)
	add_subdirectory(Suevite-Runtime)
endif()

add_subdirectory(Suevite-CLI)

if(SUEVITE_BUILD_TESTS)
	enable_testing()
	add_subdirectory(Tests)
endif()

if(SUEVITE_FUZZ)
	add_subdirectory(Tests/Fuzz)
endif()
