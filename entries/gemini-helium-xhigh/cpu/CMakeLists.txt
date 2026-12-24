cmake_minimum_required(VERSION 3.24)
project(thryce LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(OpenGL REQUIRED)

find_package(glfw3 CONFIG QUIET)
if(NOT TARGET glfw)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GLFW REQUIRED IMPORTED_TARGET glfw3)
  add_library(glfw ALIAS PkgConfig::GLFW)
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.9
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

set(IMGUI_SOURCES
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)

add_library(imgui_lib STATIC ${IMGUI_SOURCES})
target_include_directories(imgui_lib SYSTEM PUBLIC
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui_lib PUBLIC glfw OpenGL::GL)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(imgui_lib PRIVATE -O2 -w)
endif()

add_executable(thryce
  src/main.cpp
  src/scene.cpp
  src/terrain.cpp
  src/tracer.cpp
  src/dither.cpp
  src/png.cpp
  src/editor.cpp
)

target_include_directories(thryce PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(thryce PRIVATE
  Threads::Threads
  ZLIB::ZLIB
  OpenGL::GL
  glfw
  imgui_lib
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(thryce PRIVATE
    -Wall -Wextra -Wpedantic -Wshadow
    $<$<CONFIG:Release>:-O3 -march=native -ffast-math -fno-math-errno -DNDEBUG>
    $<$<CONFIG:Debug>:-O1 -g>
  )
endif()
