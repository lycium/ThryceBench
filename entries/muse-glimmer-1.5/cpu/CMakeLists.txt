cmake_minimum_required(VERSION 3.16)
project(Thryce CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
find_package(OpenGL REQUIRED)
find_package(glfw3 REQUIRED)
find_package(ZLIB REQUIRED)

add_executable(thryce
  src/main.cpp
  src/renderer.cpp
  src/dither.cpp
  src/png.cpp
  src/presets.cpp
  src/scene_io.cpp
  imgui/imgui.cpp
  imgui/imgui_draw.cpp
  imgui/imgui_tables.cpp
  imgui/imgui_widgets.cpp
  imgui/backends/imgui_impl_glfw.cpp
  imgui/backends/imgui_impl_opengl2.cpp
)
target_include_directories(thryce PRIVATE src imgui imgui/backends)
target_link_libraries(thryce PRIVATE OpenGL::GL glfw ZLIB::ZLIB)
target_compile_options(thryce PRIVATE -O3 -march=native -ffast-math -Wall -Wextra -Wno-unused-parameter)
