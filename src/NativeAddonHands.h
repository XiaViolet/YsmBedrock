#pragma once
#include "ModelPack.h"
#include <memory>
#include <mutex>
#include <optional>
#include <glm/mat4x4.hpp>

class ActorResourceDefinition;
struct BedrockTextureData;
class GeometryInfo;
class DataDrivenGeometry;
class RenderParams;
class RenderController;
class SkinnedMesh;
class ModelPart;
class IClientInstance;
class SerializedSkinRef;
class ClientAnimationComponent;
class BoneOrientation;
class Actor;
namespace ysm {
struct AddonGunGrip {
    RenderController const* controller;
    std::array<ModelPart const*, 2> arms;
    std::array<ModelPart const*, 2> placeholders;
    glm::vec3 offset;
};
bool hasActiveAddonGun(Actor& actor);
std::optional<AddonGunGrip> addonGunGrip(std::shared_ptr<DataDrivenGeometry> const& geometry,
    RenderController& controller, RenderParams& params, unsigned copy);
struct AddonLimbPose {
    glm::vec3 position{}, rotation{};
    bool driven = false;
};
struct AddonEquipmentPose {
    std::array<AddonLimbPose, 2> shoulders{}, wrists{};
    std::array<bool, 2> nativeFrames{};
    // A third-party gun mod poses the native arm bones and expects the player
    // model to follow. Mirror those rotations onto the YSM arms instead of
    // hiding them the way an add-on gun's own arms are handled.
    bool driveArms = false;
};
std::optional<AddonEquipmentPose> addonEquipmentPose(RenderParams& params,
    std::vector<BoneOrientation> const& playerBones, bool mainhand, bool offhand);
std::optional<AddonEquipmentPose> nativeTaczEquipmentPose(std::vector<BoneOrientation> const& playerBones);
void alignAddonEquipmentLocators(RenderParams& params, std::vector<BoneOrientation> const& playerBones,
    std::array<bool, 2> const& nativeFrames);
class AddonFirstPersonHands {
    static thread_local AddonFirstPersonHands* active;
    AddonFirstPersonHands* previous;
    ClientAnimationComponent& component;
    RenderController const* lastController{};
    std::array<ModelPart const*, 2> parts{};
public:
    explicit AddonFirstPersonHands(ClientAnimationComponent& component);
    AddonFirstPersonHands(AddonFirstPersonHands const&) = delete;
    AddonFirstPersonHands& operator=(AddonFirstPersonHands const&) = delete;
    ~AddonFirstPersonHands();
    static std::array<ModelPart const*, 2> duplicates(RenderController const* controller);
};
class AddonGunPaletteScope {
    struct Saved { std::vector<glm::mat4>* palette; std::size_t index; glm::vec4 translation; };
    std::vector<Saved> saved;
public:
    AddonGunPaletteScope(SkinnedMesh& mesh, AddonGunGrip const& grip);
    AddonGunPaletteScope(AddonGunPaletteScope const&) = delete;
    AddonGunPaletteScope& operator=(AddonGunPaletteScope const&) = delete;
    ~AddonGunPaletteScope();
};
// Per applied player skin. Resolves the native skin slot and the add-on's player-skin arms.
class NativeAddonHands {
    std::map<std::weak_ptr<GeometryInfo>, std::shared_ptr<GeometryInfo>, std::owner_less<>> cache;
    Json armGeometry;
    ActorResourceDefinition const* boundDefinition{};
    std::weak_ptr<GeometryInfo> boundDefault, boundWitness;
    std::string witnessAlias;
    std::size_t boundSize{};
    std::shared_ptr<SerializedSkinRef> serialized;
    std::shared_ptr<BedrockTextureData const> skinColor;
    std::mutex mutex;
    void bind(IClientInstance& client, ActorResourceDefinition& definition);
public:
    static std::shared_ptr<NativeAddonHands> publish(std::string const& name, SerializedSkinRef const& skin);
    void setSkinColor(std::shared_ptr<BedrockTextureData const> color);
    static void resolve(ActorResourceDefinition& definition, std::string_view alias);
};
}
