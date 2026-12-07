#pragma once

#include "ui/UiScene.h"
#include <string>
#include <vector>

namespace ysm::ui {

struct Hit {
    UiRect rect;
    std::string id;
};

struct Range {
    UiRect rect;
    std::string id, route;
    double min = 0, max = 0, step = 0;
    bool setting = false;
};
}
