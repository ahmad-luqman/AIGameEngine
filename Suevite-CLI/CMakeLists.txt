# suevite: headless command-line access to the automation API (project/scene authoring, testing, export).

file(GLOB_RECURSE CLI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")

add_executable(SueviteCLI ${CLI_SOURCES})
suevite_set_warnings(SueviteCLI)
target_link_libraries(SueviteCLI PRIVATE Suevite)
set_target_properties(SueviteCLI PROPERTIES OUTPUT_NAME "suevite")
