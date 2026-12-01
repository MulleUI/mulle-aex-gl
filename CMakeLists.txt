# Modified by Nat: new mulle-sde/CMake build definition for the fork, replacing the upstream Visual Studio project files (2026).

#
# You rarely need to edit this file. To add or remove files in your
# project edit the "src" folders contents and run `mulle-sde reflect`
#
#
# A convenient way to add a new source file is:
#    mulle-sde add src/foo.c
#
cmake_minimum_required( VERSION 3.30...99.99)

project( mulle-aex-gl VERSION 0.0.1 LANGUAGES C)

# Force-link this library into its consumers. Objective-C libraries with
# atinit/atexit constructors want this ON, so their objects end up in the
# consumer even when no symbol of them is referenced. A plain C library that
# has no such constructors should turn it OFF, so consumers do not
# whole-archive it needlessly.
option( MULLE_LIBRARY_FORCE_LINK
        "Force-link this library into consumers"
        ON)

# if use embedded project with symlinks and you want to distribute their
# headers you probably need to turn this on
SET( RESOLVE_INSTALLABLE_HEADER_SYMLINKS OFF CACHE BOOL "Copy headers as files")

# The narrow, headless EGL shim in src/egl_impl.{c,h}. Off by default: without
# it the library exports no egl* symbols and behaves exactly as before. Turn it
# on for the headless suites (piglit, deqp) and for test/100-egl:
#
#    mulle-sde -DCMAKEFLAGS='-DAEX_EGL=ON' test craft
#
option( AEX_EGL "Build the narrow headless EGL/GLES2 shim (HAVE_AEX_EGL)" OFF)

set( MULLE_PROJECT_TYPE "Library")

### mulle-sde environment

set( MULLE_SDE_REFLECT_DIR "reflect")

if( NOT MULLE_SOURCETREE_CONFIG_NAME)
   set( MULLE_SOURCETREE_CONFIG_NAME "$ENV{MULLE_SOURCETREE_CONFIG_NAME}")
endif()
if( MULLE_SOURCETREE_CONFIG_NAME)
   set( MULLE_SDE_REFLECT_DIR "reflect.${MULLE_SOURCETREE_CONFIG_NAME}")
endif()

# add cmake module paths to search path
list( INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_SOURCE_DIR}/cmake/share")
list( INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_SOURCE_DIR}/cmake/${MULLE_SDE_REFLECT_DIR}")
list( INSERT CMAKE_MODULE_PATH 0 "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include( Environment)

include( Files)

#
# IDE support only makes sense in a mulle-sde build, and USE_DEPENDENCY_DIR
# is currently the best indicator we have for that
#
if( USE_DEPENDENCY_DIR)
   include( IDESupport OPTIONAL)
endif()


if( "${MULLE_PROJECT_TYPE}" STREQUAL "Executable")

   ### Executable

   include( Dependencies)
   include( Executable)

   # use EXECUTABLE_COMPILE_TARGET for compiler options
   target_compile_definitions( "${EXECUTABLE_COMPILE_TARGET}" PUBLIC)
   target_compile_options( "${EXECUTABLE_COMPILE_TARGET}" PUBLIC)
   # use EXECUTABLE_LINK_TARGET for linker options
   if( LINK_PHASE)
      target_link_options( "${EXECUTABLE_LINK_TARGET}" PUBLIC)
   endif()

   include( InstallExecutable)

   # only for Executable
   include( Motd OPTIONAL)


elseif( "${MULLE_PROJECT_TYPE}" STREQUAL "Framework")

   ### Framework

   if( LINK_PHASE)
      include( Dependencies)
   endif()

   include( Framework)
   include( InstallFramework)

elseif( "${MULLE_PROJECT_TYPE}" STREQUAL "Library")

   ### Library

   if( HEADER_PHASE)
      install( FILES ${INSTALL_PUBLIC_HEADERS}  DESTINATION "include/${PROJECT_NAME}")
      install( FILES ${INSTALL_PRIVATE_HEADERS} DESTINATION "include/${PROJECT_NAME}")
      install( FILES ${INSTALL_CMAKE_INCLUDES}  DESTINATION "include/${PROJECT_NAME}/cmake")

      # GLES2 compatibility shim for the software backend. Installed at the
      # include root so <GLES2/gl2.h> resolves to it before the system header.
      install( FILES src/GLES2/gl2.h src/GLES2/gl2ext.h DESTINATION "include/GLES2")

      # short cut out
      if( NOT COMPILE_PHASE AND NOT LINK_PHASE)
         return()
      endif()
   endif()

   if( LINK_PHASE)
      include( Dependencies OPTIONAL)
   endif()

   include( Library)

   # Apple-only Metal backend adapter. Kept out of reflected sources so the
   # project stays pure C; the adapter is a small ObjC static library behind a
   # C-visible interface used by src/backend/aex_metal_backend.c.
   if( APPLE)
      add_subdirectory( src/backend/metal)
      if( TARGET "${LIBRARY_NAME}")
         target_link_libraries( "${LIBRARY_NAME}" PRIVATE aex-metal-adapter)
      endif()
   endif()

   # Vulkan is normally Linux-only (src/backend/aex_vulkan_backend.c guards on
   # <vulkan/vulkan.h>). On macOS it can be turned on opt-in with a LunarG
   # loader + MoltenVK:
   #   mulle-sde -DCMAKEFLAGS='-DAEX_VULKAN=ON' craft
   # Default OFF, so a stock macOS build keeps the Linux-only stub. The demo/
   # project has the same option.
   option( AEX_VULKAN "Enable the Vulkan backend via MoltenVK on macOS" OFF)
   if( APPLE AND AEX_VULKAN)
      find_path( AEX_VULKAN_INCLUDE_DIR vulkan/vulkan.h
                 PATHS /usr/local/include /opt/homebrew/include)
      find_library( AEX_VULKAN_LIBRARY vulkan
                    PATHS /usr/local/lib /opt/homebrew/lib)
      if( AEX_VULKAN_INCLUDE_DIR AND AEX_VULKAN_LIBRARY)
         message( STATUS "Vulkan (MoltenVK) enabled: ${AEX_VULKAN_LIBRARY}")
         target_include_directories( "${LIBRARY_COMPILE_TARGET}" PRIVATE
                                     "${AEX_VULKAN_INCLUDE_DIR}")
         if( TARGET "${LIBRARY_LINK_TARGET}")
            get_filename_component( AEX_VULKAN_LIBRARY_DIR "${AEX_VULKAN_LIBRARY}" DIRECTORY)
            target_link_libraries( "${LIBRARY_LINK_TARGET}" PRIVATE
                                   "${AEX_VULKAN_LIBRARY}")
            # libvulkan installs with an @rpath install name; an installed shared
            # library has its build rpath stripped, so keep the loader directory
            # in the install rpath explicitly.
            set_target_properties( "${LIBRARY_LINK_TARGET}" PROPERTIES
                                   INSTALL_RPATH "${AEX_VULKAN_LIBRARY_DIR}")
         endif()
      else()
         message( STATUS "Vulkan not found; aex_vulkan_backend stays a stub" )
      endif()
   endif()

   # use LIBRARY_COMPILE_TARGET for compiler options
   target_compile_definitions( "${LIBRARY_COMPILE_TARGET}" PUBLIC)
   if( AEX_EGL)
      target_compile_definitions( "${LIBRARY_COMPILE_TARGET}" PRIVATE HAVE_AEX_EGL=1)
   endif()
   target_compile_options( "${LIBRARY_COMPILE_TARGET}" PUBLIC)
   # use LIBRARY_LINK_TARGET for linker options
   if( LINK_PHASE)
      target_link_options( "${LIBRARY_LINK_TARGET}" PUBLIC)
   endif()

   #
   # The headless EGL shim as its own shared object.
   #
   # piglit and deqp find EGL by name, not by linking this project: deqp's
   # Linux display factory dlopens "libEGL.so" and piglit links -lEGL after a
   # pkg-config check. This project's normal artifact is a static library, and
   # a static archive cannot be dlopened, so when AEX_EGL is on, build a
   # self-contained libEGL.so from the same object files. The object files
   # already carry the egl* entry points (src/egl/egl_impl.c compiles them under
   # HAVE_AEX_EGL) and every aex_gl_es2_* they dispatch to.
   #
   # It is a copy, not a facade: the suite loads libEGL.so and nothing else,
   # and resolves the GL entry points through eglGetProcAddress (deqp via
   # EGL_KHR_get_all_proc_addresses, piglit by falling back to it). Off by
   # default; nothing is built or installed unless -DAEX_EGL=ON.
   #
   if( AEX_EGL AND NOT WIN32)
      set( AEX_EGL_OBJECTS $<TARGET_OBJECTS:${LIBRARY_COMPILE_TARGET}>)
      if( STAGE2_SOURCES)
         list( APPEND AEX_EGL_OBJECTS $<TARGET_OBJECTS:${LIBRARY_STAGE2_TARGET}>)
      endif()

      add_library( aex-egl SHARED ${AEX_EGL_OBJECTS})
      set_target_properties( aex-egl PROPERTIES
         OUTPUT_NAME "EGL"
         VERSION "1.4.0"
         SOVERSION 1
         POSITION_INDEPENDENT_CODE TRUE)
      target_link_libraries( aex-egl PRIVATE
         ${DEPENDENCY_LIBRARIES}
         ${DEPENDENCY_FRAMEWORKS}
         ${OS_SPECIFIC_LIBRARIES}
         ${OS_SPECIFIC_FRAMEWORKS}
         ${ALL_LOAD_DEPENDENCY_LIBRARIES}
         ${ALL_LOAD_OS_SPECIFIC_LIBRARIES})
      if( APPLE)
         target_link_libraries( aex-egl PRIVATE aex-metal-adapter)
      endif()
      add_dependencies( aex-egl ${LIBRARY_COMPILE_TARGET})

      install( TARGETS aex-egl
               LIBRARY DESTINATION "lib"
               RUNTIME DESTINATION "bin")
   endif()

   include( InstallLibrary)

   if( LINK_PHASE)
      #
      # In a mulle-sde build the headers are installed into the SDK, so this
      # path is only for plain cmake consumers
      #
      if( NOT USE_DEPENDENCY_DIR)
         include( AddSubdirectorySupport)
      endif()
      include( FindPackageSupport)

      #
      # Force-link propagation for force-linkable initialization libraries.
      # Controlled by MULLE_LIBRARY_FORCE_LINK (default ON, see above) and a
      # silent no-op below CMake 3.24, so it is safe for every project.
      #
      include( AllLoadSupport)
   endif()

else()

   message( ERROR "Unknown project type \"${MULLE_PROJECT_TYPE}\"")

endif()



include( FinalOutput OPTIONAL)
