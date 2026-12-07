#pragma once

#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include <utility>
#include <array>

namespace ysm {
struct TextureImage;
inline constexpr double previewFrameFill = .86;

struct PreviewCamera {
    float yaw = 15, pitch = -7, zoom = 1, panX = 0, panY = 0;
    float headYaw = 0, headPitch = 0;
    bool operator==(PreviewCamera const&) const = default;
};
struct PreviewRigVertex {
    float x, y, z, u, v, light, nx, ny, nz;
    std::uint32_t boneIndex, flags;
};
struct PreviewRigBone {
    std::string name;
    int parent = -1;
    std::array<float, 3> pivot{}, restRotation{}, minBounds{}, maxBounds{};
    bool hasGeometry = false;
};
struct PreviewRigGeometry {
    std::vector<PreviewRigBone> bones;
    std::vector<std::pair<std::string, std::uint32_t>> sortedBoneNames;
    std::vector<PreviewRigVertex> vertices;
    std::size_t approxBytes() const {
        return bones.capacity() * sizeof(PreviewRigBone) +
               sortedBoneNames.capacity() * sizeof(sortedBoneNames.front()) +
               vertices.capacity() * sizeof(PreviewRigVertex);
    }
};
struct PreviewBoneFrame {
    float world[16];
    std::uint32_t color, flags, padding[2]{};
};
static_assert(sizeof(PreviewBoneFrame) == 80);
struct PreviewRigDraw {
    std::shared_ptr<PreviewRigGeometry const> geometry;
    std::shared_ptr<TextureImage const> skin;
    std::vector<PreviewBoneFrame> bones;
    float projXY[4]{}, projZ[2]{};
    bool noLighting = false, cullOneSided = false, anyBoneTranslucent = false;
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
