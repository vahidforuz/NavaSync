cmake_minimum_required(VERSION 3.24)

project(NavaSync
  VERSION 0.1.0
  DESCRIPTION "Offline optical music recognition engine"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)  # the core will be linked into an FFI shared library
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(NAVASYNC_BUILD_TESTS "Build unit and integration tests" ON)
option(NAVASYNC_BUILD_TOOLS "Build command line tools" ON)
option(NAVASYNC_BUILD_C_API "Build the C ABI shared library (libnavasync_c) used by the Flutter app" ON)
option(NAVASYNC_WITH_PDFIUM "Enable PDF import through PDFium" ON)
option(NAVASYNC_WITH_VEROVIO "Enable notation rendering of the MusicXML preview through Verovio (LGPL-3.0, linked dynamically)" ON)
option(NAVASYNC_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(NAVASYNC_SANITIZE "Build with AddressSanitizer and UBSan (GCC/Clang)" OFF)

# Dependencies installed by tools/bootstrap_deps.sh are found automatically;
# any other installation can be selected with CMAKE_PREFIX_PATH / *_DIR.
set(NAVASYNC_DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/third_party/install"
    CACHE PATH "Prefix of locally bootstrapped dependencies")
list(APPEND CMAKE_PREFIX_PATH "${NAVASYNC_DEPS_PREFIX}/opencv" "${NAVASYNC_DEPS_PREFIX}/googletest")
if(NOT DEFINED PDFium_DIR AND EXISTS "${NAVASYNC_DEPS_PREFIX}/pdfium/PDFiumConfig.cmake")
  set(PDFium_DIR "${NAVASYNC_DEPS_PREFIX}/pdfium")
endif()

find_package(OpenCV 4.5 REQUIRED COMPONENTS core imgproc imgcodecs)
message(STATUS "NavaSync: OpenCV ${OpenCV_VERSION} (${OpenCV_DIR})")

if(NAVASYNC_WITH_PDFIUM)
  find_package(PDFium REQUIRED)
  message(STATUS "NavaSync: PDFium ${PDFium_VERSION} (${PDFium_LIBRARY})")
endif()

# Verovio (step 16.5.2): shared library + headers + data (fonts) installed by
# tools/bootstrap_deps.sh into third_party/install/verovio.
if(NAVASYNC_WITH_VEROVIO)
  set(NAVASYNC_VEROVIO_PREFIX "${NAVASYNC_DEPS_PREFIX}/verovio" CACHE PATH "Verovio install prefix")
  find_path(VEROVIO_INCLUDE_DIR toolkit.h PATHS "${NAVASYNC_VEROVIO_PREFIX}/include/verovio" NO_DEFAULT_PATH)
  find_library(VEROVIO_LIBRARY verovio PATHS "${NAVASYNC_VEROVIO_PREFIX}/lib" NO_DEFAULT_PATH)
  find_path(VEROVIO_DATA_DIR Bravura.xml PATHS "${NAVASYNC_VEROVIO_PREFIX}/share/verovio" NO_DEFAULT_PATH)
  if(NOT VEROVIO_INCLUDE_DIR OR NOT VEROVIO_LIBRARY OR NOT VEROVIO_DATA_DIR)
    message(FATAL_ERROR "Verovio not found under ${NAVASYNC_VEROVIO_PREFIX}: run tools/bootstrap_deps.sh, "
                        "set NAVASYNC_VEROVIO_PREFIX, or configure with -DNAVASYNC_WITH_VEROVIO=OFF")
  endif()
  add_library(verovio SHARED IMPORTED)
  set_target_properties(verovio PROPERTIES IMPORTED_LOCATION "${VEROVIO_LIBRARY}")
  # SYSTEM: Verovio's headers are not subject to the project's warning flags.
  target_include_directories(verovio SYSTEM INTERFACE "${VEROVIO_INCLUDE_DIR}")
  message(STATUS "NavaSync: Verovio ${VEROVIO_LIBRARY} (data ${VEROVIO_DATA_DIR})")
endif()

add_library(navasync_warnings INTERFACE)
if(MSVC)
  target_compile_options(navasync_warnings INTERFACE /W4 /permissive- $<$<BOOL:${NAVASYNC_WARNINGS_AS_ERRORS}>:/WX>)
else()
  target_compile_options(navasync_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
    $<$<BOOL:${NAVASYNC_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

if(NAVASYNC_SANITIZE AND NOT MSVC)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

add_subdirectory(core)

if(NAVASYNC_BUILD_C_API)
  add_subdirectory(bindings/c_api)
endif()

if(NAVASYNC_BUILD_TOOLS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/CMakeLists.txt")
  add_subdirectory(tools)
endif()

if(NAVASYNC_BUILD_TESTS)
  enable_testing()
  find_package(GTest 1.12 CONFIG REQUIRED)
  add_subdirectory(tests)
endif()
