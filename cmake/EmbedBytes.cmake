# Reads <file> into <outBytes> as the elements of a C++ unsigned char array, and has CMake configure again when it changes.
# Bytes rather than a string literal: MSVC limits a literal to 64 KiB.
function(suevite_read_bytes file outBytes)
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
	file(READ "${file}" bytes HEX)
	if(bytes STREQUAL "")
		message(FATAL_ERROR "${file} is empty, so it cannot be embedded")
	endif()
	string(REGEX REPLACE "(..)" "0x\\1," bytes "${bytes}")
	string(REPEAT "0x..," 16 row)
	string(REGEX REPLACE "(${row})" "\\1\n" bytes "${bytes}")
	set(${outBytes} "${bytes}" PARENT_SCOPE)
endfunction()
