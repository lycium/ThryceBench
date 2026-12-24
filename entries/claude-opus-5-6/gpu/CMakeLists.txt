cmake_minimum_required(VERSION 3.24)
project(thryce_gpu LANGUAGES CXX)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -ffast-math")

find_package(ZLIB REQUIRED)
find_package(Vulkan REQUIRED COMPONENTS glslc)
find_package(glfw3 REQUIRED)
find_package(Threads REQUIRED)

include(FetchContent)
FetchContent_Declare(imgui URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b.tar.gz DOWNLOAD_EXTRACT_TIMESTAMP OFF)
FetchContent_MakeAvailable(imgui)
add_library(imgui STATIC ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glfw Vulkan::Vulkan)

# Shaders are compiled to C arrays and embedded, so the binary has no runtime files.
set(SPV_DIR ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SPV_DIR})
set(SHADER_DEPS ${CMAKE_SOURCE_DIR}/shaders/common.glsl ${CMAKE_SOURCE_DIR}/shaders/noise.glsl ${CMAKE_SOURCE_DIR}/src/types.h)
function(shader source output)
  add_custom_command(OUTPUT ${SPV_DIR}/${output}.inc
    COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -Werror ${ARGN} -mfmt=c ${CMAKE_SOURCE_DIR}/shaders/${source}.comp -o ${SPV_DIR}/${output}.inc
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/${source}.comp ${SHADER_DEPS} VERBATIM)
  set(SHADERS ${SHADERS} ${SPV_DIR}/${output}.inc PARENT_SCOPE)
endfunction()
shader(trace trace0 -DMODE=0)
shader(trace trace1 -DMODE=1)
shader(trace trace2 -DMODE=2)
shader(height height)
shader(edges edges)
shader(dither dither)

add_executable(thryce src/main.cpp src/editor.cpp src/scene.cpp src/renderer.cpp ${SHADERS})
target_include_directories(thryce PRIVATE ${SPV_DIR})
target_compile_options(thryce PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(thryce PRIVATE imgui Vulkan::Vulkan ZLIB::ZLIB Threads::Threads)
