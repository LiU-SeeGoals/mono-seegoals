cmake_minimum_required(VERSION 3.23)

project(sg_telem_host)

add_library(sg_telem_host)

target_include_directories(sg_telem_host PRIVATE inc/)

target_sources(sg_telem_host
	PRIVATE
		# src/main.c # Remove main.c when building as library
		src/sg-telem.c
		src/write_fns.c

	PUBLIC
	    FILE_SET myHeaders
	    TYPE HEADERS
	    BASE_DIRS
	        inc
	    FILES
	        inc/sg-telem.h
)

set(SG_TELEM_LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/sg-telem.lds)

target_link_options(sg_telem_host PRIVATE -T ${SG_TELEM_LINKER_SCRIPT})
