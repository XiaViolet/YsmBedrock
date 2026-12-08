#pragma once
#include "AnimationSampler.h"
#include "AnimationControllers.h"
#include "EntityQueries.h"
#include "PreviewTypes.h"
#include <cstdint>
#include <memory>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
namespace ysm {
struct ClientGeometry;
struct GeometryFaces;
struct GunArmVertex { glm::vec3 position, normal; glm::vec2 uv; };
std::vector<GunArmVertex> gunArmVertices(ClientGeometry const& geometry, bool left);

struct PreviewShoulders {
    static Json readJson(std::string_view bytes);
    static TextureImage readSkin(std::string path, std::string_view bytes);
    Json const* model = nullptr;
    Pose const* pose = nullptr;
    std::array<TextureImage const*, 2> skins{};
};

struct PreviewHandGrips {
    std::array<std::array<std::optional<glm::mat4>, 8>, 2> slots{};
};
struct PreviewPose {
    Pose bones;
    BoneVisuals visuals;
};

struct PreviewPoseView {
    Pose const& bones;
    BoneVisuals const& visuals;
};

class ModelPreview {
    std::shared_ptr<Json const> geometry, controllerDocument;
    std::set<std::string> previewFields;
    std::string catalogClip;
    mutable double lastHoverStart = -1, lastFadeStart = -1, lastFocusStart = -1;
    std::vector<ModelTexture> textures;
    std::shared_ptr<TextureImage const> background, foreground;

    std::shared_ptr<TextureImage const> thumbnailImage;
    bool noLighting = false;
    bool forceCutout = false;
    bool catalogFixedRotation = false;
    double catalogWidthScale = 1.0, catalogHeightScale = 1.0;
    std::shared_ptr<AnimationSampler const> sampler;
    mutable AnimationControllers controllers;
    mutable AnimationEvaluation evaluation;
    mutable EntityQueries queries;
    mutable Pose lastPose;
    std::shared_ptr<PreviewRigGeometry const> rigGeometry;
    PreviewRigDraw rigDraw(std::size_t texture, PreviewPoseView pose, glm::dmat4 const& root,
        glm::dvec3& low, glm::dvec3& high) const;

    mutable std::uint64_t lastPoseDigest = 0;
    GeometryFaces collect(std::string const& clip, double time, PreviewCamera const& view,
        std::size_t texture, PreviewPose const* live, PreviewShoulders shoulders, PreviewHandGrips* grips = nullptr) const;
    struct CardCopy {};
    ModelPreview(ModelPreview const& assets, CardCopy);
    GeometryFaces collectLibrary(std::string const& clip, double time, PreviewCamera const& view,
        TextureImage const& skin, std::size_t texture) const;
public:
    static constexpr int BodyFramePixels = 224;

    static constexpr double FrameFill = previewFrameFill;
    explicit ModelPreview(ModelPack const& source, std::shared_ptr<AnimationSampler const> bodySampler = {});
    // A card borrows immutable geometry and programs. Its controller clocks and Molang variables belong to one tile.
    std::unique_ptr<ModelPreview> forkForCard() const;
    std::size_t cardStateBytes(bool ownsAssets) const;
    std::shared_ptr<TextureImage const> backdrop() const { return background; }
    std::shared_ptr<TextureImage const> frontLayer() const { return foreground; }
    double catalogFadeSeconds() const;
    PreviewPose catalogPose(std::size_t texture, double time, bool tile, double hoverStart,
                            double fadeStart, double focusStart) const;
    PreviewRigDraw catalogRigDraw(std::size_t texture, PreviewPose const& pose, float width=52, float height=70) const;
    PreviewRigDraw libraryRigDraw(std::string const& clip, double time, PreviewCamera const& view, std::size_t texture) const;
    PreviewRigDraw frameRigDraw(std::string const& clip, double time, PreviewCamera const& view, std::size_t texture,
        float aspect, bool javaFraming) const;
    PreviewMesh catalogFrame(std::size_t texture, double time, bool tile, double hoverStart,
                             double fadeStart, double focusStart) const;
    PreviewPoseView samplePose(std::string const& clip, double time, std::size_t texture,
        PreviewCamera const* inventoryView = nullptr, bool computeDigest = true,
        std::span<AnimationLayer const> catalogLayers = {}) const;
    PreviewMesh meshInLibrary(std::string const& clip, double time, PreviewCamera const& view, std::size_t texture) const;
    TextureImage renderInLibrary(std::string const& clip, double time, PreviewCamera const& view,
        std::size_t texture, unsigned width, unsigned height) const;
    PreviewMesh mesh(std::string const& clip, double time, PreviewCamera const& view, std::size_t texture, PreviewPose const* live = nullptr) const;

    PreviewMesh meshInFrame(std::string const& clip, double time, PreviewCamera const& view, std::size_t texture,
        float frameAspect, PreviewPose const* live = nullptr) const;

    PreviewMesh meshInCatalogCard(std::size_t texture, PreviewPose const& pose,
                                  float width = 52.f, float height = 70.f) const;
    TextureImage render(std::string clip, double time, PreviewCamera const& view, std::size_t texture,
        bool decorations = true, PreviewPose const* live = nullptr, PreviewShoulders shoulders = {},
        PreviewHandGrips* grips = nullptr) const;
    Json report() const;

    static std::uint64_t poseDigest(Pose const& bones, BoneVisuals const& visuals);
    std::uint64_t sampledPoseDigest() const { return lastPoseDigest; }
    std::shared_ptr<TextureImage const> thumbnail() const { return thumbnailImage; }
};
}
