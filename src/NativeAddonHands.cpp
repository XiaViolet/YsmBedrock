#include "NativeAddonHands.h"
#include "ContentHash.h"
#include "HandSlotBinding.h"
#include "NativePoseLayout.h"
#include "NativeEquipmentEvaluation.h"
#include "ModelResourceLimits.h"
#include "TaczCompat.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/model/models/DataDrivenModel.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/model/Geometry.h"
#include "mc/client/model/GeometryGroup.h"
#include "mc/client/model/GeometryInfo.h"
#include "mc/client/model/GeometryPtr.h"
#include "mc/client/model/geom/ModelPart.h"
#include "mc/client/model/models/DataDrivenGeometry.h"
#include "mc/client/model/models/SkinnedMesh.h"
#include "mc/client/renderer/controller/RenderControllerToProcess.h"
#include "mc/client/world/actor/animation/ClientAnimationComponent.h"
#include "mc/world/actor/RenderParams.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ModelPartLocator.h"
#include "mc/world/actor/animation/BoneOrientation.h"
#include "mc/client/renderer/actor/ActorResourceDefinition.h"
#include "mc/client/renderer/actor/ActorTextureInfo.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core/file/Path.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/resources/PackInstance.h"
#include "mc/resources/ResourcePack.h"
#include "mc/resources/ResourcePackStack.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/world/actor/player/SerializedSkinRef.h"
#include "mc/world/actor/player/SerializedSkinImpl.h"
#include <algorithm>
#include <cctype>
#include <unordered_map>
#ifdef YSM_COMPARE_EQUIPMENT
#include "../tests/equipment_ab.h"
#endif

namespace ysm {
namespace {
std::mutex registryMutex;
#ifndef YSM_LL13_EQUIPMENT
std::mutex registrationMutex;
#endif
std::map<std::string, std::weak_ptr<NativeAddonHands>, std::less<>> registry;
bool handJoint(std::string_view name, bool left) {
    for (auto stem : left ? std::array<std::string_view, 2>{"handl", "lefthand"}
                          : std::array<std::string_view, 2>{"handr", "righthand"})
        if (name == stem || (name.starts_with(stem) && name.size() > stem.size() && name[stem.size()] == '_')) return true;
    return false;
}

using Hands = std::array<std::string, 2>;
using SkinLayers = std::map<std::string, std::string>;
std::string lowercase(std::string value) {
    for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}
Json packJson(ResourcePackManager& packs, std::string const& path) {
    std::string text;
    if (!packs.load(ResourceLocation(Core::PathView(path)), text) || text.size() > MaxModelResourceFile) return {};
    return Json::parse(text, nullptr, false, true);
}
SkinLayers readSkinLayers(ResourcePackManager& packs) {
    auto player = packJson(packs, "entity/player.entity.json");
    if (!player.is_object() || !player.contains("minecraft:client_entity")) return {};
    auto const& entity = player.at("minecraft:client_entity");
    if (!entity.is_object() || !entity.contains("description")) return {};
    auto const& actor = entity.at("description");
    if (!actor.is_object() || actor.value("identifier", std::string{}) != "minecraft:player"
        || !actor.contains("render_controllers") || !actor.at("render_controllers").is_array()
        || !actor.contains("geometry") || !actor.at("geometry").is_object()) return {};
    std::set<std::string> active, paths, skin, privateLayers;
    for (auto const& entry : actor.at("render_controllers")) {
        if (entry.is_string()) active.insert(lowercase(entry.get<std::string>()));
        else if (entry.is_object()) for (auto const& [id, _] : entry.items()) active.insert(lowercase(id));
    }
    for (auto const& layer : *packs.mFullStack->mStack) {
        layer.mPack->forEachIn(Core::Path("render_controllers"), [&](Core::Path const& file) {
            std::string path(file.getUtf8StringView());
            std::replace(path.begin(), path.end(), '\\', '/');
            auto dir = path.find("render_controllers/");
            if (dir != path.npos) path.erase(0, dir);
            else path.insert(0, "render_controllers/");
            if (path.ends_with(".json")) paths.insert(std::move(path));
        }, layer.mSubpackIndex, true);
    }
    for (auto const& path : paths) {
        auto doc = packJson(packs, path);
        if (!doc.is_object() || !doc.contains("render_controllers")) continue;
        for (auto const& [id, draw] : doc.at("render_controllers").items()) {
            if (!active.contains(lowercase(id)) || !draw.is_object()) continue;
            auto geo = draw.find("geometry");
            if (geo == draw.end() || !geo->is_string()) continue;
            auto geometry = lowercase(geo->get<std::string>());
            auto textures = draw.find("textures");
            bool playerSkin = textures != draw.end() && textures->is_array() && textures->size() == 1
                && (*textures)[0].is_string() && lowercase((*textures)[0].get<std::string>()) == "texture.default";
            // A shared alias may be drawn by several controllers. One private or
            // conditional texture is sufficient to leave its geometry untouched.
            std::string references = geometry;
            if (auto arrays = draw.find("arrays"); arrays != draw.end() && arrays->contains("geometries"))
                references += " " + lowercase(arrays->at("geometries").dump());
            for (auto const& [alias, _] : actor.at("geometry").items()) {
                auto key = lowercase(alias), token = "geometry." + key;
                if (playerSkin && geometry == token) skin.insert(key);
                if (playerSkin) continue;
                for (auto at = references.find(token); at != references.npos; at = references.find(token, at + 1)) {
                    auto end = at + token.size();
                    if (end == references.size() || (!std::isalnum(static_cast<unsigned char>(references[end]))
                        && references[end] != '_' && references[end] != '.'))
                        privateLayers.insert(key);
                }
            }
        }
    }
    SkinLayers result;
    for (auto const& [alias, id] : actor.at("geometry").items()) {
        auto key = lowercase(alias);
        if (id.is_string() && skin.contains(key) && !privateLayers.contains(key)) result.emplace(key, lowercase(id.get<std::string>()));
    }
    return result;
}
std::shared_ptr<SkinLayers const> playerSkinLayers(ResourcePackManager& packs) {
    struct Pack { std::weak_ptr<ResourcePack> owner; int subpack; unsigned revision; };
    static std::mutex mutex;
    static std::vector<Pack> signature;
    static std::shared_ptr<SkinLayers const> result;
    std::scoped_lock lock(mutex);
    if (!packs.mFullStack) return {};
    auto const& stack = *packs.mFullStack->mStack;
    if (result && std::ranges::equal(signature, stack, [](auto const& saved, auto const& current) {
        return saved.owner.lock() == current.mPack.get() && saved.subpack == current.mSubpackIndex && saved.revision == current.mRevision;
    })) return result;
    auto updated = std::make_shared<SkinLayers>(readSkinLayers(packs));
    signature.clear();
    for (auto const& entry : stack) signature.push_back({entry.mPack.get(), entry.mSubpackIndex, entry.mRevision});
    return result = std::move(updated);
}
bool playerSkinUv(Json const& bone, bool left) {
    auto cubes = bone.find("cubes");
    if (cubes == bone.end() || !cubes->is_array() || cubes->empty()) return false;
    if (bone.contains("poly_mesh") || bone.contains("texture_meshes")) return false;
    bool hasSkin = false;
    for (auto const& cube : *cubes) {
        auto size = cube.value("size", Json{});
        if (size != Json::array({3, 12, 4}) && size != Json::array({4, 12, 4})) return false;
        auto uv = cube.value("uv", Json{});
        bool faces = uv.is_object();
        if (faces && uv.contains("north")) uv = uv.at("north").value("uv", Json{});
        if (!uv.is_array() || uv.size() != 2 || !uv[0].is_number() || !uv[1].is_number()) return false;
        double u = uv[0].get<double>() - (faces ? 4 : 0), v = uv[1].get<double>() - (faces ? 4 : 0);
        bool base = (u == 40 && v == 16) || (left && u == 32 && v == 48);
        bool sleeve = (u == 40 && v == 32) || (left && u == 48 && v == 48);
        if (!base && !sleeve) return false;
        hasSkin |= base;
    }
    return hasSkin;
}
Hands findSkinHands(Geometry const& geometry) {
    Hands result;
    auto const& nodes = *geometry.mNodes;
    if (geometry.mTextureDimensions->x != 64 || geometry.mTextureDimensions->y != 64
        || !nodes.contains("rightarm") || !nodes.contains("leftarm")) return {};
    for (auto const& [name, node] : nodes) {
        for (unsigned side = 0; side < 2; ++side) {
            if (!handJoint(name, side) || *node.mParentName != (side ? "leftarm" : "rightarm")) continue;
            if (!result[side].empty() || node.mBoxes->empty()) return {};
            auto size = *node.mBoxes->front().mSize;
            if ((size.x != 3 && size.x != 4) || size.y != 12 || size.z != 4) return {};
            result[side] = name;
        }
    }
    if (result[0].empty() || result[1].empty()) return {};
    for (auto const& [_, node] : nodes)
        if (*node.mParentName == result[0] || *node.mParentName == result[1]) return {};
    return result;
}

Json readArmGeometry(::Json::Value const& document) {
    auto const& model = document["minecraft:geometry"][0];
    auto const& bones = model["bones"];
    Json arms = Json::array();
    unsigned drawableSides = 0;
    std::map<std::string, unsigned> sideByName{{"rightarm", 0}, {"leftarm", 1}};
    // Opacity and winding correction can append further children with different prefixes.
    for (unsigned i = 0; i < bones.size(); ++i) {
        auto const& bone = bones[i];
        auto name = bone["name"].asString({});
        auto parent = bone["parent"].asString({});
        if (name == "rightitem" || name == "leftitem") continue;
        if (name.starts_with("__ysm_fp_rightarm_")) sideByName[name] = 0;
        else if (name.starts_with("__ysm_fp_leftarm_")) sideByName[name] = 1;
        else if (auto it = sideByName.find(parent); it != sideByName.end()) sideByName[name] = it->second;
        else continue;
        auto copy = Json::parse(bone.toStyledString());
        if ((copy.contains("cubes") && !copy.at("cubes").empty()) || copy.contains("poly_mesh") || copy.contains("texture_meshes"))
            drawableSides |= 1u << sideByName.at(name);
        arms.push_back(std::move(copy));
    }
    if (drawableSides != 3) arms.clear();
    return {{"bones", std::move(arms)}, {"description", Json::parse(model["description"].toStyledString())}};
}

std::shared_ptr<GeometryInfo> makeHandRig(IClientInstance& client, GeometryInfo const& source,
    Hands const& hands, Json const& arms) {
    if (arms.at("bones").empty()) return {};
    // Read from Bedrock's active pack stack, including packed worlds.
    auto path = *source.mPtr->mSourceFilePathWithExtension;
    std::replace(path.begin(), path.end(), '\\', '/');
    auto modelPath = path.find("models/");
    if (modelPath == std::string::npos) return {};
    path.erase(0, modelPath);
    std::string bytes;
    if (!client.getResourcePackManager().load(ResourceLocation(Core::PathView(path)), bytes)
        || bytes.size() > MaxModelResourceFile) return {};
    auto doc = Json::parse(bytes, nullptr, false, true);
    if (!doc.is_object() || !doc.contains("minecraft:geometry")) return {};
    for (auto& base : doc.at("minecraft:geometry")) {
        if (base.at("description").value("identifier", "") != source.mName->getString()) continue;
        auto& bones = base.at("bones");
        // Keep the pack's bone names, pivots and animations. Only its player-skin
        // arm faces are replaced. This is a separate hand-only rendering layer.
        unsigned mask = 0;
        for (auto& bone : bones) {
            auto name = bone.value("name", "");
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c){ return std::tolower(c); });
            if (name == hands[0] || name == hands[1]) {
                bool left = name == hands[1];
                if (!playerSkinUv(bone, left)) return {};
                mask |= 1u << left;
                for (auto key : {"cubes", "poly_mesh", "texture_meshes"}) bone.erase(key);
            }
        }
        if (mask != 3) return {};
        for (auto arm : arms.at("bones")) {
            auto parent = arm.value("parent", "");
            if (parent == "leftarm" || parent == "rightarm") arm["parent"] = hands[parent == "leftarm"];
            bones.push_back(std::move(arm));
        }
        for (auto field : {"texture_width", "texture_height"})
            base["description"][field] = arms.at("description").at(field);
        Json mapped{{"format_version", "1.16.0"}, {"minecraft:geometry", Json::array({std::move(base)})}};
        auto content = mapped.dump();
        auto id = "geometry.ysm_addon_hands." + contentSha256(std::span(
            reinterpret_cast<unsigned char const*>(content.data()), content.size())).substr(0, 32);
        mapped["minecraft:geometry"][0]["description"]["identifier"] = id;
#ifdef YSM_LL13_EQUIPMENT
        // This complete, generated rig is local to the skin. The GeometryPtr
        // retains its GeometryInfo after the private group's lifetime ends.
        auto group = std::make_shared<GeometryGroup>();
        group->loadModelPackFromStringSync(id, mapped.dump(), MinEngineVersion::fromString("1.21.0"));
        GeometryPtr rig(*group, HashedString(id));
        std::shared_ptr<GeometryInfo> result = rig.mGeometryInfoPtr;
        return result && result->mPtr ? result : nullptr;
#else
        auto group = client.getGeometryGroup();
        std::scoped_lock registering(registrationMutex);
        group->loadModelPackFromStringSync(id, mapped.dump(), MinEngineVersion::fromString("1.21.0"));
        // Only the actor definition and its baked renderer retain this transient asset.
        std::scoped_lock lock(*group->mGeometryLock);
        auto entry = group->mGeometries->extract(HashedString(id));
        return entry.empty() ? nullptr : std::move(entry.mapped());
#endif
    }
    return {};
}
}

std::shared_ptr<NativeAddonHands> NativeAddonHands::publish(std::string const& name, SerializedSkinRef const& skin) {
    std::scoped_lock lock(registryMutex);
    std::erase_if(registry, [](auto const& r) { return r.second.expired(); });
    auto& slot = registry[name];
    if (auto existing = slot.lock()) return existing;
    auto entry = std::make_shared<NativeAddonHands>();
    entry->serialized = std::make_shared<SerializedSkinRef>();
    *entry->serialized = skin;
    slot = entry;
    return entry;
}

void NativeAddonHands::setSkinColor(std::shared_ptr<BedrockTextureData const> color) {
    std::scoped_lock lock(mutex);
    skinColor = std::move(color);
}

void NativeAddonHands::resolve(ActorResourceDefinition& definition, std::string_view alias) {
    if (definition.mIsAttachable) return;
    auto main = definition.mGeometryMap->find("default");
    if (main == definition.mGeometryMap->end() || !main->second.mGeometryInfoPtr) return;
    auto const& id = main->second.mGeometryInfoPtr->mName->getString();
    if (!id.starts_with("geometry.ysm_bedrock.") || alias.empty()) return;
    std::shared_ptr<NativeAddonHands> state;
    {
        std::scoped_lock lock(registryMutex);
        auto it = registry.find(id);
        if (it != registry.end()) state = it->second.lock();
    }
    if (!state) return;
    if (auto client = ll::service::getClientInstance()) {
        std::scoped_lock lock(state->mutex);
        // Pack-supplied player definitions can finish merging after the skin setup pass.
        // Bind their player-skin slot before the renderer snapshots its textures.
        if (state->skinColor) {
            auto skin = definition.mTextureMap->find("default");
            if (skin != definition.mTextureMap->end()
                && skin->second.mResourceLocations->mColorLocation->mPath->value.empty()) {
                auto& color = skin->second.mTexturePtrs->mColorTexture->mClientTexture;
                if (color != state->skinColor) color = state->skinColor;
            }
        }
        auto witness = definition.mGeometryMap->find(state->witnessAlias);
        if (state->boundDefinition == &definition && state->boundDefault.lock() == main->second.mGeometryInfoPtr
            && state->boundSize == definition.mGeometryMap->size() && witness != definition.mGeometryMap->end()
            && witness->second.mGeometryInfoPtr == state->boundWitness.lock()) return;
        state->bind(*client, definition);
        state->boundDefinition = &definition;
        state->boundDefault = main->second.mGeometryInfoPtr;
        state->boundSize = definition.mGeometryMap->size();
    }
}

void NativeAddonHands::bind(IClientInstance& client, ActorResourceDefinition& definition) {
    std::erase_if(cache, [](auto const& entry) { return entry.first.expired(); });
    witnessAlias = "default";
    std::shared_ptr<SkinLayers const> layers;
    for (auto& [name, alias] : *definition.mGeometryMap) {
        auto& source = alias.mGeometryInfoPtr;
        if (!source || !source->mPtr || source->mName->getString().starts_with("geometry.ysm")) continue;
        auto hands = findSkinHands(*source->mPtr);
        if (hands[0].empty()) continue;
        if (!layers) layers = playerSkinLayers(client.getResourcePackManager());
        if (!layers) continue;
        auto layer = layers->find(lowercase(name));
        if (layer == layers->end() || layer->second != lowercase(source->mName->getString())) continue;
        auto found = cache.find(source);
        if (found == cache.end()) {
            std::shared_ptr<GeometryInfo> mapped;
            try {
                if (armGeometry.is_null()) armGeometry = readArmGeometry(*serialized->mSkinImpl->mObject.mGeometryData);
                mapped = makeHandRig(client, *source, hands, armGeometry);
            } catch (std::exception const& e) {
                ll::mod::NativeMod::current()->getLogger().debug("Skipped add-on hand geometry {}: {}", name, e.what());
            }
            found = cache.emplace(source, std::move(mapped)).first;
        }
        if (found->second) { source = found->second; witnessAlias = name; }
    }
    boundWitness = definition.mGeometryMap->at(witnessAlias).mGeometryInfoPtr;
}

namespace {
bool hasMappedHands(RenderParams& params) {
    auto model = params.mModel.lock();
    if (!model) return false;
    static thread_local std::weak_ptr<DataDrivenModel> last;
    static thread_local bool mapped = false;
    if (last.lock() != model) {
        last = model;
        mapped = std::ranges::any_of(*model->mGeometries, [](auto const& g) {
            return g && g->mSourceGeometry->mGeometryInfoPtr
                && g->mSourceGeometry->mGeometryInfoPtr->mName->getString().starts_with("geometry.ysm_addon_hands.");
        });
    }
    return mapped;
}
struct GunLayout {
    std::weak_ptr<DataDrivenGeometry> owner;
    std::array<ModelPart const*, 2> arms{};
    std::array<ModelPart const*, 2> placeholders{};
#ifdef YSM_LL13_EQUIPMENT
    // A hint only. Other actors and skin changes can supply a different layout.
    int lastSocket = -1;
#endif
};
bool hasPlaceholderArmFaces(Geometry const& source, ModelPart const& part) {
#ifdef YSM_LL13_EQUIPMENT
    auto const* node = source.getNode(part.mName->getString());
    if (!node) return false;
    auto const& bone = *node;
#else
    auto node = source.mNodes->find(part.mName->getString());
    if (node == source.mNodes->end()) return false;
    auto const& bone = node->second;
#endif
    if (bone.mBoxes->empty() || !bone.mTextureMeshes->empty()
        || !bone.mMesh->mTris->empty() || !bone.mMesh->mQuads->empty()) return false;
    // Some rigs park the base arm and the sleeve UV outside the weapon atlas.
    // Bedrock can still sample a coloured edge there. Keep intentionally textured gloves.
    return std::ranges::all_of(*bone.mBoxes, [&](auto const& box) {
        auto const& size = *box.mSize;
        return (size.x == 4 || size.x == 3) && size.y == 12 && size.z == 4 && !box.mUsesFaceUVs
            && (box.mTex->x >= source.mTextureDimensions->x || box.mTex->y >= source.mTextureDimensions->y);
    });
}
GunLayout* gunLayout(std::shared_ptr<DataDrivenGeometry> const& geometry) {
    auto const& source = geometry->mSourceGeometry->mGeometryInfoPtr;
    if (!source || !source->mPtr || source->mName->getString().starts_with("geometry.ysm")) return nullptr;
    static thread_local std::map<DataDrivenGeometry const*, GunLayout> layouts;
    if (auto it = layouts.find(geometry.get()); it != layouts.end() && it->second.owner.lock() == geometry)
        return &it->second;
    std::erase_if(layouts, [](auto const& entry) { return entry.second.owner.expired(); });
    GunLayout layout{geometry};
    for (auto const& part : *geometry->mModelParts) {
        if (!part.mParent) continue;
        auto const& parent = part.mParent->mName->getString();
        auto const& name = part.mName->getString();
        bool left = parent == "leftarm";
        if (!left && parent != "rightarm") continue;
        if (!part.mChildren->empty() && (handJoint(name, left) || name == (left ? "leftitem" : "rightitem")))
            layout.arms[left] = part.mParent;
        if (handJoint(name, left) && hasPlaceholderArmFaces(*source->mPtr, part)) layout.placeholders[left] = &part;
    }
    return &layouts.insert_or_assign(geometry.get(), std::move(layout)).first->second;
}
std::shared_ptr<DataDrivenGeometry> activeGunGeometry(ClientAnimationComponent& client) {
    for (auto const& entry : *client.mRenderControllersToProcess) {
        auto geometry = entry.mGeo.lock();
        auto* layout = geometry ? gunLayout(geometry) : nullptr;
        if (layout && layout->arms[0]) return geometry;
    }
    return {};
}
std::array<ModelPart const*, 2> matchingPlaceholders(ClientAnimationComponent& component, RenderController const* controller) {
    auto const& selected = *component.mRenderControllersToProcess;
    auto entry = std::ranges::find_if(selected, [&](auto const& e) { return e.mRenderController.get() == controller; });
    if (entry == selected.end()) return {};
    auto gun = entry->mGeo.lock();
    auto* layout = gun ? gunLayout(gun) : nullptr;
    if (!layout || !layout->arms[0] || (!layout->placeholders[0] && !layout->placeholders[1])) return {};
    std::array<ModelPart const*, 2> matched{};
    for (auto const& other : selected) {
        auto hands = other.mGeo.lock();
        if (!hands) continue;
        auto const& info = hands->mSourceGeometry->mGeometryInfoPtr;
        if (!info || !info->mPtr || !info->mName->getString().starts_with("geometry.ysm_addon_hands.")) continue;
        for (unsigned side = 0; side < matched.size(); ++side) {
            auto* part = layout->placeholders[side];
            if (!part) continue;
#ifdef YSM_LL13_EQUIPMENT
            if (info->mPtr->getNode(part->mName->getString())) matched[side] = part;
#else
            if (info->mPtr->mNodes->contains(part->mName->getString())) matched[side] = part;
#endif
        }
    }
    return matched;
}
auto findBone(auto& bones, std::string_view name) {
    return std::ranges::find_if(bones, [name](auto const& b) { return b.mName->getString() == name; });
}
#ifdef YSM_LL13_EQUIPMENT
using Orientations = std::vector<BoneOrientation>;

BoneOrientation const* indexedBone(Orientations const& bones, std::string_view name, int& index) {
    return namedPoseBone(bones, name, index, [](auto const& b) -> decltype(auto) { return b.mName->getString(); });
}

BoneOrientation const* bakedArm(Orientations const& bones, GunLayout const& layout, unsigned side) {
    int index = layout.arms[side] ? static_cast<int>(layout.arms[side]->mBoneOrientationIndex) : -1;
    return indexedBone(bones, side ? "leftarm" : "rightarm", index);
}
#endif
}

thread_local AddonFirstPersonHands* AddonFirstPersonHands::active = nullptr;
bool hasActiveAddonGun(Actor& actor) {
    auto* client = actor.getAnimationComponent().tryGetClient();
    return client && activeGunGeometry(*client);
}
AddonFirstPersonHands::AddonFirstPersonHands(ClientAnimationComponent& client)
: previous(std::exchange(active, this)), component(client) {}
AddonFirstPersonHands::~AddonFirstPersonHands() { active = previous; }
std::array<ModelPart const*, 2> AddonFirstPersonHands::duplicates(RenderController const* controller) {
    if (!active || !controller) return {};
    if (active->lastController != controller) {
        active->parts = matchingPlaceholders(active->component, controller);
        active->lastController = controller;
    }
    return active->parts;
}

namespace {
AddonLimbPose readLimb(BoneOrientation const* limb) {
    if (!limb) return {};
    auto const& current = limb->mTransform->mData;
    auto const& rest = limb->mDefaultTransform->mData;
    auto p = *current[0] - *rest[0], r = *current[1] - *rest[1];
    return {{p.x, p.y, p.z}, {r.x, r.y, r.z}, true};
}
AddonLimbPose readLimb(std::vector<BoneOrientation> const& bones, std::string_view name) {
    auto it = findBone(bones, name);
    return readLimb(it == bones.end() ? nullptr : &*it);
}
#if !defined(YSM_LL13_EQUIPMENT) || defined(YSM_COMPARE_EQUIPMENT)
std::optional<AddonEquipmentPose> scannedShoulders(AnimationComponent& component, DataDrivenGeometry const& gun) {
    for (auto const& [id, bones] : *component.mBoneOrientations) {
        if (id != gun.mSkeletalHierarchyIndex) continue;
        AddonEquipmentPose pose;
        for (unsigned side = 0; side < 2; ++side) {
            pose.shoulders[side] = readLimb(bones, side ? "leftarm" : "rightarm");
            pose.shoulders[side].position = {};
        }
        return pose;
    }
    return {};
}
#endif
#ifdef YSM_LL13_EQUIPMENT
std::optional<AddonEquipmentPose> nativeShoulders(AnimationComponent const& component,
    std::shared_ptr<DataDrivenGeometry> const& gun) {
    auto* layout = gunLayout(gun);
    if (!layout) return {};
    // Use the orientations supplied to this render pass. Looking the rig up again
    // through the client can miss the equipped weapon or initialize another pose.
    auto const& hierarchies = *component.mBoneOrientations;
    auto rig = std::ranges::find_if(hierarchies,
        [&](auto const& entry) { return entry.first == gun->mSkeletalHierarchyIndex; });
    if (rig == hierarchies.end()) return {};
    auto const& bones = rig->second;
    AddonEquipmentPose pose;
    for (unsigned side = 0; side < 2; ++side) {
        pose.shoulders[side] = readLimb(bakedArm(bones, *layout, side));
        // The mesh already carries its translation in the rendered weapon.
        pose.shoulders[side].position = {};
    }
    return pose;
}
#endif
}

std::optional<AddonEquipmentPose> addonEquipmentPose(RenderParams& params,
    std::vector<BoneOrientation> const& playerBones, bool mainhand, bool offhand, bool taczArmPose) {
    auto* component = params.mAnimationComponent;
    auto* client = component ? component->tryGetClient() : nullptr;
    if (!client) return {};
    AddonEquipmentPose result;
    if (mainhand && hasMappedHands(params)) if (auto geometry = activeGunGeometry(*client)) {
#ifdef YSM_COMPARE_EQUIPMENT
        auto pose = equipment_ab::measure("shoulders", [&] { return scannedShoulders(*component, *geometry); },
            [&] { return nativeShoulders(*component, geometry); });
#elif defined(YSM_LL13_EQUIPMENT)
        auto pose = nativeShoulders(*component, geometry);
#else
        auto pose = scannedShoulders(*component, *geometry);
#endif
        if (pose) {
            result = *pose;
            if (result.shoulders[0].driven && result.shoulders[1].driven) return result;
        }
    }
    // TaCZ renders its guns as held items and rotates the native arm bones in
    // its own pass. Those rotations never reach a replaced YSM model on their
    // own, so carry them over when the model ships no tac:* poses of its own.
    if (mainhand && taczArmPose && tacz::armPoseEnabled() && params.mActor) {
        if (auto gun = tacz::gunId(params.mActor->getCarriedItem())) {
            for (unsigned i = 0; i < 2; ++i) {
                result.shoulders[i] = readLimb(playerBones, i ? "leftarm" : "rightarm");
                // The native arms keep the hand frame; only the pose is mirrored.
                result.shoulders[i].position = {};
            }
            result.driveArms = result.shoulders[0].driven || result.shoulders[1].driven;
            if (result.driveArms) return result;
        }
    }
    auto attached = [&](AttachableSlotIndex slot) {
        auto index = static_cast<std::size_t>(slot);
        auto const& children = *component->mChildAnimationComponents;
        return index < children.size() && children[index].mChildObjectKey && children[index].mChildAnimationComponent;
    };
    if (!(mainhand && attached(AttachableSlotIndex::CarriedItem))
        && !(offhand && attached(AttachableSlotIndex::OffhandItem))) return {};
    auto mask = evaluatedEquipmentChannels(*component, params);
    if (!mask) return {};
    static constexpr std::array<std::string_view, 4> names{"rightarm", "leftarm", "rightitem", "leftitem"};
    auto compose = [&](auto limbAt) -> std::optional<AddonEquipmentPose> {
        auto pose = result;
        for (unsigned side = 0; side < 2; ++side) {
            if (mask & (RightShoulder << side)) pose.shoulders[side] = limbAt(side);
            if (mask & (RightWrist << side)) pose.wrists[side] = limbAt(2 + side);
            pose.nativeFrames[side] = (side ? offhand : mainhand) && (pose.shoulders[side].driven || pose.wrists[side].driven);
        }
        return pose;
    };
#if !defined(YSM_LL13_EQUIPMENT) || defined(YSM_COMPARE_EQUIPMENT)
    auto scanned = [&] { return compose([&](unsigned i) { return readLimb(playerBones, names[i]); }); };
#endif
#ifdef YSM_LL13_EQUIPMENT
    auto indexed = [&] {
        static thread_local std::array<int, 4> slots{-1, -1, -1, -1};
        return compose([&](unsigned i) { return readLimb(indexedBone(playerBones, names[i], slots[i])); });
    };
#endif
#ifdef YSM_COMPARE_EQUIPMENT
    return equipment_ab::measure("limbs", scanned, indexed);
#elif defined(YSM_LL13_EQUIPMENT)
    return indexed();
#else
    return scanned();
#endif
}

void alignAddonEquipmentLocators(RenderParams& params, std::vector<BoneOrientation> const& playerBones,
    std::array<bool, 2> const& nativeFrames) {
    auto* component = params.mAnimationComponent;
    auto model = params.mModel.lock();
    if (!component || component->mModelPartLocators->empty() || !model) return;
    for (auto const& geo : *model->mGeometries) {
        if (!geo || !geo->mSourceGeometry->mGeometryInfoPtr || !geo->mSourceGeometry->mGeometryInfoPtr->mPtr) continue;
        auto hierarchy = geo->mSkeletalHierarchyIndex;
        auto rig = std::ranges::find_if(*component->mBoneOrientations, [&](auto const& h) { return h.first == hierarchy; });
        if (rig == component->mBoneOrientations->end() || &rig->second == &playerBones) continue;
        auto const& nodes = *geo->mSourceGeometry->mGeometryInfoPtr->mPtr->mNodes;
        std::array<bool, 2> sockets{};
        for (auto const& [_, locator] : *component->mModelPartLocators) {
            if (locator.mSkeletalHierarchyIndex != hierarchy) continue;
            auto node = nodes.find(locator.mBoneName->getString());
            for (std::size_t remaining = nodes.size(); node != nodes.end() && remaining; --remaining) {
                auto const& name = node->first;
                if (name == "rightitem" || name == "leftitem") { sockets[name == "leftitem"] = true; break; }
                node = nodes.find(*node->second.mParentName);
            }
        }
        if (!sockets[0] && !sockets[1]) continue;
        // A player-side effects rig may have a marker cube on each locator.
        // The independent carried equipment has its own component and is drawn separately.
        for (unsigned side = 0; side < 2; ++side) {
            if (!sockets[side] || !nativeFrames[side]) continue;
            auto name = side ? "leftitem" : "rightitem";
            auto native = findBone(playerBones, name);
            auto target = findBone(playerBones, side ? "__ysm_world_leftitem" : "__ysm_world_rightitem");
            auto wrist = findBone(rig->second, name);
            auto node = nodes.find(name);
            if (native == playerBones.end() || target == playerBones.end() || wrist == rig->second.end() || node == nodes.end()) continue;
            auto parent = findBone(rig->second, *node->second.mParentName);
            if (parent == rig->second.end()) continue;
            auto delta = equipmentLocatorOffset(*parent->mMatrix->_m, *native->mMatrix->_m, *target->mMatrix->_m);
            if (!delta) continue;
            auto const& p = delta->position;
            *wrist->mTransform->mData[0] += Vec3(p.x, p.y, p.z);
            auto& scale = *wrist->mTransform->mData[2];
            scale.x *= delta->scale.x;
            scale.y *= delta->scale.y;
            scale.z *= delta->scale.z;
        }
    }
}

namespace {
#if !defined(YSM_LL13_EQUIPMENT) || defined(YSM_COMPARE_EQUIPMENT)
std::optional<glm::vec3> scannedGrip(AnimationComponent& component, DataDrivenGeometry const& gun,
    std::string_view targetName) {
    std::optional<glm::vec3> source, target;
    for (auto const& [id, bones] : *component.mBoneOrientations) {
        bool native = id == gun.mSkeletalHierarchyIndex;
        // Measure from the player's wrist. The pack may translate rightItem and
        // countertranslate its gun child; both transforms already exist in the mesh.
        auto bone = findBone(bones, native ? std::string_view("rightarm") : std::string_view(targetName));
        if (bone != bones.end()) {
            auto const& m = *bone->mMatrix->_m;
            if (auto point = addonGripPosition(m, native)) (native ? source : target) = *point;
        }
        if (source && target) return *target - *source;
    }
    return {};
}
#endif
#ifdef YSM_LL13_EQUIPMENT
std::optional<glm::vec3> nativeGrip(ClientAnimationComponent& client, DataDrivenGeometry const& gun,
    GunLayout& layout, std::string_view targetName) {
    std::optional<glm::vec3> source, target;
    for (auto const& [id, poses] : *client.mBoneOrientations) {
        bool weapon = id == gun.mSkeletalHierarchyIndex;
        auto* bone = weapon ? bakedArm(client.getBoneOrientationsFromGeometry(gun), layout, 0)
                            : indexedBone(poses, targetName, layout.lastSocket);
        if (bone) {
            if (auto point = addonGripPosition(*bone->mMatrix->_m, weapon)) (weapon ? source : target) = *point;
        }
        if (source && target) return *target - *source;
    }
    return {};
}
#endif
}
std::optional<AddonGunGrip> addonGunGrip(std::shared_ptr<DataDrivenGeometry> const& geometry,
    RenderController& controller, RenderParams& params, unsigned copy) {
    auto* layout = gunLayout(geometry);
    auto* component = params.mAnimationComponent;
    if (!layout || !layout->arms[0] || !component || !hasMappedHands(params)) return {};
    auto targetName = copy ? "__ysm_rightitem" + std::to_string(copy) : std::string("__ysm_world_rightitem");
#ifdef YSM_LL13_EQUIPMENT
    auto* client = component->tryGetClient();
    if (!client) return {};
#ifdef YSM_COMPARE_EQUIPMENT
    auto offset = equipment_ab::measure("grip", [&] { return scannedGrip(*component, *geometry, targetName); },
        [&] { return nativeGrip(*client, *geometry, *layout, targetName); });
#else
    auto offset = nativeGrip(*client, *geometry, *layout, targetName);
#endif
#else
    auto offset = scannedGrip(*component, *geometry, targetName);
#endif
    if (!offset) return {};
    return AddonGunGrip{&controller, layout->arms, layout->placeholders, *offset};
}

AddonGunPaletteScope::AddonGunPaletteScope(SkinnedMesh& mesh, AddonGunGrip const& grip) {
    saved.reserve(2 * std::min(mesh.mSkinnedParts->size(), mesh.mBoneMatrices->size()));
    auto shift = [&](std::vector<glm::mat4>& palette, std::size_t index) {
        auto& matrix = palette[index];
        saved.push_back({&palette, index, matrix[3]});
        matrix[3] += glm::vec4(grip.offset * matrix[3].w, 0.f);
    };
    auto const& parts = *mesh.mSkinnedParts;
    for (std::size_t i = 0; i < parts.size() && i < mesh.mBoneMatrices->size(); ++i) {
        auto* part = parts[i];
        // Weapon, magazine and firing effect can be siblings on different arms.
        while (part && part != grip.arms[0] && part != grip.arms[1]) part = part->mParent;
        if (!part) continue;
        shift(*mesh.mBoneMatrices, i);
        if (i < mesh.mPreviousBoneMatrices->size()) shift(*mesh.mPreviousBoneMatrices, i);
    }
}
AddonGunPaletteScope::~AddonGunPaletteScope() {
    for (auto& entry : saved)
        if (entry.index < entry.palette->size()) (*entry.palette)[entry.index][3] = entry.translation;
}

}
