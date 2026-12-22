# Suevite Runtime: plays an exported game. Contains no editing functionality.

file(GLOB_RECURSE RUNTIME_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")

add_executable(SueviteRuntime ${RUNTIME_SOURCES})
suevite_set_warnings(SueviteRuntime)
target_link_libraries(SueviteRuntime PRIVATE Suevite)
