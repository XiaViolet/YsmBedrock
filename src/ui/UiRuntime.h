#pragma once

#include "ModelTypes.h"
#include "PreviewTypes.h"
#include <cctype>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace ysm { namespace ui { namespace actions {

inline std::string str(Json const& j, char const* key, std::string fallback = {}) {
    auto p = j.find(key); return p != j.end() && p->is_string() ? p->get<std::string>() : fallback;
}
inline std::string lower(std::string s) { for (auto& c : s) if (static_cast<unsigned char>(c)<128) c=static_cast<char>(std::tolower(c)); return s; }
inline std::string number(double n) { std::ostringstream s; s << std::setprecision(4) << n; return s.str(); }
inline Json const& properties(Json const& descriptor) {
    static const Json empty=Json::object();
    auto it=descriptor.find("properties");
    return it!=descriptor.end() && it->is_object() ? *it : empty;
}
inline Json const& buttons(Json const& descriptor) {
    static const Json empty=Json::array();
    auto const& info=properties(descriptor);
    auto it=info.find("extra_animation_buttons");
    return it!=info.end() && it->is_array() ? *it : empty;
}
inline void eraseUtf8(std::string& s) { if(s.empty())return; auto i=s.size()-1; while(i && (static_cast<unsigned char>(s[i])&0xc0)==0x80)--i; s.erase(i); }
inline std::string fit(std::string const& s, std::size_t columns) {
    std::size_t i=0,n=0; for(;i<s.size();++i) if((static_cast<unsigned char>(s[i])&0xc0)!=0x80) {
        auto width=static_cast<unsigned char>(s[i])>=128?2u:1u;
        if(n+width>columns)break; n+=width;
    }
    return i<s.size()?s.substr(0,i)+"…":s;
}

constexpr int kMouseLeft = 1;
constexpr int kMouseRight = 2;
constexpr int kMouseWheel = 4;

constexpr float kYawPerPixel = 1.5f;
constexpr float kPitchLimit = 90.f;

constexpr float kZoomPerScroll = .07f;
constexpr float kJavaPreviewScale = 80.f;
constexpr float kPreviewZoomMin = 18.f / kJavaPreviewScale;
constexpr float kPreviewZoomMax = 360.f / kJavaPreviewScale;
constexpr float kPreviewPanLimit = 1.f;

inline void rotatePreview(PreviewCamera& camera, float dx, float dy) {
    camera.yaw = std::remainder(camera.yaw + kYawPerPixel * dx, 360.f);
    camera.pitch = std::clamp(camera.pitch - dy, -kPitchLimit, kPitchLimit);
}
inline void panPreview(PreviewCamera& camera, float dx, float dy, float side) {
    if (!(side > 0)) return;
    camera.panX = std::clamp(camera.panX + dx / side, -kPreviewPanLimit, kPreviewPanLimit);
    camera.panY = std::clamp(camera.panY + dy / side, -kPreviewPanLimit, kPreviewPanLimit);
}
inline void zoomPreview(PreviewCamera& camera, float scroll) {
    camera.zoom = std::clamp(camera.zoom * (1.f + kZoomPerScroll * scroll), kPreviewZoomMin, kPreviewZoomMax);
}

constexpr float kYawSettingStep = 3.6f;
constexpr float kPitchSettingStep = 1.8f;
constexpr float kZoomSettingStep = .07f;
constexpr float kPanSettingStep = .02f;

inline int previewSettingValue(Json const& settings, char const* key, int fallback) {
    auto it = settings.find(key);
    return it != settings.end() && it->is_number_integer() ? std::clamp(it->get<int>(), 0, 100) : fallback;
}
inline PreviewCamera previewCameraFromSettings(Json const& settings) {
    PreviewCamera camera;
    camera.yaw = 15.f +
        kYawSettingStep * static_cast<float>(previewSettingValue(settings, "hud_preview_yaw", 50) - 50);
    camera.pitch = std::clamp(
        -7.f + kPitchSettingStep *
            static_cast<float>(previewSettingValue(settings, "hud_preview_pitch", 46) - 46),
        -kPitchLimit, kPitchLimit);
    camera.zoom = std::clamp(1.f + kZoomSettingStep *
            static_cast<float>(previewSettingValue(settings, "hud_preview_zoom", 50) - 50),
        kPreviewZoomMin, kPreviewZoomMax);
    camera.panX = std::clamp(kPanSettingStep *
            static_cast<float>(previewSettingValue(settings, "hud_preview_pan_x", 50) - 50),
        -kPreviewPanLimit, kPreviewPanLimit);
    camera.panY = std::clamp(kPanSettingStep *
            static_cast<float>(previewSettingValue(settings, "hud_preview_pan_y", 50) - 50),
        -kPreviewPanLimit, kPreviewPanLimit);
    return camera;
}
inline int previewYawSetting(float yaw) {
    float wrapped = std::remainder(yaw, 360.f);
    if (wrapped < -165.f) wrapped += 360.f;
    return std::clamp(static_cast<int>(std::lround((wrapped - 15.f) / kYawSettingStep)) + 50, 0, 100);
}
inline int previewPitchSetting(float pitch) {
    float clamped = std::clamp(pitch, -kPitchLimit, kPitchLimit);
    return std::clamp(
        static_cast<int>(std::lround((clamped + 7.f) / kPitchSettingStep)) + 46, 0, 100);
}
inline int previewZoomSetting(float zoom) {
    float clamped = std::clamp(zoom, kPreviewZoomMin, kPreviewZoomMax);
    return std::clamp(static_cast<int>(std::lround((clamped - 1.f) / kZoomSettingStep)) + 50, 0, 100);
}
inline int previewPanSetting(float pan) {
    float clamped = std::clamp(pan, -kPreviewPanLimit, kPreviewPanLimit);
    return std::clamp(static_cast<int>(std::lround(clamped / kPanSettingStep)) + 50, 0, 100);
}

} } }
