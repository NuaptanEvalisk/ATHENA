
###############################################################################
#
# MODULE      : CMakeLists.txt
# DESCRIPTION : CMake file for ATHENA
# COPYRIGHT   : (C) 2008-2009  Massimiliano Gubinelli
#               (C) 2017-2020  Darcy Shen
#
# This software falls under the GNU general public license version 3 or later.
# It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
# in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.


# The name of our project is "TEXMACS". CMakeLists files in this project can
# refer to the root source directory of the project as ${ATHENA_SOURCE_DIR} and
# to the root binary directory of the project as ${ATHENA_BINARY_DIR}.


### --------------------------------------------------------------------
### Basic settings (project independent)
### --------------------------------------------------------------------

cmake_minimum_required (VERSION 3.13)
if (POLICY CMP0167)
  cmake_policy (SET CMP0167 NEW)
endif ()

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_AUTOMOC ON)
set (CMAKE_INCLUDE_CURRENT_DIR ON)

if (NOT CMAKE_BUILD_TYPE)
  set (CMAKE_BUILD_TYPE Debug CACHE STRING
    "Choose the type of build, options are: None Debug Release RelWithDebInfo MinSizeRel."
    FORCE)
endif (NOT CMAKE_BUILD_TYPE)

#INCLUDE(CMakeDetermineSystem)

# Configure CCache if available
find_program (CCACHE_FOUND ccache)
if (CCACHE_FOUND)
  set_property (GLOBAL PROPERTY RULE_LAUNCH_COMPILE ccache)
  set_property (GLOBAL PROPERTY RULE_LAUNCH_LINK ccache)
endif (CCACHE_FOUND)


### --------------------------------------------------------------------
### Project name
### --------------------------------------------------------------------

if (CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set (CMAKE_OSX_DEPLOYMENT_TARGET "27.0" CACHE STRING "Minimum iPadOS version")
  set (CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "iPadOS target architecture")
endif ()
project (ATHENA CXX C) # check for C/C++ compiler

set (ATHENA_APP_VERSION "0.13")

option (ATHENA_BUILD_HODARIUM_NODE_ONLY
  "Build the headless Hodarium node without the desktop runtime" OFF)
if (ATHENA_BUILD_HODARIUM_NODE_ONLY)
  include ("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HodariumNode.cmake")
  return ()
endif ()

set (PACKAGE ATHENA)
set (CMAKE_MODULE_PATH ${ATHENA_SOURCE_DIR}/cmake)
include (AthenaPlatform)
configure_file (src/Infrastructure/athena_platform.hpp.cmake
                src/Infrastructure/athena_platform.hpp @ONLY)

set (ATHENA_VERSION ${ATHENA_APP_VERSION})

set (DEVEL_VERSION ${ATHENA_VERSION})
set (DEVEL_RELEASE "1")
set (STABLE_VERSION ${ATHENA_VERSION})
set (STABLE_RELEASE "1")
set (ATHENA_REVISION ${ATHENA_VERSION})

if (CMAKE_BUILD_TYPE STREQUAL "")
  set (ATHENA_BUILD_TYPE "Default")
else ()
  set (ATHENA_BUILD_TYPE "${CMAKE_BUILD_TYPE}")
endif ()
set (ATHENA_COMPILER
  "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")


### --------------------------------------------------------------------
### Options
### --------------------------------------------------------------------
if (NOT ATHENA_GUI)
  set (ATHENA_GUI "Qt" CACHE STRING "ATHENA GUI (Qt6)")
endif (NOT ATHENA_GUI)
if (NOT (ATHENA_GUI STREQUAL "Qt" OR ATHENA_GUI STREQUAL "Qt6"))
  message (FATAL_ERROR
    "Unsupported ATHENA_GUI='${ATHENA_GUI}'. "
    "ATHENA requires Qt6; use ATHENA_GUI=Qt or ATHENA_GUI=Qt6.")
endif ()

find_package (mimalloc REQUIRED)
if (ATHENA_PLATFORM_IPADOS AND TARGET mimalloc-static AND NOT TARGET mimalloc)
  # mimalloc's static-only install exports `mimalloc-static`, while ATHENA's
  # existing desktop graph links the package's shared `mimalloc` target.
  # Keep the consumer target stable and adapt only the iPadOS package shape.
  add_library (mimalloc INTERFACE)
  target_link_libraries (mimalloc INTERFACE mimalloc-static)
endif ()
find_package (Boost CONFIG REQUIRED)

function (athena_link_allocator target)
  target_link_libraries (${target} PRIVATE mimalloc)
  get_target_property (_allocator_type mimalloc TYPE)
  if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
      _allocator_type STREQUAL "SHARED_LIBRARY")
    # CMake can retain the last transitive occurrence of a shared library.
    # Keep the allocator first in ELF DT_NEEDED so SYCL finalizers can still
    # allocate after the application and its other libraries have shut down.
    target_link_options (${target} BEFORE PRIVATE
      "LINKER:--push-state,--no-as-needed"
      "$<TARGET_FILE:mimalloc>"
      "LINKER:--pop-state")
  endif ()
endfunction ()

option (QTPIPES "use Qt pipes" ON)
if (ATHENA_PLATFORM_IPADOS)
  set (QTPIPES OFF CACHE BOOL "Qt pipe/process links are unavailable on iPadOS" FORCE)
endif ()

option (ATHENA_ENABLE_TSAN
  "Instrument ATHENA with ThreadSanitizer" OFF)

function (athena_write_build_fingerprint path content)
  set (previous "")
  if (EXISTS "${path}")
    file (READ "${path}" previous)
  endif ()
  if (NOT previous STREQUAL "${content}")
    file (WRITE "${path}" "${content}")
  endif ()
endfunction ()

option (ATHENA_BUNDLE_CODEX
  "Bundle a redistributable Codex executable with ATHENA" OFF)
set (ATHENA_CODEX_BINARY "" CACHE FILEPATH
  "Codex executable to bundle when ATHENA_BUNDLE_CODEX is enabled")
set (ATHENA_CODEX_LICENSE_FILE "" CACHE FILEPATH
  "Codex license file to bundle when ATHENA_BUNDLE_CODEX is enabled")
if (ATHENA_BUNDLE_CODEX)
  if (NOT ATHENA_ENABLE_CODEX_BRIDGE)
    message (FATAL_ERROR "Codex is not available in the iPadOS target")
  endif ()
  if (NOT EXISTS "${ATHENA_CODEX_BINARY}")
    message (FATAL_ERROR
      "ATHENA_BUNDLE_CODEX requires ATHENA_CODEX_BINARY")
  endif ()
  if (NOT EXISTS "${ATHENA_CODEX_LICENSE_FILE}")
    message (FATAL_ERROR
      "ATHENA_BUNDLE_CODEX requires ATHENA_CODEX_LICENSE_FILE")
  endif ()
endif ()

find_package (SQLite3 REQUIRED)
set (USE_SQLITE3 ON CACHE BOOL "Use SQLite3" FORCE)
set (LINKED_SQLITE3 ON CACHE BOOL "Use Linked SQLite3" FORCE)

find_package (Python3 REQUIRED COMPONENTS Interpreter)
find_package (VTK 9.4 REQUIRED COMPONENTS
  CommonCore
  CommonDataModel
  IOImage
  RenderingCore
  RenderingOpenGL2)
set (ATHENA_VTK_LIBRARIES
  VTK::CommonCore
  VTK::CommonDataModel
  VTK::IOImage
  VTK::RenderingCore
  VTK::RenderingOpenGL2)
if (NOT APPLE AND NOT WIN32)
  find_program (PATCHELF_EXECUTABLE patchelf REQUIRED)
endif ()

find_package (Freetype REQUIRED)

option (USE_IMLIB2 "use Imlib2" OFF)
if (USE_IMLIB2)
  find_package(Imlib2)
  option (LINKED_IMLIB2 "linked Imlib2" ON)
endif (USE_IMLIB2)

option (PDFHUMMUS_NO_TIFF "Disable TIFF in PDF Hummus" ON)

set (USE_GMP ON CACHE BOOL "use GMP" FORCE)
find_package (GMP REQUIRED)

set (USE_GNUTLS ON CACHE BOOL "use GnuTLS" FORCE)
find_package (GnuTLS REQUIRED)
set (LINKED_GNUTLS ON CACHE BOOL "Use Linked GnuTLS" FORCE)

if (WIN32)
  option (OS_MINGW "Using OS MINGW" ON)
  if (CMAKE_SIZEOF_VOID_P EQUAL 8)
    set (OS_MINGW64 1)
  endif ()
else (WIN32)
  option (OS_MINGW "Using OS MINGW" OFF)
endif (WIN32)

if (ATHENA_PLATFORM_MACOS)
  set (MACOSX_EXTENSIONS 1)
  set (OS_MACOS 1)
  option (MACOS_QT_MENU "Disable MacOS native menu" OFF)
endif ()


### --------------------------------------------------------------------
### Include standard modules
### --------------------------------------------------------------------

include (CheckFunctionExists)
include (CheckLibraryExists)
include (CheckIncludeFile)
include (CheckTypeSize)
include (FindPkgConfig)
include (CheckCSourceCompiles)

if (ATHENA_PLATFORM_IPADOS)
  pkg_check_modules (GNUTLS_IPADOS REQUIRED gnutls)
  find_library (ATHENA_FREETYPE_BZIP2_LIBRARY bz2 REQUIRED)
  find_library (ATHENA_FREETYPE_BROTLI_DEC_LIBRARY brotlidec REQUIRED)
  find_library (ATHENA_FREETYPE_BROTLI_COMMON_LIBRARY brotlicommon REQUIRED)
  find_library (ATHENA_ICU_DATA_LIBRARY icudata REQUIRED)
  find_library (ATHENA_GNUTLS_SECURITY_FRAMEWORK Security REQUIRED)
  find_library (ATHENA_GNUTLS_COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
  set (ATHENA_GNUTLS_IPADOS_LINK_OPTIONS
    ${GNUTLS_IPADOS_STATIC_LDFLAGS_OTHER})
  list (REMOVE_ITEM ATHENA_GNUTLS_IPADOS_LINK_OPTIONS
    "-framework" "Security" "CoreFoundation")
  list (FIND ATHENA_GNUTLS_IPADOS_LINK_OPTIONS "-framework"
    ATHENA_GNUTLS_IPADOS_UNHANDLED_FRAMEWORK)
  if (NOT ATHENA_GNUTLS_IPADOS_UNHANDLED_FRAMEWORK EQUAL -1)
    message (FATAL_ERROR
      "Unhandled framework flag in static iPadOS GnuTLS linker options: "
      "${GNUTLS_IPADOS_STATIC_LDFLAGS_OTHER}")
  endif ()
  add_library (athena_gnutls_ipados INTERFACE)
  target_include_directories (athena_gnutls_ipados INTERFACE
    ${GNUTLS_IPADOS_INCLUDE_DIRS})
  target_link_directories (athena_gnutls_ipados INTERFACE
    ${GNUTLS_IPADOS_STATIC_LIBRARY_DIRS})
  target_link_libraries (athena_gnutls_ipados INTERFACE
    ${GNUTLS_IPADOS_STATIC_LIBRARIES}
    ${ATHENA_GNUTLS_SECURITY_FRAMEWORK}
    ${ATHENA_GNUTLS_COREFOUNDATION_FRAMEWORK})
  target_link_options (athena_gnutls_ipados INTERFACE
    ${ATHENA_GNUTLS_IPADOS_LINK_OPTIONS})
endif ()

pkg_check_modules (SPDLOG REQUIRED IMPORTED_TARGET spdlog)
pkg_check_modules (HARFBUZZ REQUIRED IMPORTED_TARGET harfbuzz)
pkg_check_modules (HUNSPELL REQUIRED IMPORTED_TARGET hunspell>=1.7)
pkg_check_modules (LMDB REQUIRED IMPORTED_TARGET lmdb)
find_package (ICU REQUIRED COMPONENTS uc i18n)
find_path (NLOHMANN_JSON_INCLUDE_DIR nlohmann/json.hpp REQUIRED)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_path (ATHENA_OPENVINO_INCLUDE_DIR openvino/openvino.hpp)
  find_library (ATHENA_OPENVINO_RUNTIME_LIBRARY NAMES openvino)
  if (ATHENA_OPENVINO_INCLUDE_DIR AND ATHENA_OPENVINO_RUNTIME_LIBRARY)
    set (ATHENA_OPENVINO_RUNTIME_FOUND TRUE)
  else ()
    set (ATHENA_OPENVINO_RUNTIME_FOUND FALSE)
  endif ()
endif ()
if (ATHENA_ENABLE_LOCAL_INFERENCE)
pkg_check_modules (LLAMA QUIET IMPORTED_TARGET llama)
if (UNIX AND NOT APPLE)
  pkg_check_modules (FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
  add_definitions (-DUSE_FONTCONFIG)
endif ()
set (LLAMA_CPP_SOURCE_DIR "" CACHE PATH
  "llama.cpp source tree, needed for common/common.h")
if (LLAMA_CPP_SOURCE_DIR STREQUAL "" AND DEFINED ENV{LLAMA_CPP_SOURCE_DIR})
  set (LLAMA_CPP_SOURCE_DIR "$ENV{LLAMA_CPP_SOURCE_DIR}")
endif ()
find_path (LLAMA_COMMON_INCLUDE_DIR common.h
  HINTS
    ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES common)
find_path (LLAMA_JSON_INCLUDE_DIR nlohmann/json_fwd.hpp
  HINTS
    ${LLAMA_CPP_SOURCE_DIR}
    ${LLAMA_COMMON_INCLUDE_DIR}/..
  PATH_SUFFIXES vendor)
find_path (LLAMA_CPP_INCLUDE_DIR llama.h
  HINTS
    ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES include
  NO_DEFAULT_PATH)
find_library (LLAMA_COMMON_LIBRARY
  NAMES llama-common common
  HINTS
    ${LLAMA_LIBRARY_DIRS}
    ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES lib lib64 build/common build/bin)
find_library (LLAMA_CPP_LIBRARY
  NAMES llama
  HINTS
    ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES lib lib64 build/bin
  NO_DEFAULT_PATH)
find_library (LLAMA_GGML_LIBRARY
  NAMES ggml
  HINTS ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES lib lib64 build/bin
  NO_DEFAULT_PATH)
find_library (LLAMA_GGML_BASE_LIBRARY
  NAMES ggml-base
  HINTS ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES lib lib64 build/bin
  NO_DEFAULT_PATH)
find_library (LLAMA_GGML_CPU_LIBRARY
  NAMES ggml-cpu
  HINTS ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES lib lib64 build/bin
  NO_DEFAULT_PATH)
find_library (LLAMA_GGML_SYCL_LIBRARY
  NAMES ggml-sycl
  HINTS ${LLAMA_CPP_SOURCE_DIR}
  PATH_SUFFIXES lib lib64 build/bin
  NO_DEFAULT_PATH)
if (NOT LLAMA_CPP_SOURCE_DIR STREQUAL "" AND
    LLAMA_CPP_LIBRARY AND LLAMA_CPP_INCLUDE_DIR)
  # Keep llama.h, common.a, and libllama from one source tree. Mixing the
  # pkg-config runtime with a source-tree common library is ABI-unsafe and also
  # prevents source-tree GPU backends such as SYCL from being used at runtime.
  if (NOT LLAMA_GGML_LIBRARY OR NOT LLAMA_GGML_BASE_LIBRARY)
    message (FATAL_ERROR
      "The selected llama.cpp source build has no matching ggml runtime.")
  endif ()
  set (ATHENA_LLAMA_LIBRARIES
    ${LLAMA_COMMON_LIBRARY}
    ${LLAMA_CPP_LIBRARY}
    ${LLAMA_GGML_LIBRARY})
  if (LLAMA_GGML_CPU_LIBRARY)
    list (APPEND ATHENA_LLAMA_LIBRARIES ${LLAMA_GGML_CPU_LIBRARY})
  endif ()
  if (LLAMA_GGML_SYCL_LIBRARY)
    list (APPEND ATHENA_LLAMA_LIBRARIES ${LLAMA_GGML_SYCL_LIBRARY})
  endif ()
  list (APPEND ATHENA_LLAMA_LIBRARIES ${LLAMA_GGML_BASE_LIBRARY})
  set (ATHENA_LLAMA_INCLUDE_DIR ${LLAMA_CPP_INCLUDE_DIR})
elseif (LLAMA_FOUND)
  set (ATHENA_LLAMA_LIBRARIES
    PkgConfig::LLAMA
    ${LLAMA_COMMON_LIBRARY})
  set (ATHENA_LLAMA_INCLUDE_DIR "")
else ()
  message (FATAL_ERROR
    "llama.cpp is required. Provide a coherent source build through "
    "-DLLAMA_CPP_SOURCE_DIR or install its pkg-config package.")
endif ()
if (NOT LLAMA_COMMON_INCLUDE_DIR OR NOT LLAMA_COMMON_LIBRARY)
  message (FATAL_ERROR
    "llama.cpp common support is required for ATHENA RAG embeddings. "
    "Install/build llama.cpp common, or configure with "
    "-DLLAMA_CPP_SOURCE_DIR=/path/to/llama.cpp. "
    "Found common.h='${LLAMA_COMMON_INCLUDE_DIR}', "
    "library='${LLAMA_COMMON_LIBRARY}'.")
endif ()
if (NOT LLAMA_JSON_INCLUDE_DIR)
  message (FATAL_ERROR
    "llama.cpp chat templates require its vendored nlohmann JSON headers. "
    "Configure LLAMA_CPP_SOURCE_DIR to the matching llama.cpp source tree.")
endif ()
else ()
  set (ATHENA_LLAMA_LIBRARIES "")
  set (ATHENA_LLAMA_INCLUDE_DIR "")
  set (LLAMA_COMMON_INCLUDE_DIR "")
  set (LLAMA_JSON_INCLUDE_DIR "")
  message (STATUS "ATHENA local inference disabled for this target")
endif ()

find_path (RESVGQT_INCLUDE_DIR ResvgQt.h)
find_library (RESVG_LIBRARY resvg)
if (NOT RESVGQT_INCLUDE_DIR OR NOT RESVG_LIBRARY)
  message (FATAL_ERROR
    "resvg and ResvgQt.h are required for ATHENA SVG rendering. "
    "Install resvg/ResvgQt development packages or provide "
    "RESVGQT_INCLUDE_DIR/RESVG_LIBRARY.")
endif ()
include(FetchContent)
### --------------------------------------------------------------------
### Persistent native contract snapshots (Immer 0.9.1, Boost-1.0)
### --------------------------------------------------------------------
set(immer_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(immer_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(immer_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(immer_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  immer
  GIT_REPOSITORY https://github.com/arximboldi/immer.git
  GIT_TAG        160f0d7025321e5dc1fc3f0b7742ca7621d43981
)
FetchContent_MakeAvailable(immer)
set_property(DIRECTORY "${immer_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
get_target_property(ATHENA_IMMER_INCLUDE_DIRS immer INTERFACE_INCLUDE_DIRECTORIES)
set_property(TARGET immer APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
  ${ATHENA_IMMER_INCLUDE_DIRS})
### --------------------------------------------------------------------
### Luau compiler and bytecode VM (namespace sorters; no native CodeGen/JIT)
### --------------------------------------------------------------------
# Official Luau 0.741 is MIT licensed. Its required notice is shipped at
# ATHENA/misc/licenses/luau/LICENSE.txt. Only compiler + bytecode VM targets are
# linked; ATHENA does not enable or link Luau.CodeGen.
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_SHARED OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  luau
  GIT_REPOSITORY https://github.com/luau-lang/luau.git
  GIT_TAG        2d88f9b5facaa9e4ec91247b39ae8251bd49a244
  GIT_SHALLOW    TRUE
)
set(ATHENA_SAVED_AUTOMOC ${CMAKE_AUTOMOC})
set(CMAKE_AUTOMOC OFF)
FetchContent_MakeAvailable(luau)
set(CMAKE_AUTOMOC ${ATHENA_SAVED_AUTOMOC})
unset(ATHENA_SAVED_AUTOMOC)

### --------------------------------------------------------------------
### HTML5 DOM, parser and serializer (Lexbor 3.0.1, Apache-2.0)
### --------------------------------------------------------------------
set(LEXBOR_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_UTILS OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(LEXBOR_INSTALL_HEADERS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  lexbor
  GIT_REPOSITORY https://github.com/lexbor/lexbor.git
  GIT_TAG        7e278c0188489bfce6b71ced0cc900cbb31e6244
)
FetchContent_MakeAvailable(lexbor)
set_property(DIRECTORY "${lexbor_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
set_target_properties(lexbor_static PROPERTIES
  AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)


### --------------------------------------------------------------------
### Check for standard functionalities
### --------------------------------------------------------------------
check_type_size (FILE HAVE_FILE)
check_type_size (intptr_t HAVE_INTPTR_T)
check_type_size (time_t HAVE_TIME_T)
check_include_file (inttypes.h HAVE_INTTYPES_H)
check_include_file (memory.h HAVE_MEMORY_H)
check_include_file (stdlib.h HAVE_STDLIB_H)
check_include_file (strings.h HAVE_STRINGS_H)
check_include_file (string.h HAVE_STRING_H)
check_include_file (sys/stat.h HAVE_SYS_STAT_H)
check_include_file (unistd.h HAVE_UNISTD_H)
check_include_file (pty.h HAVE_PTY_H)
check_include_file (util.h HAVE_UTIL_H)
check_function_exists (gettimeofday HAVE_GETTIMEOFDAY)


### --------------------------------------------------------------------
### Check for dl library
### --------------------------------------------------------------------

check_function_exists (dlopen HAVE_DLOPEN)

if (NOT ${HAVE_DLOPEN})
  check_library_exists (dl dlopen "" HAVE_DLOPEN)
  if (${HAVE_DLOPEN})
    set (CONFIG_BDL "-ldl")
  endif (${HAVE_DLOPEN})
endif (NOT ${HAVE_DLOPEN})

if (NOT ${HAVE_DLOPEN})
  check_library_exists (dld dld_link "" HAVE_DLOPEN)
  if (${HAVE_DLOPEN})
    set (CONFIG_BDL "-ldl")
  endif (${HAVE_DLOPEN})
endif (NOT ${HAVE_DLOPEN})

if (NOT ${HAVE_DLOPEN})
  check_function_exists (shl_load HAVE_DLOPEN)
  if (${HAVE_DLOPEN})
    set (CONFIG_BDL "-ldl")
  endif (${HAVE_DLOPEN})
endif (NOT ${HAVE_DLOPEN})


if (${HAVE_DLOPEN})
  #SET(TM_DYNAMIC_LINKING 1) # dynamic linking works
endif (${HAVE_DLOPEN})

### --------------------------------------------------------------------
### Handle different systems case by case
### --------------------------------------------------------------------

set (CONFIG_OS "GNU_LINUX")
set (CONFIG_OS_SUFFIX "gnu-linux")
set (CONFIG_CXXTEMPLATE "")
set (CONFIG_STD_SETENV "#define STD_SETENV")
set (CONFIG_SO "so")
set (CONFIG_LIB_PATH "LD_LIBRARY_PATH")
set (CONFIG_CHMOD "chmod -f")
set (CONFIG_CXXOPTIMIZE "-O2")
set (CONFIG_BSTATIC "-Wl,-Bstatic")
set (CONFIG_BSHARED "-Wl,-Bdynamic")
set (CONFIG_BFLAGS "")
set (CONFIG_BPATH "-Wl,-rpath,")
set (CONFIG_WORD_LENGTH "4")
set (CONFIG_WORD_LENGTH_INC "3")
set (CONFIG_WORD_MASK "0xfffffffc")
set (CONFIG_MAX_FAST "260 // WORD_LENGTH more than power of 2")

check_type_size ("void*" SIZE_OF_VOIDP)

message (STATUS "Check if we are on a 64-bits computer")
if (${SIZE_OF_VOIDP} EQUAL 8)
  set (CONFIG_WORD_LENGTH "8")
  set (CONFIG_WORD_LENGTH_INC "7")
  set (CONFIG_WORD_MASK "0xfffffffffffffff8")
  set (CONFIG_MAX_FAST "264 // WORD_LENGTH more than power of 2")
endif (${SIZE_OF_VOIDP} EQUAL 8)


if (${CMAKE_SYSTEM_NAME} STREQUAL "Linux")
  message (STATUS "final adjustments for an Intel or AMD GNU/Linux host")
  set (CONFIG_CXXOPTIMIZE "-O3 -fexpensive-optimizations")
endif (${CMAKE_SYSTEM_NAME} STREQUAL "Linux")

if (${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")
  message (STATUS "final adjustments for an Intel or AMD GNU/BSD host")
  set (CONFIG_CXXOPTIMIZE "-O3 -fexpensive-optimizations")
endif (${CMAKE_SYSTEM_NAME} STREQUAL "FreeBSD")

if (${CMAKE_SYSTEM_NAME} STREQUAL "SunOS")
  message (STATUS "final adjustments for an Intel or AMS Solaris host")
  set (CONFIG_CXXOPTIMIZE "-O3 -fexpensive-optimizations")
  set (CONFIG_CXXOPTIMIZE "-O3")
  set (CONFIG_BPATH "-Wl,-R,")
endif (${CMAKE_SYSTEM_NAME} STREQUAL "SunOS")

if (${CMAKE_SYSTEM_NAME} STREQUAL "CYGWIN_NT-5.1")
  message (STATUS "final adjustments for cygwin host")
  set (CONFIG_OS "CYGWIN")
  set (CONFIG_BFLAGS "-Wl,-stack,8388608")
endif (${CMAKE_SYSTEM_NAME} STREQUAL "CYGWIN_NT-5.1")

### --------------------------------------------------------------------
### Package Data
### --------------------------------------------------------------------

set (PACKAGE_BUGREPORT 1)
set (PACKAGE_NAME 1)
set (PACKAGE_STRING 1)
set (PACKAGE_TARNAME 1)
set (PACKAGE_URL 1)
set (PACKAGE_VERSION 1)

### --------------------------------------------------------------------
### Memory allocation options
### --------------------------------------------------------------------

#if(${DISABLE_FASTALLOC})
#  set(NO_FAST_ALLOC 1)
#endif(${DISABLE_FASTALLOC})


### --------------------------------------------------------------------
### Experimental options
### --------------------------------------------------------------------

#  SET(EXPERIMENTAL 1)

### --------------------------------------------------------------------
###  Test for Libraries
### --------------------------------------------------------------------

find_package (PNG REQUIRED)
find_package (Iconv REQUIRED)
set (USE_ICONV ON CACHE BOOL "Use Iconv" FORCE)
find_package (ZLIB REQUIRED)
find_package (JPEG REQUIRED)
pkg_check_modules (ZSTD REQUIRED libzstd)
pkg_check_modules (LIBSODIUM REQUIRED libsodium)
if (NOT ATHENA_PLATFORM_IPADOS)
  pkg_check_modules (MAGICKWAND REQUIRED MagickWand)
  add_definitions (${MAGICKWAND_CFLAGS_OTHER})
endif ()

### --------------------------------------------------------------------
### Generate configure headers
### --------------------------------------------------------------------
set (DEBUG_ASSERT 1)

if (ATHENA_PLATFORM_IPADOS)
  # Ghostscript support is implemented through an external process and is used
  # only for PostScript/EPS import.  iPadOS does not permit that subprocess
  # model; native PDF export is independent of USE_GS.
  set (USE_GS 0)
else ()
  set (USE_GS 1)
  find_program (GS_EXECUTABLE NAMES gs gswin64c gswin32c REQUIRED)
  set (GS_EXE ${GS_EXECUTABLE})
  set (GS_FONTS ../share/ghostscript/fonts:/usr/share/fonts:)
  set (GS_LIB ../share/ghostscript/9.06/lib:)
endif ()

set (SIZEOF_VOID_P 8)
set (STDC_HEADERS 1)

if (WIN32)
  option (USE_STACK_TRACE "Use stack trace" OFF)
else (WIN32)
  option (USE_STACK_TRACE "Use stack trace" ON)
endif (WIN32)

set (CONFIG_STD_SETENV "#define STD_SETENV")
set (tm_orig ${ATHENA_SOURCE_DIR})
set (CONFIG_HOST_OS "linux-gnu") # TODO: should not be hard-coded
set (CONFIG_HOST_VENDOR "pc") # TODO: should not be hard-coded
set (CONFIG_HOST_CPU ${CMAKE_SYSTEM_PROCESSOR})
set (CONFIG_USER $ENV{USER})
string (TIMESTAMP CONFIG_DATE)
set (tm_devel ATHENA-${DEVEL_VERSION})
set (tm_stable ATHENA-${STABLE_VERSION})
set (tm_devel_release ${tm_devel}-${DEVEL_RELEASE})
set (tm_stable_release ${tm_stable}-${STABLE_RELEASE})

set (prefix ${CMAKE_INSTALL_PREFIX})
set (exec_prefix ${prefix})
set (datarootdir ${prefix}/share)
set (datadir ${datarootdir})
set (tmdata ${datarootdir}/ATHENA)
set (tmbin ${exec_prefix}/lib/athena/ATHENA)

set (STACK_SIZE 0x8000000)

file (MAKE_DIRECTORY "${ATHENA_BINARY_DIR}/src/Infrastructure")
configure_file (${ATHENA_SOURCE_DIR}/src/Infrastructure/config.h.cmake ${ATHENA_BINARY_DIR}/src/Infrastructure/config.h)
configure_file (${ATHENA_SOURCE_DIR}/src/Infrastructure/tm_configure.hpp.cmake ${ATHENA_BINARY_DIR}/src/Infrastructure/tm_configure.hpp)

set (ATHENA_BUILD_INFO_HEADER
  "${ATHENA_BINARY_DIR}/src/Infrastructure/athena_build_info.hpp")
set (ATHENA_BUILD_INFO_COMMAND
  ${CMAKE_COMMAND}
  "-DATHENA_SOURCE_DIR=${ATHENA_SOURCE_DIR}"
  "-DATHENA_OUTPUT=${ATHENA_BUILD_INFO_HEADER}"
  "-DATHENA_APP_VERSION=${ATHENA_APP_VERSION}"
  "-DATHENA_BUILD_TYPE=${ATHENA_BUILD_TYPE}"
  "-DATHENA_COMPILER=${ATHENA_COMPILER}"
  -P "${ATHENA_SOURCE_DIR}/cmake/GenerateAthenaBuildInfo.cmake")
execute_process (COMMAND ${ATHENA_BUILD_INFO_COMMAND})
add_custom_target (athena_build_info
  COMMAND ${ATHENA_BUILD_INFO_COMMAND}
  BYPRODUCTS "${ATHENA_BUILD_INFO_HEADER}"
  COMMENT "Refreshing ATHENA build identity"
  VERBATIM)

set (CMAKE_CXX_FLAGS  "${CMAKE_CXX_FLAGS} -include ${ATHENA_BINARY_DIR}/src/Infrastructure/config.h")

option (ATHENA_INTEL_NATIVE_OPTIMIZATION
        "Use native CPU tuning when building with IntelLLVM" ON)

if (CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM" AND
    ATHENA_INTEL_NATIVE_OPTIMIZATION AND NOT ATHENA_ENABLE_TSAN)
  message(STATUS "Detected IntelLLVM compiler, adding aggressive optimization flags")
  # Release builders select a portable ISA baseline explicitly. Local builds
  # retain native tuning by default.
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O3 ${ATHENA_CPU_COMPILE_FLAGS} -funroll-loops -fp-model fast")
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O3 ${ATHENA_CPU_COMPILE_FLAGS} -funroll-loops -fp-model fast")

  # Keep the linker/toolchain choice global, but do not make ThinLTO global.
  # ATHENA.bin opts into ThinLTO in src/CMakeLists.txt. Unit/integration tests
  # intentionally compile and link without ThinLTO so building many small test
  # executables does not repeatedly run the whole-program optimizer.
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fuse-ld=lld -static-intel")
  set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -fuse-ld=lld -static-intel")
endif()

if (ATHENA_ENABLE_TSAN)
  if (NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|IntelLLVM")
    message (FATAL_ERROR
      "ATHENA_ENABLE_TSAN requires a compiler with -fsanitize=thread support")
  endif ()
  message (STATUS "ATHENA ThreadSanitizer instrumentation enabled")
  set (ATHENA_TSAN_FLAGS
    "-O1 -g -fsanitize=thread -fno-omit-frame-pointer")
  string (APPEND CMAKE_C_FLAGS " ${ATHENA_TSAN_FLAGS}")
  string (APPEND CMAKE_CXX_FLAGS " ${ATHENA_TSAN_FLAGS}")
  string (APPEND CMAKE_EXE_LINKER_FLAGS
    " -fsanitize=thread -fuse-ld=lld")
  string (APPEND CMAKE_SHARED_LINKER_FLAGS
    " -fsanitize=thread -fuse-ld=lld")
endif ()


### --------------------------------------------------------------------
### the include dirs
### --------------------------------------------------------------------
# Source directory migration: explicit per-directory include visibility.
# Global include paths are transitional until the giant athena_body archive is
# partitioned into separately compiled modules with target-local interfaces.
set (ATHENA_Include_Dirs
  ${ATHENA_BINARY_DIR}/src/Infrastructure
  ${ATHENA_SOURCE_DIR}/src
  ${ATHENA_SOURCE_DIR}/src/App/Boot
  ${ATHENA_SOURCE_DIR}/src/App/Commands
  ${ATHENA_SOURCE_DIR}/src/App/Frontend
  ${ATHENA_SOURCE_DIR}/src/App/Runtime
  ${ATHENA_SOURCE_DIR}/src/App/Watchdog
  ${ATHENA_SOURCE_DIR}/src/App/Window
  ${ATHENA_SOURCE_DIR}/src/Core/Abstractions
  ${ATHENA_SOURCE_DIR}/src/Core/Containers
  ${ATHENA_SOURCE_DIR}/src/Core/Language
  ${ATHENA_SOURCE_DIR}/src/Core/Text
  ${ATHENA_SOURCE_DIR}/src/Core/Types
  ${ATHENA_SOURCE_DIR}/src/Core/Utilities
  ${ATHENA_SOURCE_DIR}/src/Document/Convert
  ${ATHENA_SOURCE_DIR}/src/Document/Convert/AI
  ${ATHENA_SOURCE_DIR}/src/Document/Convert/Generic
  ${ATHENA_SOURCE_DIR}/src/Document/Convert/Obsidian
  ${ATHENA_SOURCE_DIR}/src/Document/Convert/Tex
  ${ATHENA_SOURCE_DIR}/src/Document/Convert/Verbatim
  ${ATHENA_SOURCE_DIR}/src/Document/Convert/Xml
  ${ATHENA_SOURCE_DIR}/src/Document/History
  ${ATHENA_SOURCE_DIR}/src/Document/Model
  ${ATHENA_SOURCE_DIR}/src/Document/NodeContracts
  ${ATHENA_SOURCE_DIR}/src/Document/Observers
  ${ATHENA_SOURCE_DIR}/src/Document/Persistence
  ${ATHENA_SOURCE_DIR}/src/Document/State
  ${ATHENA_SOURCE_DIR}/src/Document/Tree
  ${ATHENA_SOURCE_DIR}/src/Domains/Artifacts
  ${ATHENA_SOURCE_DIR}/src/Domains/Knowledge
  ${ATHENA_SOURCE_DIR}/src/Domains/Namespaces
  ${ATHENA_SOURCE_DIR}/src/Domains/References
  ${ATHENA_SOURCE_DIR}/src/Domains/Vault
  ${ATHENA_SOURCE_DIR}/src/Domains/Websites
  ${ATHENA_SOURCE_DIR}/src/Editor
  ${ATHENA_SOURCE_DIR}/src/Editor/Commands
  ${ATHENA_SOURCE_DIR}/src/Editor/Engine
  ${ATHENA_SOURCE_DIR}/src/Editor/Modify
  ${ATHENA_SOURCE_DIR}/src/Editor/Selection
  ${ATHENA_SOURCE_DIR}/src/Infrastructure/Files
  ${ATHENA_SOURCE_DIR}/src/Infrastructure/Link
  ${ATHENA_SOURCE_DIR}/src/Infrastructure/Misc
  ${ATHENA_SOURCE_DIR}/src/Infrastructure/VirtualFS
  ${ATHENA_SOURCE_DIR}/src/Integrations/Ghostscript
  ${ATHENA_SOURCE_DIR}/src/Integrations/Imlib2
  ${ATHENA_SOURCE_DIR}/src/Integrations/Ispell
  ${ATHENA_SOURCE_DIR}/src/Integrations/Openssl
  ${ATHENA_SOURCE_DIR}/src/Integrations/Sqlite3
  ${ATHENA_SOURCE_DIR}/src/Interop/Adapters
  ${ATHENA_SOURCE_DIR}/src/Interop/Engine
  ${ATHENA_SOURCE_DIR}/src/Materials/Model
  ${ATHENA_SOURCE_DIR}/src/Math/Geometry
  ${ATHENA_SOURCE_DIR}/src/Math/Tools
  ${ATHENA_SOURCE_DIR}/src/Platform/MacOS
  ${ATHENA_SOURCE_DIR}/src/Platform/Unix
  ${ATHENA_SOURCE_DIR}/src/Platform/Windows
  ${ATHENA_SOURCE_DIR}/src/Platform/Windows/nowide
  ${ATHENA_SOURCE_DIR}/src/Platform/Windows64
  ${ATHENA_SOURCE_DIR}/src/Platform/iOS
  ${ATHENA_SOURCE_DIR}/src/Rendering/Art
  ${ATHENA_SOURCE_DIR}/src/Rendering/Bitmap_fonts
  ${ATHENA_SOURCE_DIR}/src/Rendering/Colors
  ${ATHENA_SOURCE_DIR}/src/Rendering/Fonts
  ${ATHENA_SOURCE_DIR}/src/Rendering/Fonts/Freetype
  ${ATHENA_SOURCE_DIR}/src/Rendering/Pdf
  ${ATHENA_SOURCE_DIR}/src/Rendering/Pdf/LibAesgm
  ${ATHENA_SOURCE_DIR}/src/Rendering/Pdf/PDFWriter
  ${ATHENA_SOURCE_DIR}/src/Rendering/Pictures
  ${ATHENA_SOURCE_DIR}/src/Rendering/Renderer
  ${ATHENA_SOURCE_DIR}/src/Rendering/Spacial
  ${ATHENA_SOURCE_DIR}/src/Rendering/Types
  ${ATHENA_SOURCE_DIR}/src/Rendering/VTK
  ${ATHENA_SOURCE_DIR}/src/Services/AUDMAP
  ${ATHENA_SOURCE_DIR}/src/Services/Google
  ${ATHENA_SOURCE_DIR}/src/Services/Delegation
  ${ATHENA_SOURCE_DIR}/src/Services/Plugins
  ${ATHENA_SOURCE_DIR}/src/Services/RAG
  ${ATHENA_SOURCE_DIR}/src/Sync/Hodarium
  ${ATHENA_SOURCE_DIR}/src/Sync/State
  ${ATHENA_SOURCE_DIR}/src/Typesetting
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Boxes
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Boxes/Composite
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Bridge
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Concat
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Env
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Format
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Line
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Page
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Stack
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Style/Environment
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Style/Evaluate
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Style/Memorizer
  ${ATHENA_SOURCE_DIR}/src/Typesetting/Table
  ${ATHENA_SOURCE_DIR}/src/UI/Abstract
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Commands
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Dialogs
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Document
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Editor
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Integrations
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Knowledge
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Materials
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Platform
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Rendering
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Toolkit
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Vault
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Widgets
)

if (WIN32)
  if (OS_MINGW64)
    set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs}
      ${ATHENA_SOURCE_DIR}/src/Platform/Windows64
    )
  else ()
    set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs}
      ${ATHENA_SOURCE_DIR}/src/Platform/Windows
      ${ATHENA_SOURCE_DIR}/src/Platform/Windows/nowide
    )
  endif ()
else (WIN32)
endif (WIN32)

set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs}
  ${FREETYPE_INCLUDE_DIRS}
  ${IMLIB2_INCLUDE_DIR} ${GMP_INCLUDES} ${GNUTLS_INCLUDE_DIRS}
  ${SQLITE3_INCLUDE_DIRS} ${ICONV_INCLUDE_DIR}
  ${NLOHMANN_JSON_INCLUDE_DIR}
  ${ATHENA_LLAMA_INCLUDE_DIR} ${LLAMA_COMMON_INCLUDE_DIR}
)

### --------------------------------------------------------------------
### the main sources
### --------------------------------------------------------------------
# Source ownership is grouped by responsibility rather than TeXmacs history.
# These globs retain the legacy body membership; independent executable,
# transport and SDK targets remain excluded from athena_body.
file (GLOB_RECURSE ATHENA_Base_SRCS CONFIGURE_DEPENDS
  "${ATHENA_SOURCE_DIR}/src/Core/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Document/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Editor/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/App/Boot/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/App/Commands/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/App/Frontend/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/App/Runtime/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/App/Window/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Infrastructure/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Domains/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Interop/Adapters/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Materials/Model/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Math/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Sync/State/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Typesetting/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/UI/Abstract/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Art/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Bitmap_fonts/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Colors/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Fonts/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Pictures/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Renderer/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Spacial/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Types/*.cpp"
)

file (GLOB_RECURSE ATHENA_Subsystems_SRCS CONFIGURE_DEPENDS
  "${ATHENA_SOURCE_DIR}/src/Rendering/Fonts/Freetype/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Pdf/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/VTK/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Services/Google/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Services/Delegation/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Services/RAG/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Integrations/Ghostscript/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Integrations/Imlib2/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Integrations/Ispell/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Integrations/Openssl/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Integrations/Sqlite3/*.cpp"
  "${ATHENA_SOURCE_DIR}/src/Rendering/Pdf/*.c"
)

# Style implementations were excluded from the prior athena_body source
# membership; keep this distinction until the style target is audited.
file (GLOB_RECURSE ATHENA_Style_SRCS CONFIGURE_DEPENDS
  "${ATHENA_SOURCE_DIR}/src/Typesetting/Style/*.cpp")
list (REMOVE_ITEM ATHENA_Base_SRCS ${ATHENA_Style_SRCS})
list (REMOVE_ITEM ATHENA_Base_SRCS ${ATHENA_Subsystems_SRCS})

set (ATHENA_All_SRCS ${ATHENA_Base_SRCS} ${ATHENA_Subsystems_SRCS})

### --------------------------------------------------------------------
### GUI Interfaces
### --------------------------------------------------------------------

file (GLOB_RECURSE ATHENA_Qt_SRCS CONFIGURE_DEPENDS "${ATHENA_SOURCE_DIR}/src/UI/Qt/*.cpp")

set (ATHENA_Qt_Moc_HDRS
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMAbout.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMApplication.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMGuiHelper.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMMenuHelper.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Platform/QTMPipeLink.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Dialogs/QTMPrintDialog.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Dialogs/QTMPrinterSettings.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Widgets/QTMScrollView.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMStyle.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMSystemPowerMonitor.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Document/QTMTreeModel.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Vault/QTMVaultChooser.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Widgets/QTMWidget.hpp
  ${ATHENA_SOURCE_DIR}/src/UI/Qt/Shell/QTMWindow.hpp
)

set (ATHENA_MacOS_SRCS
  ${ATHENA_SOURCE_DIR}/src/Platform/MacOS/mac_images.mm
  ${ATHENA_SOURCE_DIR}/src/Platform/MacOS/mac_utilities.mm
)

### --------------------------------------------------------------------
### Determine ATHENA_Libraries
### --------------------------------------------------------------------

if (ATHENA_PLATFORM_MACOS AND EXISTS /opt/homebrew/lib)
  link_directories (/opt/homebrew/lib)
endif ()

set (ATHENA_Libraries
  ${ZLIB_LIBRARIES}
  ${JPEG_LIBRARIES}
  ${PNG_LIBRARIES}
  ${ZSTD_LIBRARIES}
  ${LIBSODIUM_LIBRARIES}
  ${ICONV_LIBRARIES}
  ${CMAKE_DL_LIBS}
  -lpthread
)
if (NOT ATHENA_PLATFORM_IPADOS)
  list (APPEND ATHENA_Libraries ${MAGICKWAND_LIBRARIES})
endif ()

if (LINKED_SQLITE3)
  set (ATHENA_Libraries ${ATHENA_Libraries} ${SQLITE3_LIBRARIES})
endif (LINKED_SQLITE3)

set (ATHENA_Libraries ${ATHENA_Libraries} ${FREETYPE_LIBRARIES})
if (ATHENA_PLATFORM_IPADOS)
  list (APPEND ATHENA_Libraries
    ${ATHENA_FREETYPE_BZIP2_LIBRARY}
    ${ATHENA_FREETYPE_BROTLI_DEC_LIBRARY}
    ${ATHENA_FREETYPE_BROTLI_COMMON_LIBRARY})
endif ()
set (ATHENA_Libraries ${ATHENA_Libraries} PkgConfig::HARFBUZZ)

if (UNIX AND NOT APPLE)
  set (ATHENA_Libraries ${ATHENA_Libraries} PkgConfig::FONTCONFIG)
endif ()

set (ATHENA_Libraries ${ATHENA_Libraries} ${GMP_LIBRARIES})

set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs} ${Boost_INCLUDE_DIRS})

if (LINKED_GNUTLS)
  if (ATHENA_PLATFORM_IPADOS)
    set (ATHENA_Libraries ${ATHENA_Libraries} athena_gnutls_ipados)
  else ()
    set (ATHENA_Libraries ${ATHENA_Libraries} ${GNUTLS_LIBRARIES})
  endif ()
endif (LINKED_GNUTLS)

### --------------------------------------------------------------------
### GUI selection
### --------------------------------------------------------------------

set (GUI_TYPE) # nothing or WIN32, MACOSX bundles are treated independetly
find_package (KF6SyntaxHighlighting REQUIRED)
if (ATHENA_PLATFORM_IPADOS)
  set (ATHENA_KF_COMPLETION_LIBRARY "")
else ()
  find_package (KF6Completion REQUIRED)
  set (ATHENA_KF_COMPLETION_LIBRARY KF6::Completion)
endif ()

if (ATHENA_GUI STREQUAL "Qt" OR ATHENA_GUI STREQUAL "Qt6")
  find_package (Qt6 COMPONENTS Core Gui Widgets PrintSupport Svg Network QuickWidgets Quick3D REQUIRED)
  if (ATHENA_PLATFORM_IPADOS AND Qt6_VERSION VERSION_LESS "6.11")
    message (FATAL_ERROR "ATHENA scenes require Qt 6.11 or later with the UIWindowScene QPA implementation")
  endif ()
  if (ATHENA_ENABLE_AUDMAP_REPL)
    find_package (qtermwidget6 REQUIRED CONFIG)
  endif ()
  set (QT_LIBRARIES Qt6::Core Qt6::Gui Qt6::Widgets Qt6::PrintSupport Qt6::Svg Qt6::Network Qt6::QuickWidgets Qt6::Quick3D)

  if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package (Qt6 COMPONENTS DBus REQUIRED)
    list (APPEND QT_LIBRARIES Qt6::DBus)
  endif ()

  set (ATHENA_Include_Dirs
    ${ATHENA_Include_Dirs}
    ${Qt6Core_INCLUDE_DIRS}
    ${Qt6Gui_INCLUDE_DIRS}
    ${Qt6Widgets_INCLUDE_DIRS}
    ${Qt6PrintSupport_INCLUDE_DIRS}
    ${Qt6Svg_INCLUDE_DIRS}
    ${Qt6Network_INCLUDE_DIRS}
    ${Qt6QuickWidgets_INCLUDE_DIRS}
    ${Qt6Quick3D_INCLUDE_DIRS}
  )
  if (Qt6_POSITION_INDEPENDENT_CODE)
    set (CMAKE_POSITION_INDEPENDENT_CODE ON)
  endif ()

  add_definitions ("-DUSE_KF6_SYNTAX_HIGHLIGHTING")

  if (UNIX AND NOT APPLE)
    option (USE_KF6_KIO_FILE_DIALOGS
            "Use KDE Frameworks KIO file dialogs" ON)
    if (USE_KF6_KIO_FILE_DIALOGS)
      find_package (KF6KIO REQUIRED)
      find_package (KF6ConfigWidgets REQUIRED)
      get_target_property (KF6_KIO_CORE_INCLUDE_DIRS
                           KF6::KIOCore
                           INTERFACE_INCLUDE_DIRECTORIES)
      get_target_property (KF6_KIO_GUI_INCLUDE_DIRS
                           KF6::KIOGui
                           INTERFACE_INCLUDE_DIRECTORIES)
      get_target_property (KF6_KIO_FILE_WIDGETS_INCLUDE_DIRS
                           KF6::KIOFileWidgets
                           INTERFACE_INCLUDE_DIRECTORIES)
      get_target_property (KF6_KIO_WIDGETS_INCLUDE_DIRS
                           KF6::KIOWidgets
                           INTERFACE_INCLUDE_DIRECTORIES)
      get_target_property (KF6_CONFIG_WIDGETS_INCLUDE_DIRS
                           KF6::ConfigWidgets
                           INTERFACE_INCLUDE_DIRECTORIES)
      list (GET KF6_KIO_FILE_WIDGETS_INCLUDE_DIRS 0
            KF6_KIO_FILE_WIDGETS_INCLUDE_DIR)
      get_filename_component (KF6_INCLUDE_ROOT
                              "${KF6_KIO_FILE_WIDGETS_INCLUDE_DIR}/.."
                              ABSOLUTE)
      add_definitions ("-DUSE_KF6")
      set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs}
           ${KF6_INCLUDE_ROOT}
           ${KF6_KIO_CORE_INCLUDE_DIRS}
           ${KF6_KIO_GUI_INCLUDE_DIRS}
           ${KF6_KIO_FILE_WIDGETS_INCLUDE_DIRS}
           ${KF6_KIO_WIDGETS_INCLUDE_DIRS}
           ${KF6_CONFIG_WIDGETS_INCLUDE_DIRS})
      set (ATHENA_Libraries ${ATHENA_Libraries}
           KF6::KIOFileWidgets
           KF6::ConfigWidgets)
    endif ()
  endif ()

  add_definitions (${QT_DEFINITIONS})
  add_definitions ("-DQTTEXMACS")

  add_definitions ("-DUSE_RESVGQT")
  set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs} ${RESVGQT_INCLUDE_DIR})
  set (ATHENA_Libraries ${ATHENA_Libraries} ${RESVG_LIBRARY})

  if (CMAKE_BUILD_TYPE STREQUAL "Release")
    add_definitions ("-DQT_NO_DEBUG")
  endif (CMAKE_BUILD_TYPE STREQUAL "Release")

  set (ATHENA_All_SRCS ${ATHENA_All_SRCS} ${ATHENA_Qt_SRCS} ${ATHENA_Qt_Moc_HDRS})
  set (ATHENA_Include_Dirs ${ATHENA_Include_Dirs} ${QT_INCLUDES})
  set (ATHENA_Libraries ${ATHENA_Libraries}  ${QT_LIBRARIES})

  if (WIN32)
    set (GUI_TYPE WIN32)
  endif (WIN32)

  set (QTTEXMACS 1)
  set (CONFIG_GUI "QT")
  set (CONFIG_QT "Qt")
  message (STATUS "Enabling Qt port")

  ### --------------------------------------------------------------------
  ### RapidFuzz C++
  ### --------------------------------------------------------------------
  FetchContent_Declare(
    rapidfuzz
    GIT_REPOSITORY https://github.com/rapidfuzz/rapidfuzz-cpp.git
    GIT_TAG        v3.3.3
  )
  set(RAPIDFUZZ_BUILD_TESTING OFF CACHE BOOL "" FORCE)
  set(RAPIDFUZZ_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(rapidfuzz)

  ### --------------------------------------------------------------------
  ### libstemmer English stemmer (Snowball project; radioactive artifact links)
  ### --------------------------------------------------------------------
  FetchContent_Declare(
    snowball_libstemmer_c
    URL      https://snowballstem.org/dist/libstemmer_c-3.1.1.tar.gz
    URL_HASH SHA256=0e82fb0e29006cad2831b4b25980a1dae85959c6a1faaaf96547f551e352042a
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(snowball_libstemmer_c)
  add_library(athena_snowball_english STATIC
    ${snowball_libstemmer_c_SOURCE_DIR}/runtime/api.c
    ${snowball_libstemmer_c_SOURCE_DIR}/runtime/utilities.c
    ${snowball_libstemmer_c_SOURCE_DIR}/src_c/stem_UTF_8_english.c
  )
  target_include_directories(athena_snowball_english PUBLIC
    ${snowball_libstemmer_c_SOURCE_DIR}/runtime
    ${snowball_libstemmer_c_SOURCE_DIR}/src_c
  )

  ### --------------------------------------------------------------------
  ### ncnn (Hand TeX handwriting classifier)
  ### --------------------------------------------------------------------
  FetchContent_Declare(
    ncnn
    GIT_REPOSITORY https://github.com/Tencent/ncnn.git
    GIT_TAG        e54f7b1f88434e1d844ea0551b880a1cfb079ce1
  )
  set(NCNN_VULKAN OFF CACHE BOOL "" FORCE)
  # ATHENA may already host Intel SYCL and libraries using GNU OpenMP.  This
  # small classifier runs asynchronously and does not justify introducing an
  # additional OpenMP parallel region into that mixed-runtime process.
  set(NCNN_OPENMP OFF CACHE BOOL "" FORCE)
  set(NCNN_SHARED_LIB OFF CACHE BOOL "" FORCE)
  if (ATHENA_PLATFORM_IPADOS)
    # ncnn defaults both options to ON for iOS and exports the resulting
    # -fno-rtti/-fno-exceptions flags as PUBLIC usage requirements.  ATHENA's
    # core allocator and other C++ code require exceptions (and may use RTTI),
    # so keep those language features enabled at the ncnn boundary.
    set(NCNN_DISABLE_RTTI OFF CACHE BOOL "" FORCE)
    set(NCNN_DISABLE_EXCEPTION OFF CACHE BOOL "" FORCE)
  endif ()
  set(NCNN_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  set(NCNN_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(NCNN_BUILD_BENCHMARK OFF CACHE BOOL "" FORCE)
  set(NCNN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(NCNN_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(ncnn)
  if (MSVC)
    target_compile_options(ncnn PRIVATE /w)
  else ()
    target_compile_options(ncnn PRIVATE -w)
  endif ()

  ### --------------------------------------------------------------------
  ### Qt Advanced Docking System
  ### --------------------------------------------------------------------
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  if (ATHENA_PLATFORM_IPADOS)
    # Keep ADS inside the application image on iPadOS.  A standalone dylib
    # would need separate bundle embedding/signing and causes static Qt plugin
    # imports to be resolved at the intermediate ADS link instead of the app.
    set(BUILD_STATIC ON CACHE BOOL "Build ADS as a static library" FORCE)
  endif ()
  add_subdirectory(3rdparty/athena-ads)
  set(ADS_LIBRARIES qt6advanceddocking)
  get_target_property(ATHENA_ADS_INCLUDE_DIRS ${ADS_LIBRARIES} INTERFACE_INCLUDE_DIRECTORIES)
  set_property(TARGET ${ADS_LIBRARIES} APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
    ${ATHENA_ADS_INCLUDE_DIRS})
  if (MSVC)
    target_compile_options(${ADS_LIBRARIES} PRIVATE /w)
  else ()
    target_compile_options(${ADS_LIBRARIES} PRIVATE -w)
  endif ()
  if (NOT APPLE AND NOT WIN32)
    set_target_properties (${ADS_LIBRARIES} PROPERTIES
      SKIP_BUILD_RPATH TRUE
      BUILD_RPATH ""
      INSTALL_RPATH "")
  endif ()
endif ()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  include(AthenaMinijail)
endif()

### --------------------------------------------------------------------
### OS System selection
### --------------------------------------------------------------------

if (WIN32)
  if (OS_MINGW64)
    file (GLOB_RECURSE ATHENA_System_SRCS "${ATHENA_SOURCE_DIR}/src/Platform/Windows64/*.cpp")
  else ()
    file (GLOB_RECURSE ATHENA_System_SRCS "${ATHENA_SOURCE_DIR}/src/Platform/Windows/*.cpp")
  endif ()
else (WIN32)
  file (GLOB_RECURSE ATHENA_System_SRCS "${ATHENA_SOURCE_DIR}/src/Platform/Unix/*.cpp")
  if (ATHENA_PLATFORM_IPADOS)
    list (REMOVE_ITEM ATHENA_System_SRCS "${ATHENA_SOURCE_DIR}/src/Platform/Unix/unix_entrypoint.cpp")
    list (APPEND ATHENA_System_SRCS "${ATHENA_SOURCE_DIR}/src/Platform/iOS/ios_entrypoint.cpp")
  endif ()
endif (WIN32)

set (ATHENA_All_SRCS ${ATHENA_All_SRCS} ${ATHENA_System_SRCS})

if (ATHENA_PLATFORM_MACOS)
  set (ATHENA_Libraries
    ${ATHENA_Libraries}
    "-framework ApplicationServices"
    "-framework CoreFoundation"
    "-framework Security"
    "-framework Carbon"
    "-framework AppKit"
    "-framework Cocoa"
    "-framework IOKit"
    "-framework CoreGraphics"
    "-framework CoreServices"
    "-framework CoreText"
    "-framework Foundation"
    "-framework ImageIO"
  )
  set (ATHENA_All_SRCS ${ATHENA_All_SRCS} ${ATHENA_MacOS_SRCS})

  set (GUI_TYPE MACOSX_BUNDLE)
  set (NO_FAST_ALLOC 1)
  message (STATUS "Enabling macOS Qt integration")
elseif (ATHENA_PLATFORM_IPADOS)
  list (APPEND ATHENA_Libraries
    "-framework UIKit" "-framework Foundation" "-framework Security"
    "-framework CoreFoundation" "-framework CoreGraphics"
    "-framework CoreText" "-framework ImageIO")
endif ()

include_directories (${ATHENA_Include_Dirs})
# Keep diagnostics enabled for ATHENA while treating vendored headers as external.
include_directories (SYSTEM ${immer_SOURCE_DIR}
  ${ATHENA_SOURCE_DIR}/src/Integrations/PEGLib)
include_directories (${ZSTD_INCLUDE_DIRS})
include_directories (${LIBSODIUM_INCLUDE_DIRS})
if (NOT ATHENA_PLATFORM_IPADOS)
  include_directories (${MAGICKWAND_INCLUDE_DIRS})
  link_directories (${MAGICKWAND_LIBRARY_DIRS})
endif ()

### --------------------------------------------------------------------
### Debugging options
### --------------------------------------------------------------------


### --------------------------------------------------------------------
### Warning options
### --------------------------------------------------------------------

### --------------------------------------------------------------------
### Optimization options
### --------------------------------------------------------------------

### --------------------------------------------------------------------
### Compile sources
### --------------------------------------------------------------------

option (BUILD_TESTS "Build unit tests" OFF)
if (BUILD_TESTS)
  include (CTest)
  enable_testing ()
endif ()

add_subdirectory (src/Sync/Hodarium)
list (APPEND ATHENA_Libraries athena_hodarium)
add_subdirectory (src)
if (ATHENA_ENABLE_CODEX_BRIDGE)
  add_subdirectory (src/Integrations/Codex/Bridge)
endif ()
add_subdirectory (src/Materials/Engine)
if (UNIX AND NOT APPLE)
  add_subdirectory (services/delegation-transmitter)
  add_subdirectory (services/web)
endif ()
add_subdirectory (ATHENA)

# Keep the pinned Materials schema beside build-tree executables, matching the
# installed ATHENA/misc layout used at runtime.
file (COPY "${CMAKE_SOURCE_DIR}/ATHENA/misc/materials"
      DESTINATION "${CMAKE_BINARY_DIR}/misc")

### --------------------------------------------------------------------
### Installation
### --------------------------------------------------------------------

install (FILES ATHENA/misc/mime/ATHENA.desktop DESTINATION share/applications)
install (FILES ATHENA/misc/images/ATHENA.svg
  DESTINATION share/icons/hicolor/scalable/apps)
install (FILES ATHENA/misc/images/text-x-athena.svg RENAME org.athena.document.svg
  DESTINATION share/icons/hicolor/scalable/mimetypes)
install (FILES ATHENA/misc/images/text-x-athena-style.svg RENAME org.athena.style.svg
  DESTINATION share/icons/hicolor/scalable/mimetypes)
install (FILES ATHENA/misc/images/application-x-athena-avd.svg RENAME org.athena.avd.svg
  DESTINATION share/icons/hicolor/scalable/mimetypes)
install (FILES ATHENA/misc/images/application-x-athena-atp.svg RENAME org.athena.atp.svg
  DESTINATION share/icons/hicolor/scalable/mimetypes)
install (FILES ATHENA/misc/mime/athena.xml ATHENA/misc/mime/athena-player.xml DESTINATION share/mime/packages)
foreach (size IN ITEMS 16 22 24 32 48 64 128 256 512)
  message (STATUS ${size})
  install (FILES ATHENA/misc/images/ATHENA-${size}.png RENAME ATHENA.png
    DESTINATION share/icons/hicolor/${size}x${size}/apps/)
endforeach ()

### --------------------------------------------------------------------
### Testing
### --------------------------------------------------------------------

if (BUILD_TESTS)
  find_package(Qt6 COMPONENTS Test REQUIRED)
  set(ATHENA_QT_TEST_LIBRARY Qt6::Test)
  if (NOT WIN32 AND ATHENA_ENABLE_CODEX_BRIDGE)
    add_test(NAME codex_bridge_protocol
      COMMAND ${Python3_EXECUTABLE}
              ${CMAKE_SOURCE_DIR}/src/Integrations/Codex/Bridge/tests/test_bridge.py
              $<TARGET_FILE:athena-codex-bridge>
              ${CMAKE_SOURCE_DIR}/src/Integrations/Codex/Bridge/tests/fake_codex.py)
  endif ()
  add_subdirectory (tests)
  # add_subdirectory (misc/benchmark)
endif (BUILD_TESTS)

### --------------------------------------------------------------------
### Check for qarma (optional but recommended for crash reporting)
### --------------------------------------------------------------------
find_program (QARMA_EXECUTABLE qarma)
if (QARMA_EXECUTABLE)
  message (STATUS "Found qarma: ${QARMA_EXECUTABLE}")
else ()
  message (STATUS "Could NOT find qarma (optional, but recommended for crash reporting)")
endif ()

message (STATUS "ATHENA_Libraries" ${ATHENA_Libraries})
