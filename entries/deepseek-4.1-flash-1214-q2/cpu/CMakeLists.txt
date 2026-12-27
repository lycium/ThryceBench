cmake_minimum_required(VERSION 3.20)
project(Thryce LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(ZLIB REQUIRED)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)
find_package(glfw3 QUIET)
if(NOT glfw3_FOUND)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GLFW3 REQUIRED IMPORTED_TARGET glfw3)
    set(THRYCE_GLFW PkgConfig::GLFW3)
else()
    set(THRYCE_GLFW glfw)
endif()

# Dear ImGui + GLFW/OpenGL3 backends, pre-staged under ./imgui
add_library(imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_glfw.cpp
    imgui/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC imgui imgui/backends)
target_compile_options(imgui PRIVATE -w)
target_link_libraries(imgui PUBLIC ${THRYCE_GLFW} OpenGL::GL Threads::Threads)

add_executable(thryce
    src/main.cpp
    src/scene.cpp
    src/png.cpp
    src/render.cpp
    src/editor.cpp
)
target_include_directories(thryce PRIVATE src)
target_include_directories(thryce SYSTEM PRIVATE imgui imgui/backends)
target_compile_options(thryce PRIVATE
    -O3 -march=native -ffast-math
    -Wall -Wextra -Wpedantic
)
target_link_libraries(thryce PRIVATE imgui ${THRYCE_GLFW} OpenGL::GL ZLIB::ZLIB Threads::Threads)
