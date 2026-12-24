cmake_minimum_required(VERSION 3.16)
project(Thryce VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(OpenGL REQUIRED)
find_package(glfw3 REQUIRED)

add_library(thryce_imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/imgui_demo.cpp
    imgui/backends/imgui_impl_glfw.cpp
    imgui/backends/imgui_impl_opengl3.cpp
)
target_include_directories(thryce_imgui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/imgui
    ${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends
)
target_link_libraries(thryce_imgui PUBLIC glfw OpenGL::GL)

add_executable(thryce
    src/main.cpp
    src/scene.cpp
    src/renderer.cpp
    src/image.cpp
)
target_include_directories(thryce PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(thryce PRIVATE thryce_imgui Threads::Threads ZLIB::ZLIB)
target_compile_options(thryce PRIVATE
    "$<$<CONFIG:Release>:-O3;-march=native;-ffast-math>"
    -Wall -Wextra -Wpedantic
)

if(MSVC)
    target_compile_options(thryce PRIVATE /W4)
else()
    target_compile_options(thryce PRIVATE $<$<CONFIG:Release>:-fno-math-errno>)
endif()

install(TARGETS thryce RUNTIME DESTINATION bin)
