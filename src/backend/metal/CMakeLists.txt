# Apple-only Metal adapter. Objective-C implementation behind a C-visible API.
# Built as a small static library (not INTERFACE) so the .m compiles as its own
# ObjC translation unit and Metal/Foundation frameworks link cleanly.

cmake_minimum_required( VERSION 3.30...99.99 )

enable_language( OBJC)

add_library( aex-metal-adapter STATIC
   aex_metal_adapter.m
)

# Include dirs mirror the main library's so the adapter can use the same
# flattened header names (aex_draw_params.h, sl_shader.h, sampler_2d.h, ...).
target_include_directories( aex-metal-adapter PRIVATE
   "${CMAKE_CURRENT_SOURCE_DIR}"
   "${CMAKE_CURRENT_SOURCE_DIR}/.."
   "${CMAKE_CURRENT_SOURCE_DIR}/../../.."
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../compiler"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../compiler/pp"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../gl"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../raster"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../shader"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../util"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../generic"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../GLES2"
   "${CMAKE_CURRENT_SOURCE_DIR}/../../../reflect"
)

# No ARC by request; use manual retain/release in the .m.
target_compile_options( aex-metal-adapter PRIVATE -fno-objc-arc)

set_target_properties( aex-metal-adapter PROPERTIES
   POSITION_INDEPENDENT_CODE TRUE
)

find_library( METAL_FRAMEWORK Metal)
find_library( FOUNDATION_FRAMEWORK Foundation)
if( METAL_FRAMEWORK )
   target_link_libraries( aex-metal-adapter PUBLIC "${METAL_FRAMEWORK}")
endif()
if( FOUNDATION_FRAMEWORK )
   target_link_libraries( aex-metal-adapter PUBLIC "${FOUNDATION_FRAMEWORK}")
endif()
