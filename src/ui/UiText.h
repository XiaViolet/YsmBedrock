#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::ui {

enum class PageId {
    Closed, Models, Textures, Info, Settings, Preview, Roulette, Forms, Players, Import, Appearance, Controls, OtherSettings, Download, ExtraPlayerConfig, OpenModelFolder
};

struct PageText {
    char const* zhTitle;
    char const* enTitle;
    char const* zhHint;
    char const* enHint;
};

inline PageText const& pageText(PageId page) {
    static constexpr PageText table[] = {
        {"", "", "", ""},
        {"模型库", "Model Library", "点选模型即可预览。", "Select a model to preview it."},
        {"模型贴图", "Model Textures", "换一张贴图，换一种心情。", "Choose a new texture for your model."},
        {"模型信息", "Model Info", "每一个模型，都有创作者的故事。", "Learn about the model and its creators."},
        {"本地设置", "Local Settings", "调整自己的观看与操作体验。", "Customize your controls and visuals."},
        {"动作预览", "Emote Preview", "查看模型自带的动作与外观设置。", "Preview the model's animations and appearance settings."},
        {"动作转盘", "Emote Wheel", "转动转盘，快速切换动作。", "Spin the wheel to switch emotes."},
        {"模型设置", "Model Settings", "由模型作者提供的外观与动作选项。", "Appearance and animation options provided by the author."},
        {"联机玩家", "Players", "查看同一房间里其它玩家的模型。", "See the models other players use."},
        {"导入模型", "Import Model", "选择本机的模型包或源文件夹。", "Choose a local model pack or source folder."},
        {"外观与性能", "Appearance & Performance", "自定义主题和预览性能。", "Customize the theme and preview performance."},
        {"按键与兼容", "Controls & Compatibility", "修改按键绑定，并调整第三方枪械模组兼容。",
         "Change key bindings and third-party gun mod compatibility."},
        {"其他设置", "Other Settings", "", ""},
        {"下载与房间同步", "Downloads and room sync", "", ""},
        {"纸娃娃设置", "HUD avatar settings", "", ""},
        {"模型文件夹", "Model folder", "", ""},
    };
    auto index = static_cast<std::size_t>(page);
    return index < std::size(table) ? table[index] : table[0];
}

inline std::size_t utf8Stride(unsigned char c) {
    return c < 128 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : 4;
}

inline std::string plainText(std::string const& value) {
    std::string out;
    for (std::size_t i = 0; i < value.size();) {
        if (value.compare(i, 2, "§") == 0) {
            i += 2;
            if (i < value.size()) i += utf8Stride(static_cast<unsigned char>(value[i]));
            continue;
        }
        auto n = std::min(utf8Stride(static_cast<unsigned char>(value[i])), value.size() - i);
        out.append(value, i, n);
        i += n;
    }
    return out;
}

inline float glyphWidth(unsigned char c) {
    return c >= 128 ? 9.f : c == ' ' || c == '.' || c == ',' || c == ':' || c == 'i' || c == 'l' ? 3.f : 6.f;
}

inline std::string fitText(std::string const& input, float width, float scale = 1) {
    auto value = plainText(input);
    float used = 0;
    std::size_t i = 0;
    while (i < value.size()) {
        auto c = static_cast<unsigned char>(value[i]);
        if (value[i] == '\n' || used + (glyphWidth(c) + 8) * scale > width) break;
        used += glyphWidth(c) * scale;
        i += std::min(utf8Stride(c), value.size() - i);
    }
    return i < value.size() ? value.substr(0, i) + "…" : value;
}

inline std::vector<std::string> wrapText(std::string const& input, float width, float scale = 1) {
    auto value = plainText(input);
    std::vector<std::string> out;
    std::string row;
    float used = 0;
    for (std::size_t i = 0; i < value.size();) {
        auto c = static_cast<unsigned char>(value[i]);
        auto n = std::min(utf8Stride(c), value.size() - i);
        if (value[i] == '\n') {
            out.push_back(std::move(row));
            row.clear();
            used = 0;
            ++i;
            continue;
        }
        if (used + glyphWidth(c) * scale > width && !row.empty()) {
            out.push_back(std::move(row));
            row.clear();
            used = 0;
        }
        row.append(value, i, n);
        used += glyphWidth(c) * scale;
        i += n;
    }
    if (!row.empty()) out.push_back(std::move(row));
    return out;
}

inline std::string formatNumber(double value) {
    std::ostringstream stream;
    stream << std::setprecision(4) << value;
    return stream.str();
}
}
