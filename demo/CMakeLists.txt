cmake_minimum_required( VERSION 3.13...99.99)

project( demo C)

set( MULLE_PROJECT_TYPE "Executable")

### mulle-sde environment

# add cmake module paths to search path
list( INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_SOURCE_DIR}/cmake/share")
list( INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_SOURCE_DIR}/cmake/reflect")
list( INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_SOURCE_DIR}/cmake")


include( Environment)

include( Files)

# The demo compiles the library sources and, on platforms without a system
# <GLES2/gl2.h> (e.g. mingw), the GLES2 wrapper falls back to the Khronos
# headers fetched into ../3rdparty/khronos by 3rdparty/fetch-khronos-headers.sh
# (not stored in the repository). Those headers use
# #include <GLES2/...> / <KHR/...>, so their parent directory must be on the
# include path. Only add it when the fetched tree is present (in-tree build).
if( EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../3rdparty/khronos")
   include_directories( "${CMAKE_CURRENT_SOURCE_DIR}/../3rdparty/khronos")
endif()

include( IDESupport OPTIONAL)

include( Dependencies OPTIONAL)

foreach( SOURCE ${SOURCES})
   # get rid off src/main- prefix and .m suffix
   #             offset 9  length -9 - 2
   # ignore library "main.c" and "main.m" files, just in case
   #
   if( NOT (SOURCE MATCHES ".*/main\\.[cm]$"))
      if( SOURCE MATCHES "^src/main-")
         list( APPEND DEMO_MAIN_SOURCES "${SOURCE}")
      else()
         list( APPEND DEMO_OTHER_SOURCES "${SOURCE}")
      endif()
   endif()
endforeach()

# The Metal backend's device/draw code is Objective-C (see
# ../src/backend/metal/aex_metal_adapter.m). The library builds it as its own
# static library, but this demo compiles the library sources directly, so it has
# to compile the adapter too and link the Metal/Foundation frameworks.
if( APPLE AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../src/backend/metal/aex_metal_adapter.m")
   enable_language( OBJC)
   list( APPEND DEMO_OTHER_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../src/backend/metal/aex_metal_adapter.m")
   find_library( AEX_METAL_FRAMEWORK Metal)
   find_library( AEX_FOUNDATION_FRAMEWORK Foundation)
   if( AEX_METAL_FRAMEWORK)
      link_libraries( "${AEX_METAL_FRAMEWORK}")
   endif()
   if( AEX_FOUNDATION_FRAMEWORK)
      link_libraries( "${AEX_FOUNDATION_FRAMEWORK}")
   endif()
endif()

# Vulkan is normally Linux-only (src/backend/aex_vulkan_backend.c guards on
# <vulkan/vulkan.h>). On macOS it can be turned on opt-in with a LunarG loader +
# MoltenVK:
#   mulle-sde -d demo -DCMAKEFLAGS='-DAEX_VULKAN=ON' craft
# Default OFF, so a stock macOS build keeps the Linux-only stub. The library has
# the same option.
option( AEX_VULKAN "Enable the Vulkan backend via MoltenVK on macOS" OFF)
if( APPLE AND AEX_VULKAN)
   find_path( AEX_VULKAN_INCLUDE_DIR vulkan/vulkan.h
              PATHS /usr/local/include /opt/homebrew/include)
   find_library( AEX_VULKAN_LIBRARY vulkan
                 PATHS /usr/local/lib /opt/homebrew/lib)
   if( AEX_VULKAN_INCLUDE_DIR AND AEX_VULKAN_LIBRARY)
      message( STATUS "Vulkan (MoltenVK) enabled: ${AEX_VULKAN_LIBRARY}")
      include_directories( "${AEX_VULKAN_INCLUDE_DIR}")
      link_libraries( "${AEX_VULKAN_LIBRARY}")
   else()
      message( STATUS "Vulkan not found; aex_vulkan_backend stays a stub" )
   endif()
endif()

foreach( MAIN_SOURCE ${DEMO_MAIN_SOURCES})
   string( LENGTH "${MAIN_SOURCE}" MAIN_SOURCE_LENGTH)
   math( EXPR MAIN_SOURCE_LENGTH "${MAIN_SOURCE_LENGTH} - 11")
   string( SUBSTRING "${MAIN_SOURCE}" 9 ${MAIN_SOURCE_LENGTH} EXECUTABLE_NAME)

   set( SOURCES "${MAIN_SOURCE}" ${DEMO_OTHER_SOURCES})
   include( Executable)
   include( InstallExecutable)
   include( FinalOutput OPTIONAL)
   # only for Executable
   include( Motd OPTIONAL)
endforeach()

