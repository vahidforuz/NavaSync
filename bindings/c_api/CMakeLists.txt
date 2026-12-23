# libnavasync_c: the C ABI of the engine as a shared library, loaded by the
# Flutter application through Dart FFI. Only the ns_* symbols are exported.

add_library(navasync_c SHARED
  src/navasync_c.cpp
  src/session.cpp
  src/music_edit_session.cpp
  src/music_clipboard_session.cpp
  src/staff_line_session.cpp
  src/page_session.cpp
  src/parameters.cpp
  src/metronome.cpp
  src/pitch_detector.cpp
  src/practice.cpp
)
target_include_directories(navasync_c
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(navasync_c PRIVATE NAVASYNC_C_BUILD=1)
target_link_libraries(navasync_c PRIVATE NavaSync::core NavaSync::audio NavaSync::practice opencv_imgproc navasync_warnings)
if(UNIX AND NOT APPLE)
  target_link_libraries(navasync_c PRIVATE dl)
endif()
set_target_properties(navasync_c PROPERTIES
  OUTPUT_NAME navasync_c
  C_VISIBILITY_PRESET hidden
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
  # Bundled next to libpdfium.so in the application's lib/ directory.
  INSTALL_RPATH "$ORIGIN")
if(NOT APPLE AND NOT WIN32)
  # Keep the static OpenCV / C++ symbols private to this library.
  target_link_options(navasync_c PRIVATE "LINKER:--exclude-libs,ALL" "LINKER:--no-undefined")
endif()

if(ANDROID)
  # Exception unwinding must use the NDK's own libunwind, linked privately.
  #
  # The prebuilt libpdfium.so (bblanchon/pdfium-binaries) exports a complete
  # _Unwind_* API from Chromium's libunwind. The NDK driver appends
  # -l:libunwind.a after every user library, so without this lld resolves
  # _Unwind_Resume against libpdfium.so. Cleanup landing pads in this library
  # then re-enter PDFium's unwinder, which hands its _Unwind_Context to
  # libc++_shared's __gxx_personality_v0 (built against the NDK libunwind):
  # the personality routine reads a bogus function pointer and the process
  # dies with SIGBUS/BUS_ADRALN at 0xaaaa... (Chromium's pattern-initialised
  # stack memory). Any C++ exception, even one caught inside OpenCV, crashed.
  #
  # Naming the archive in the link options (before the objects and the shared
  # libraries) makes lld define _Unwind_* from it; --exclude-libs,ALL keeps
  # them hidden. tools/build_android_native.sh verifies that no staged library
  # imports _Unwind_* afterwards.
  execute_process(
    COMMAND "${CMAKE_CXX_COMPILER}" "--target=${CMAKE_CXX_COMPILER_TARGET}" -print-file-name=libunwind.a
    OUTPUT_VARIABLE NAVASYNC_NDK_LIBUNWIND OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT IS_ABSOLUTE "${NAVASYNC_NDK_LIBUNWIND}" OR NOT EXISTS "${NAVASYNC_NDK_LIBUNWIND}")
    message(FATAL_ERROR "NavaSync: the NDK libunwind.a was not found (${NAVASYNC_NDK_LIBUNWIND})")
  endif()
  message(STATUS "NavaSync: private unwinder ${NAVASYNC_NDK_LIBUNWIND}")
  target_link_options(navasync_c PRIVATE "${NAVASYNC_NDK_LIBUNWIND}")
  # Diagnostics are mirrored to logcat (tag "NavaSync").
  target_link_libraries(navasync_c PRIVATE log)
endif()

add_library(NavaSync::c_api ALIAS navasync_c)

install(TARGETS navasync_c LIBRARY DESTINATION lib RUNTIME DESTINATION bin)
if(NAVASYNC_WITH_PDFIUM AND PDFium_LIBRARY)
  install(FILES ${PDFium_LIBRARY} DESTINATION lib)
endif()
