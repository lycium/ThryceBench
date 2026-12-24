#pragma once
#include "scene.h"
#include <string>
bool saveScene(const std::string& path, const Scene& s);
bool loadScene(const std::string& path, Scene& s);
