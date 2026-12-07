#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace ysm {
struct TextureImage;
inline constexpr double previewFrameFill = .86;

struct PreviewCamera {
    float yaw = 15, pitch = -7, zoom = 1, panX = 0, panY = 0;
    float headYaw = 0, headPitch = 0;
    bool operator==(PreviewCamera const&) const = default;
};
struct PreviewMeshVertex {
    float x, y, z, u, v;
    std::uint32_t color;
};
struct PreviewMesh {
    std::vector<PreviewMeshVertex> vertices;
    std::shared_ptr<TextureImage const> skin, background, foreground;
};

}
