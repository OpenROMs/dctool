cmake_minimum_required(VERSION 3.16)
project(dctool VERSION 2.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(dctool_core STATIC
  src/ipbin_editor.cpp
  src/gdi_reader.cpp
  src/gdi_detect.cpp
  src/iso9660_reader.cpp
  src/gdi_extract.cpp
  src/gdi_sorttxt.cpp
  src/gdi_shrink.cpp
  src/gdi_fix.cpp
  src/gdi_to_iso.cpp
  src/dcp_builder.cpp
  src/dcp_patcher.cpp
  src/process_runner.cpp
  src/tool_resolver.cpp
  src/zip.cpp
  third_party/miniz/miniz.c
  third_party/miniz/miniz_tdef.c
  third_party/miniz/miniz_tinfl.c
  third_party/miniz/miniz_zip.c
)
target_include_directories(dctool_core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
)
target_compile_definitions(dctool_core PUBLIC DCTOOL_VERSION="${PROJECT_VERSION}")

if(MSVC)
  target_compile_options(dctool_core PRIVATE /W4)
  target_compile_definitions(dctool_core PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(dctool_core PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wpedantic>)
endif()

add_executable(dctool src/cli.cpp)
target_link_libraries(dctool PRIVATE dctool_core)

install(TARGETS dctool RUNTIME DESTINATION bin)

enable_testing()

include(FetchContent)
FetchContent_Declare(
  catch2_header
  URL https://github.com/catchorg/Catch2/releases/download/v2.13.10/catch.hpp
  URL_HASH SHA256=3725c0f0a75f376a5005dde31ead0feb8f7da7507644c201b814443de8355170
  DOWNLOAD_NO_EXTRACT TRUE
)
FetchContent_MakeAvailable(catch2_header)

add_executable(dctool_tests
  tests/test_main.cpp
  tests/test_ipbin_editor.cpp
  tests/test_gdi_reader.cpp
  tests/test_gdi_detect.cpp
  tests/test_iso9660_reader.cpp
  tests/test_gdi_extract.cpp
  tests/test_gdi_sorttxt.cpp
  tests/test_gdi_shrink.cpp
  tests/test_dcp_builder.cpp
  tests/test_dcp_patcher.cpp
)
target_include_directories(dctool_tests PRIVATE
  ${catch2_header_SOURCE_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz
)
target_link_libraries(dctool_tests PRIVATE dctool_core)

add_test(NAME dctool_tests COMMAND dctool_tests)
add_test(NAME dctool_version COMMAND dctool --version)
set_tests_properties(dctool_version PROPERTIES PASS_REGULAR_EXPRESSION "dctool 2\\.1\\.0")
add_test(NAME dctool_help COMMAND dctool --help)
set_tests_properties(dctool_help PROPERTIES PASS_REGULAR_EXPRESSION "dcp build")

foreach(gdi_cmd extract sorttxt shrink fix to-iso)
  add_test(NAME dctool_gdi_${gdi_cmd}_help COMMAND dctool gdi ${gdi_cmd} --help)
  set_tests_properties(dctool_gdi_${gdi_cmd}_help PROPERTIES
    PASS_REGULAR_EXPRESSION "Usage: dctool gdi ${gdi_cmd}")
endforeach()
