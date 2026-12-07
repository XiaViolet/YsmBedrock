#include "NativeMenuPreview.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/renderer/screen/MinecraftUIRenderContext.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdexcept>

namespace ysm {
namespace {
using Clock = std::chrono::steady_clock;
std::uint64_t elapsedUs(Clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
}
}
void NativeMenuPreview::reset() {
    uploaded.reset();
    group.reset();
    lastFrame = 0;
}
MenuPreviewDrawStats NativeMenuPreview::draw(MinecraftUIRenderContext& context, UiRect rect, MenuPreviewFrame const& image, std::uint64_t frame) {
    MenuPreviewDrawStats stats;
    if (rect.w <= 0 || rect.h <= 0) return stats;
    auto textures = context.mClient.getTextureGroup();
    if (!textures) return stats;
    if (group.lock() != textures) { reset(); group = textures; }
    static std::atomic_uint64_t uploadId{};
    auto create = [&](std::shared_ptr<TextureImage const> const& bitmap) {
        ModelTexture texture;
        texture.uv = bitmap;
        return NativeTextureUpload::create(textures, texture, {}, "menu_" + std::to_string(++uploadId));
    };
    auto accountUpload = [&](std::uint64_t bytes, Clock::time_point start) {
        ++stats.uploads;
        stats.uploadBytes += bytes;
        stats.uploadUs += elapsedUs(start);
    };
    auto const& bitmap = image.bitmap;
    if (!bitmap.width || !bitmap.height || bitmap.rgba.size() != std::size_t(bitmap.width) * bitmap.height * 4) {

        uploaded.reset();
        lastFrame = 0;
        return stats;
    }
    if (!uploaded || frame != lastFrame) {
        bool updated = false;
        if (uploaded) {
            auto start = Clock::now();
            updated = uploaded->updateColor(bitmap);
            if (updated) accountUpload(bitmap.rgba.size(), start);
        }
        if (!updated) {
            auto start = Clock::now();
            auto copy = std::make_shared<TextureImage const>(bitmap);
            uploaded = create(copy);
            accountUpload(copy->rgba.size(), start);
        }
        lastFrame = frame;
    }

    float frameWidth = static_cast<float>(bitmap.width), frameHeight = static_cast<float>(bitmap.height);
    float fit = std::min(rect.w / frameWidth, rect.h / frameHeight);
    float drawWidth = frameWidth * fit, drawHeight = frameHeight * fit;
    context.drawImage(*uploaded->textures().color->mClientTexture,
        {rect.x + (rect.w - drawWidth) * .5f, rect.y + (rect.h - drawHeight) * .5f}, {drawWidth, drawHeight},
        {0, 0}, {1, 1}, false);
    context.flushImages(mce::Color(255,255,255), 1.f, HashedString("ui_textured_and_glcolor"));
    ++stats.draws;
    ++stats.flushes;
    stats.drew = true;
    return stats;
}
}
