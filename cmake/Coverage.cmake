# Source-based code coverage (Clang). Reports come from scripts/coverage.sh; third-party code is
# instrumented too but filtered out of the report.

option(SUEVITE_COVERAGE "Instrument the build for llvm-cov source coverage (Clang only)" OFF)

if(SUEVITE_COVERAGE)
	if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
		message(FATAL_ERROR "SUEVITE_COVERAGE needs Clang (source-based coverage)")
	endif()
	add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
	# Overrides Debug's -g: coverage needs no debug information, and GNU addr2line reads line tables so slowly (50 MB of them
	# here) that nearly every crash report in the CrashReport test ran into its 15 s limit. Symbols still name functions.
	add_compile_options(-g0)
	add_link_options(-fprofile-instr-generate)
	message(STATUS "Suevite: coverage instrumentation enabled")
endif()
