#pragma once
#include "NativeTextureUpload.h"
#include "YsmUi.h"
#include <array>
#include <cstdint>

class MinecraftUIRenderContext;
namespace ysm {
struct MenuPreviewFrame {
    TextureImage bitmap;
    std::size_t vertices = 0;
    bool native = false;

    std::uint64_t poseDigest = 0;

    unsigned rtWidth = 0, rtHeight = 0;
    unsigned modelPixels = 0;
    std::array<int, 4> modelBBox{};
};

struct MenuPreviewDrawStats {
    std::uint64_t draws = 0, flushes = 0, uploads = 0, uploadBytes = 0, uploadUs = 0;
    bool drew = false;
};

class NativeMenuPreview {
    std::weak_ptr<mce::TextureGroup> group;
    std::uint64_t lastFrame = 0;
    std::shared_ptr<NativeTextureUpload> uploaded;
public:
    void reset();
    [[nodiscard]] MenuPreviewDrawStats draw(MinecraftUIRenderContext& context, UiRect rect,
        MenuPreviewFrame const& image, std::uint64_t frame);
};
}
