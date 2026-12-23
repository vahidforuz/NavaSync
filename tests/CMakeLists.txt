include(GoogleTest)

# Shared helpers: synthetic fixtures generated at test time (no binary
# fixtures are stored in the repository).
add_library(navasync_test_support STATIC
  support/fixtures.cpp
  support/synthetic_score.cpp
  support/labeled_score.cpp
)
target_include_directories(navasync_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(navasync_test_support PUBLIC NavaSync::core opencv_imgcodecs opencv_imgproc)

function(navasync_add_test_suite name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE navasync_test_support GTest::gtest GTest::gtest_main navasync_warnings)
  # Unit tests may exercise internal headers of the core library.
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/core/src)
  gtest_discover_tests(${name} DISCOVERY_TIMEOUT 60 PROPERTIES LABELS "${name}")
endfunction()

navasync_add_test_suite(navasync_unit_tests
  unit/test_common.cpp
  unit/test_format_detection.cpp
  unit/test_preprocessing.cpp
  unit/test_deskew.cpp
  unit/test_staff_detection.cpp
  unit/test_staff_removal.cpp
  unit/test_json_writer.cpp
  unit/test_symbol_model.cpp
  unit/test_correction.cpp
  unit/test_notehead_detection.cpp
  unit/test_stem_detection.cpp
  unit/test_beam_flag_detection.cpp
  unit/test_clef_recognition.cpp
  unit/test_rest_recognition.cpp
  unit/test_accidental_recognition.cpp
  unit/test_barline_recognition.cpp
  unit/test_key_signature.cpp
  unit/test_time_signature.cpp
  unit/test_musical_context.cpp
  unit/test_ledger_lines.cpp
  unit/test_pitch.cpp
  unit/test_duration.cpp
  unit/test_musicxml.cpp
  unit/test_music_edit.cpp
  unit/test_inserted_systems.cpp
  unit/test_score_layout.cpp
  unit/test_score_renderer.cpp
  unit/test_audio_pitch.cpp
  unit/test_practice_evaluation.cpp
  unit/test_practice_audio.cpp
)
target_link_libraries(navasync_unit_tests PRIVATE NavaSync::audio NavaSync::practice)

navasync_add_test_suite(navasync_integration_tests
  integration/test_document_import.cpp
  integration/test_preprocessing_pipeline.cpp
  integration/test_deskew_pipeline.cpp
  integration/test_staff_pipeline.cpp
  integration/test_end_to_end.cpp
  integration/test_recognition_pipeline.cpp
  integration/test_correction_pipeline.cpp
  integration/test_accidental_pipeline.cpp
  integration/test_barline_measures.cpp
)

# The end-to-end tests also run the command line tool when it is built.
if(TARGET navasync-cli)
  target_compile_definitions(navasync_integration_tests PRIVATE NAVASYNC_CLI_PATH="$<TARGET_FILE:navasync-cli>")
  add_dependencies(navasync_integration_tests navasync-cli)
endif()

# Development tool: writes synthetic sample scores (PNG + PDF) for the CLI.
add_executable(navasync-make-sample tools/make_sample.cpp)
target_link_libraries(navasync-make-sample PRIVATE navasync_test_support navasync_warnings)

# Evaluation tool: phase-2 recognition metrics on held-out labelled pages
# (see docs/evaluation.md).
add_executable(navasync-evaluate tools/evaluate.cpp)
target_link_libraries(navasync-evaluate PRIVATE navasync_test_support navasync_warnings GTest::gtest)

# Step 23.9: pitch detection benchmark (synthetic datasets, optional
# annotated WAV recordings); see docs/STEP_23_PITCH_DETECTION.md.
add_executable(navasync-pitch-benchmark tools/pitch_benchmark.cpp)
target_include_directories(navasync-pitch-benchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(navasync-pitch-benchmark PRIVATE NavaSync::audio navasync_warnings)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
  target_compile_options(navasync-pitch-benchmark PRIVATE -Wno-missing-field-initializers)
endif()
# Step 24.17: performance-evaluation benchmark (synthetic takes; not a test).
add_executable(navasync-practice-benchmark tools/practice_benchmark.cpp)
target_include_directories(navasync-practice-benchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(navasync-practice-benchmark PRIVATE NavaSync::practice navasync_warnings)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  target_compile_options(navasync-practice-benchmark PRIVATE -Wno-missing-field-initializers)
endif()

# C ABI tests: link the shared library and use only its public header, like
# the Dart FFI bindings do.
if(TARGET navasync_c)
  add_executable(navasync_capi_tests capi/test_c_api.cpp capi/test_staff_lines.cpp capi/test_polyphony.cpp capi/test_metronome.cpp
                 capi/test_pdf_export.cpp capi/test_thumbnail.cpp capi/test_pitch.cpp
                 capi/test_practice.cpp capi/test_pages.cpp)
  target_link_libraries(navasync_capi_tests PRIVATE navasync_c navasync_test_support GTest::gtest
                        GTest::gtest_main navasync_warnings)
  target_compile_definitions(navasync_capi_tests PRIVATE NAVASYNC_FONT_DIR="${PROJECT_SOURCE_DIR}/app/assets/fonts")
  gtest_discover_tests(navasync_capi_tests DISCOVERY_TIMEOUT 60 PROPERTIES LABELS navasync_capi_tests)
endif()

# Offline PCM scheduling measurement. It includes the standalone metronome
# implementation to exercise the exact renderer without opening an audio device.
add_executable(navasync_metronome_scheduler_test unit/test_metronome_scheduler.cpp)
find_package(Threads REQUIRED)
target_include_directories(navasync_metronome_scheduler_test PRIVATE ${PROJECT_SOURCE_DIR}/bindings/c_api/include)
target_link_libraries(navasync_metronome_scheduler_test PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(navasync_metronome_scheduler_test PRIVATE -Wno-subobject-linkage)
endif()
add_test(NAME navasync_metronome_scheduler_test COMMAND navasync_metronome_scheduler_test)
