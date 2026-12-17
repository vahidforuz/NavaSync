# libnavasync_c: the C ABI of the engine as a shared library, loaded by the
# Flutter application through Dart FFI. Only the ns_* symbols are exported.

add_library(navasync_c SHARED
  src/navasync_c.cpp
  src/session.cpp
  src/music_edit_session.cpp
  src/music_clipboard_session.cpp
  src/staff_line_session.cpp
  src/parameters.cpp
  src/metronome.cpp
)
target_include_directories(navasync_c
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(navasync_c PRIVATE NAVASYNC_C_BUILD=1)
target_link_libraries(navasync_c PRIVATE NavaSync::core opencv_imgproc navasync_warnings)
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

add_library(NavaSync::c_api ALIAS navasync_c)

install(TARGETS navasync_c LIBRARY DESTINATION lib RUNTIME DESTINATION bin)
if(NAVASYNC_WITH_PDFIUM AND PDFium_LIBRARY)
  install(FILES ${PDFium_LIBRARY} DESTINATION lib)
endif()
