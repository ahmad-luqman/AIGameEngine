# Suevite Editor: scene authoring GUI and automation server. Never shipped with games.

file(GLOB_RECURSE EDITOR_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")

add_executable(SueviteEditor ${EDITOR_SOURCES})
suevite_set_warnings(SueviteEditor)
target_include_directories(SueviteEditor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")
target_link_libraries(SueviteEditor PRIVATE Suevite)

if(TARGET nfd)
	target_link_libraries(SueviteEditor PRIVATE nfd)
	target_compile_definitions(SueviteEditor PRIVATE SV_NATIVE_DIALOGS)
endif()
