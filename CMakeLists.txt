cmake_minimum_required(VERSION 3.16)
project(OrcStream VERSION 0.1.0 LANGUAGES C)
option(ORCSTREAM_BUILD_TESTS "Build OrcStream API and wire protocol tests" ON)
option(ORCSTREAM_BUILD_EXAMPLES "Build standalone IQ capture/replay examples" ON)
# Strict C99 is enforced by the build, not just claimed in docs (P1-4):
# no GNU extensions (C_EXTENSIONS OFF on the library target below),
# warnings as errors on every target.
# MSVC has no C99 mode; /std:c11 is the closest strict mode.
if(MSVC)
 add_compile_options(/W4 /std:c11 /WX)
 # fopen/fread are fine here; silence MSVC C4996 deprecation noise (P1-4 fallout).
 add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
 add_compile_options(-Wall -Wextra -Wpedantic -Wconversion -Werror)
endif()
add_library(orcstream STATIC src/orcstream.c)
add_library(OrcStream::orcstream ALIAS orcstream)
target_include_directories(orcstream PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>)
target_compile_features(orcstream PUBLIC c_std_99)
set_target_properties(orcstream PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS OFF)
include(GNUInstallDirs)
install(TARGETS orcstream ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/orcstream DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
if(ORCSTREAM_BUILD_TESTS)
 enable_testing()
 add_executable(orcstream_tests tests/test_orcstream.c)
 target_link_libraries(orcstream_tests PRIVATE OrcStream::orcstream)
 add_test(NAME orcstream_unit COMMAND orcstream_tests)
endif()
if(ORCSTREAM_BUILD_EXAMPLES)
 add_executable(orcstream_producer examples/iq_producer.c)
 target_link_libraries(orcstream_producer PRIVATE OrcStream::orcstream)
 add_executable(orcstream_consumer examples/iq_consumer.c)
 target_link_libraries(orcstream_consumer PRIVATE OrcStream::orcstream)
 add_executable(orcstream_udp_demo examples/udp_loopback.c)
 target_link_libraries(orcstream_udp_demo PRIVATE OrcStream::orcstream)
 if(WIN32)
  target_link_libraries(orcstream_udp_demo PRIVATE ws2_32)
 endif()
 if(ORCSTREAM_BUILD_TESTS)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
   add_test(NAME orcstream_udp_loopback
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/udp_loopback.py
      $<TARGET_FILE:orcstream_udp_demo>)
   add_test(NAME orcstream_udp_loopback_replay
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/udp_loopback_replay.py
      $<TARGET_FILE:orcstream_udp_demo>)
   add_test(NAME independent_iq_roundtrip
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/independent_roundtrip.py
      $<TARGET_FILE:orcstream_producer> $<TARGET_FILE:orcstream_consumer> ${CMAKE_CURRENT_BINARY_DIR})
   add_test(NAME udp_loopback
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/udp_loopback.py
      $<TARGET_FILE:orcstream_udp_demo>)
  endif()
 endif()
endif()
if(ORCSTREAM_BUILD_TESTS)
 add_executable(orcstream_bench tests/bench_orcstream.c)
 target_link_libraries(orcstream_bench PRIVATE OrcStream::orcstream)
endif()
