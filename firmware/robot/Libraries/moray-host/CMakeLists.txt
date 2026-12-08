cmake_minimum_required(VERSION 3.23)

project(moray_host)

add_library(moray_host)

target_include_directories(moray_host PRIVATE inc/)

target_sources(moray_host
	PRIVATE
		# src/main.c # Remove main.c when building as library
		src/moray.c
		src/write_fns.c

	PUBLIC
	    FILE_SET myHeaders
	    TYPE HEADERS
	    BASE_DIRS
	        inc
	    FILES
	        inc/moray.h
)

# set(MORAY_LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/moray.lds)

# set_target_properties(moray_host PROPERTIES LINK_DEPENDS ${MORAY_LINKER_SCRIPT})

# target_compile_options(moray_host PRIVATE -Wall -Werror -O3)

# target_link_options(moray_host PRIVATE -T ${MORAY_LINKER_SCRIPT})
