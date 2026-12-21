add_library(navasync_core
  src/common/logging.cpp
  src/common/result.cpp
  src/document/document.cpp
  src/document/format_detection.cpp
  src/document/image_source.cpp
  src/document/pdf_source.cpp
  src/notation/pdf_writer.cpp
  src/document/raster_header.cpp
  src/document/raster_normalize.cpp
  src/preprocessing/pipeline.cpp
  src/preprocessing/preprocessing.cpp
  src/deskewing/binary_ops.cpp
  src/deskewing/deskew.cpp
  src/models/geometry.cpp
  src/models/staff.cpp
  src/models/symbol.cpp
  src/recognition/recognition_input.cpp
  src/recognition/detail/shape_utils.cpp
  src/recognition/notehead/notehead_detection.cpp
  src/recognition/stem/stem_detection.cpp
  src/recognition/beam/beam_flag_detection.cpp
  src/recognition/clef/clef_recognition.cpp
  src/recognition/rest/rest_recognition.cpp
  src/recognition/accidental/accidental_recognition.cpp
  src/recognition/accidental/accidental_export.cpp
  src/recognition/barline/barline_recognition.cpp
  src/recognition/key/key_signature.cpp
  src/recognition/time/time_signature.cpp
  src/recognition/context/musical_context.cpp
  src/recognition/context/musical_context_export.cpp
  src/recognition/context/signature_corrections.cpp
  src/recognition/measure/measure_reconstruction.cpp
  src/recognition/measure/measure_export.cpp
  src/recognition/ledger/ledger_lines.cpp
  src/recognition/ledger/ledger_export.cpp
  src/recognition/ledger/ledger_overlay.cpp
  src/recognition/pitch/pitch.cpp
  src/recognition/pitch/pitch_export.cpp
  src/recognition/pitch/pitch_overlay.cpp
  src/recognition/dot/augmentation_dots.cpp
  src/recognition/duration/duration.cpp
  src/recognition/voice/voices.cpp
  src/recognition/duration/duration_export.cpp
  src/notation/musicxml.cpp
  src/notation/score_renderer.cpp
  src/recognition/symbol_recognition.cpp
  src/recognition/recognition_json.cpp
  src/recognition/recognition_overlay.cpp
  src/staff/staff_detection.cpp
  src/staff/staff_overlay.cpp
  src/staff/staff_removal.cpp
  src/io/json_writer.cpp
  src/io/json_reader.cpp
  src/correction/symbol_editor.cpp
  src/correction/local_recognition.cpp
  src/correction/manual_symbols.cpp
  src/correction/region_recognition.cpp
  src/correction/correction_persistence.cpp
  src/correction/correction_json.cpp
  src/correction/ledger_correction.cpp
  src/correction/music_edit.cpp
  src/correction/inserted_systems.cpp
  src/pipeline/omr_pipeline.cpp
  src/pipeline/page_json.cpp
  src/pipeline/artifacts.cpp
)
add_library(NavaSync::core ALIAS navasync_core)

target_include_directories(navasync_core
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(navasync_core PUBLIC cxx_std_20)
target_link_libraries(navasync_core
  PUBLIC opencv_core opencv_imgproc
  PRIVATE opencv_imgcodecs navasync_warnings)

if(NAVASYNC_WITH_PDFIUM)
  target_link_libraries(navasync_core PRIVATE pdfium)
  target_compile_definitions(navasync_core PRIVATE NAVASYNC_HAVE_PDFIUM=1)
else()
  target_compile_definitions(navasync_core PRIVATE NAVASYNC_HAVE_PDFIUM=0)
endif()

if(NAVASYNC_WITH_VEROVIO)
  target_sources(navasync_core PRIVATE src/notation/verovio_renderer.cpp)
  target_link_libraries(navasync_core PRIVATE verovio)
  target_compile_definitions(navasync_core PRIVATE NAVASYNC_WITH_VEROVIO=1)
  # On Android the fonts are packaged as APK assets and extracted at start-up;
  # the app passes their location through NAVASYNC_VEROVIO_DATA, so no build
  # host path is compiled in.
  if(NOT ANDROID)
    target_compile_definitions(navasync_core PRIVATE NAVASYNC_VEROVIO_DATA_DIR="${VEROVIO_DATA_DIR}")
  endif()
endif()

# Step 23: microphone pitch detection. A separate library without OpenCV or
# any other dependency, so that audio processing stays independent of OMR,
# rendering and the user interface. Capture backends are loaded at run time.
find_package(Threads REQUIRED)
add_library(navasync_audio STATIC
  src/audio/music_math.cpp
  src/audio/fft.cpp
  src/audio/pitch_algorithms.cpp
  src/audio/pitch_detector.cpp
  src/audio/audio_capture.cpp
)
add_library(NavaSync::audio ALIAS navasync_audio)
target_include_directories(navasync_audio
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(navasync_audio PUBLIC cxx_std_20)
target_link_libraries(navasync_audio PUBLIC Threads::Threads ${CMAKE_DL_LIBS} PRIVATE navasync_warnings)

# Step 24: score-aware performance evaluation (alignment, evaluation,
# scoring). Pure logic on top of the audio module's detections; no capture,
# no OMR.
add_library(navasync_practice STATIC
  src/practice/performance_evaluator.cpp
)
add_library(NavaSync::practice ALIAS navasync_practice)
target_include_directories(navasync_practice PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(navasync_practice PUBLIC navasync_audio PRIVATE navasync_warnings)
target_compile_features(navasync_practice PUBLIC cxx_std_20)
