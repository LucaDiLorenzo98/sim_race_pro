# Host build: the hardware-independent core and its tests.
#   cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
# The firmware itself is built from board/odrive36.
cmake_minimum_required(VERSION 3.16)
project(srp_core_tests CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

file(GLOB CORE CONFIGURE_DEPENDS core/*.cpp)
file(GLOB TESTS CONFIGURE_DEPENDS tests/*.cpp)
add_executable(srp_tests ${CORE} ${TESTS})
target_include_directories(srp_tests PRIVATE core)
if(NOT MSVC)
  target_compile_options(srp_tests PRIVATE -Wall -Wextra -Wshadow -fsanitize=address,undefined -fno-sanitize-recover=undefined)
  target_link_options(srp_tests PRIVATE -fsanitize=address,undefined)
endif()

enable_testing()
add_test(NAME core COMMAND srp_tests)
