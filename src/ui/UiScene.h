#pragma once
#include <array>
#include <memory>

namespace ysm { struct TextureImage; }

#include "ModelPack.h"
#include "ModelPreview.h"
#include "UiIcons.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ysm {
struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x+w && py < y+h; }
};

struct UiPaint {
    UiRect rect;
    std::uint32_t color;
    std::string text;
    float scale = 1;
    bool centered = false;
    float radius = 0;
    int wheelSector = -1;
    bool line = false;
    float endX = 0, endY = 0;
    bool rawColor = false;
    UiIcon icon = UiIcon::None;

    std::shared_ptr<TextureImage const> image;
    std::array<float, 4> uv{};
    bool overlay = false;
    bool isAtlasItem() const { return !text.empty() || icon != UiIcon::None; }
    bool isImage() const { return image != nullptr; }
};

struct UiCommand {
    std::string kind, key;
    double value = 0;
    int label = -1;
    std::uint64_t generation = 0;
    std::string texture;
};

struct LibraryPreview {
    std::string source, name, animation;
    Json languages = Json::object(), descriptor = Json::object();
    std::vector<std::string> clips;

    std::shared_ptr<TextureImage const> previewBackground, previewForeground;
    std::vector<std::string> textures;
    std::vector<std::shared_ptr<TextureImage const>> authorAvatars;
    std::shared_ptr<ModelPreview const> renderer;
    std::size_t texture = 0;
    bool fixedRotation = false;
};

struct UiSnapshot {
    std::uint64_t generation = 0;
    std::string source, texture, message, locale{"en_us"};
    Json descriptor = Json::object(), language = Json::object(), catalog = Json::array();
    Json values = Json::object(), settings = Json::object();
    Json players = Json::array(), room = Json::object();
    std::vector<std::string> textures, clips;
    std::shared_ptr<LibraryPreview const> browsing;
    std::shared_ptr<ModelPreview const> renderer;
    std::vector<std::shared_ptr<TextureImage const>> authorAvatars;

    std::shared_ptr<TextureImage const> uiIcons, uiDefaultCard;

    std::uint64_t cardArtGeneration = 0;
    std::string browseLoading, modelsFolder;
    bool enabled = false, loading = false, debugOverlay = false, tacz = false, taczState = false;
    bool operator==(UiSnapshot const&) const = default;
};

struct UiScene {
    std::vector<UiPaint> paint, cursor;
    std::uint64_t revision = 0;
    std::optional<UiRect> preview;
    std::shared_ptr<TextureImage const> previewForeground;
    std::optional<std::size_t> previewTexture;
    PreviewCamera previewCamera;
    std::string previewClip;
    bool animatePreview = false, libraryPreview = false, livePlayerPreview = false;
    std::size_t overlayStart = static_cast<std::size_t>(-1);
};
}
