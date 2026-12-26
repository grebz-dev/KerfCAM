cmake_minimum_required(VERSION 3.20)
project(KerfCAM VERSION 0.1.0 LANGUAGES C CXX)

option(KERFCAM_GUI "Build the desktop application (needs wxWidgets)" ON)
option(KERFCAM_FETCH_WX "Download and build wxWidgets instead of using an installed copy" OFF)
option(KERFCAM_TESTS "Build the tests" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(MSVC)
  add_compile_options(/utf-8 /bigobj)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX _USE_MATH_DEFINES)
endif()

# Lua 5.1, the version SheetCam posts and plugins are written for. It is compiled as C++ so
# that a script error unwinds through our code with exceptions instead of longjmp.
file(GLOB LUA_SRC third_party/lua-5.1/src/*.c)
list(FILTER LUA_SRC EXCLUDE REGEX "/(lua|luac|print)\\.c$")
set_source_files_properties(${LUA_SRC} PROPERTIES LANGUAGE CXX)
add_library(kerf_lua STATIC ${LUA_SRC})
target_include_directories(kerf_lua PUBLIC third_party/lua-5.1/include PRIVATE third_party/lua-5.1/src)
if(NOT MSVC)
  target_compile_options(kerf_lua PRIVATE -w)
endif()

add_library(kerf_core STATIC src/core/geom.cpp src/core/util.cpp src/core/model.cpp src/core/jobfile.cpp
  src/core/import.cpp src/core/toolpath.cpp src/core/scapi.cpp src/core/post.cpp)
target_include_directories(kerf_core PUBLIC src/core)
target_link_libraries(kerf_core PUBLIC kerf_lua)
if(NOT MSVC)
  target_compile_options(kerf_core PRIVATE -Wall -Wno-misleading-indentation)
endif()

add_executable(kerfcam-cli src/cli/main.cpp)
target_link_libraries(kerfcam-cli PRIVATE kerf_core)

if(KERFCAM_GUI)
  add_subdirectory(src/gui)
endif()
if(KERFCAM_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

include(GNUInstallDirs)
