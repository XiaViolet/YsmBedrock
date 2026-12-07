#pragma once

#include <string>

namespace ysm {
struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x+w && py < y+h; }
};

namespace ui {
enum class PageId {
    Closed, Models, Textures, Info, Settings, Preview, Roulette, Forms, Players, Import, Appearance, Controls, OtherSettings, Download, ExtraPlayerConfig, OpenModelFolder
};

struct WheelEntry {
    std::string key, label, description, form;
};
}
}
