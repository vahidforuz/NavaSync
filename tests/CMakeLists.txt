include(GoogleTest)

# Shared helpers: synthetic fixtures generated at test time (no binary
# fixtures are stored in the repository).
add_library(navasync_test_support STATIC
  support/fixtures.cpp
  support/synthetic_score.cpp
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
)

navasync_add_test_suite(navasync_integration_tests
  integration/test_document_import.cpp
  integration/test_preprocessing_pipeline.cpp
  integration/test_deskew_pipeline.cpp
  integration/test_staff_pipeline.cpp
)
