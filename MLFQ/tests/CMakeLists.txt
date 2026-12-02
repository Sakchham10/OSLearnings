cmake_minimum_required(VERSION 3.20)
project(MLFQPipelineTests LANGUAGES CXX)

enable_testing()
find_package(Threads REQUIRED)
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  message(FATAL_ERROR "These white-box tests require GCC or Clang")
endif()

add_executable(mlfq_pipeline_tests pipeline_tests.cpp)
target_compile_features(mlfq_pipeline_tests PRIVATE cxx_std_20)
target_compile_options(mlfq_pipeline_tests PRIVATE
  -fno-access-control
  $<$<CXX_COMPILER_ID:AppleClang>:-fexperimental-library>
)
target_include_directories(mlfq_pipeline_tests PRIVATE ../ ../../Basics)
target_link_libraries(mlfq_pipeline_tests PRIVATE Threads::Threads)
add_test(NAME mlfq_pipeline COMMAND mlfq_pipeline_tests)
set_tests_properties(mlfq_pipeline PROPERTIES TIMEOUT 30)
