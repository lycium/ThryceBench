#pragma once
#include "scene.h"

// Launches the interactive Dear ImGui + GLFW + OpenGL2 editor.
// Only used without --headless; OpenGL presents the finished RGB565 frame.
int runEditor(Scene scene, float resScale);
