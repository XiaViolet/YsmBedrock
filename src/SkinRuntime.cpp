#include "SkinRuntime.h"
#include "ModPaths.h"
#include "NativeAddonHands.h"
#include "NativeTextureUpload.h"
#include "ClientGeometry.h"
#include "ContentHash.h"
#include "mc/client/components/ClientSkinSystem.h"
#include "mc/client/components/ClientSkin.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/renderer/TextureGroup.h"
#include "mc/deps/core/image/Image.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core_graphics/ImageBuffer.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include "mc/deps/minecraft_renderer/renderer/TexturePtr.h"
#include "mc/client/renderer/actor/ActorResourceDefinition.h"
#include "mc/client/renderer/actor/ActorTextureInfo.h"
#include "mc/client/model/GeometryInfo.h"
#include "mc/client/model/GeometryPtr.h"
#include "mc/deps/json/Reader.h"
#include "mc/resources/MinEngineVersion.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/actor/player/SerializedSkinRef.h"
#include "mc/world/actor/player/SerializedSkinImpl.h"
#include <cstring>
#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <fstream>
#include <optional>
#include <utility>
#include <atomic>
#include "ll/api/mod/NativeMod.h"

namespace ysm {
void SkinRuntime::vanillaHands(Player& player, std::function<void()> const& draw) {
    if (!active || !original || !player.mSkin) { draw(); return; }
    SerializedSkinRef saved; saved = *player.mSkin;
    *player.mSkin = *original;
    try { draw(); } catch (...) { *player.mSkin = saved; throw; }
    *player.mSkin = saved;
}
struct SkinRuntime::TextureBindingState {
    std::string id;
    NativeTextureSet textures;
    std::filesystem::path diagnostics;
    std::shared_ptr<NativeAddonHands> addonHands;
};
std::shared_ptr<mce::Image const> SkinTextureResources::image() {
    std::scoped_lock lock(mutex);
    if (auto current = pixels.lock()) return current;
    auto const& source = *variant.uv;
    auto next = std::make_shared<mce::Image>(source.width, source.height, 1, mce::ImageFormat::RGBA8Unorm, mce::ImageUsage::SRGB);
    next->mAlphaUsage = mce::AlphaUsage::Transparent;
    next->resizeImageBytesToFitImageDescription();
    if (source.rgba.size() != next->mImageBytes.size()) throw std::runtime_error("Invalid model color image size");
    std::memcpy(next->mImageBytes.data(), source.rgba.data(), source.rgba.size());
    pixels = next;
    return next;
}
std::shared_ptr<NativeTextureUpload> SkinTextureResources::acquire(std::shared_ptr<mce::TextureGroup> const& group, bool& reused) {
    std::scoped_lock lock(mutex);
    std::erase_if(uploads, [](auto const& entry) { return entry.first.expired() || entry.second.expired(); });
    auto& slot = uploads[group];
    if (auto current = slot.lock(); current && current->residentIn(group)) {
        reused = true;
        return current;
    }
    auto next = NativeTextureUpload::createSkin(group, variant, encoding);
    reused = false;
    slot = next;
    return next;
}
SkinRuntime::SkinRuntime() = default;
SkinRuntime::~SkinRuntime() = default;

namespace {
std::string skinKey(ModelPack const& pack, std::string_view owner) {
    auto key = pack.renderKey();

    if (!owner.empty()) {
        auto bytes = std::span(reinterpret_cast<unsigned char const*>(owner.data()), owner.size());
        key += "_p" + contentSha256(bytes);
    }
    return key;
}
::Json::Value parseSkinGeometry(std::string const& document, std::string const& identifier) {
    ::Json::Value geometry;
    ::Json::Reader reader;
    if (!reader.parse(document, geometry, false)) throw std::runtime_error("Game rejected model JSON");
    geometry["minecraft:geometry"][0]["description"]["identifier"] = ::Json::Value(identifier);
    return geometry;
}

bool skinDiagnosticsWanted() { return loadprofile::enabled(); }
}
SkinRuntime::Prepared SkinRuntime::prepare(ModelPack const& pack, std::string_view owner, std::string const& geometry) {
    [[maybe_unused]] auto total = loadprofile::Scope("skin_prepare", "total_ms");
    auto result = std::make_unique<PreparedData>();
    result->owner = owner;
    result->key = skinKey(pack, owner);
    result->document = &geometry;
    result->variant = pack.currentTexture();
    auto start = std::chrono::steady_clock::now();
    result->geometry = parseSkinGeometry(geometry, "geometry.ysm_bedrock." + result->key);
    result->parseMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    loadprofile::setValue("skin_prepare", "parse_ms", result->parseMs);
    return result;
}

std::string_view SkinRuntime::playerSkinReadiness(IClientInstance& client, Player& player) {
    if (!player.mSkin) return "player_skin";
    if (!client.getTextureGroup()) return "texture_group";
    auto const& id = *player.mSkin->mSkinImpl->mObject.mId;
    if (id.starts_with("ysm.client.")) return "ready";
    return ClientSkinSystem::isAnySkinOfNameInitialized(client, id) ? "ready" : "skin_initialized";
}

void SkinRuntime::apply(IClientInstance& client, Player& player, ModelPack const& pack, std::string_view owner,
    std::string const* preparedGeometry, std::shared_ptr<SkinTextureResources> shared, Prepared prepared) {
    [[maybe_unused]] auto total = loadprofile::Scope("skin_apply", "total_ms");
    auto phase = [](char const* key, std::chrono::steady_clock::time_point started) {
        loadprofile::setValue("skin_apply", key, std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count());
    };
    auto const& variant = pack.currentTexture();
    if (prepared && (prepared->owner != owner || prepared->document != preparedGeometry ||
        prepared->variant.uv != variant.uv || prepared->variant.normal != variant.normal ||
        prepared->variant.specular != variant.specular)) prepared.reset();
    auto key = prepared ? std::move(prepared->key) : skinKey(pack, owner);
    if (active && activeKey == key) {
        renderName = pack.currentTexture().name;
        return;
    }

    static std::atomic_uint64_t publication{};
    auto nativeKey = key + "_s" + std::to_string(++publication);
    auto skinId = "ysm.client." + nativeKey;
    auto reducedId = "ysm.client.reduced." + nativeKey;
    bool premium = true;
    auto const& source = *pack.currentTexture().uv;
    int width = static_cast<int>(source.width), height = static_cast<int>(source.height);
    if (!shared) shared = std::make_shared<SkinTextureResources>(variant, pack.pbrEncoding);
    if (shared->variant.uv != variant.uv || shared->variant.normal != variant.normal ||
        shared->variant.specular != variant.specular || shared->encoding != pack.pbrEncoding)
        throw std::runtime_error("Shared skin resources do not match the selected model texture");
    auto imageStarted = std::chrono::steady_clock::now();
    auto nextImage = shared->image();
    phase("image_ms", imageStarted);
    auto const& image = *nextImage;
    std::optional<mce::Image> reducedTransport;

    auto geometryName = "geometry.ysm_bedrock." + key;
    std::string fallbackGeometry;
    if (!preparedGeometry) {
        fallbackGeometry = ClientGeometry::build(pack).document.dump();
        preparedGeometry = &fallbackGeometry;
    }
    std::size_t parseCount = 0;
    std::chrono::steady_clock::duration parseTime{};
    auto readGeometry = [&] {
        auto start = std::chrono::steady_clock::now();
        auto geometry = parseSkinGeometry(*preparedGeometry, geometryName);
        ++parseCount;
        parseTime += std::chrono::steady_clock::now() - start;
        return geometry;
    };
    ysm::Json patch = {{"geometry", {{"default", geometryName}}}};
    auto version = MinEngineVersion::fromString("1.21.0");
    mce::Image cape;
    auto serializeStarted = std::chrono::steady_clock::now();
    auto next = std::make_unique<SerializedSkinRef>(
        skinId, patch.dump(),
        image, static_cast<ushort>(width), static_cast<ushort>(height),
        cape, static_cast<ushort>(0), static_cast<ushort>(0), prepared ? std::move(prepared->geometry) : readGeometry(), version,
        "", "", true, premium, false, false, false, true);
    next->setFullId(skinId);
    next->setProfileHash(skinId);
    auto& nextData = next->mSkinImpl->mObject;
    nextData.mSkinImage->mDepth = 1;
    nextData.mSkinImage->mAlphaUsage = mce::AlphaUsage::Transparent;
    bool fullSizeValid = next->isValid();
    phase("serialize_ms", serializeStarted);
    bool const diagnose = skinDiagnosticsWanted();
    Json trace;
    if (diagnose) trace = Json{{"incoming_id", nextData.mId}, {"full_id", nextData.mFullId},
        {"geometry", nextData.mDefaultGeometryName}, {"resource_patch", nextData.mResourcePatch},
        {"image_width", nextData.mSkinImage->mWidth}, {"image_height", nextData.mSkinImage->mHeight},
        {"image_depth", nextData.mSkinImage->mDepth}, {"image_bytes", nextData.mSkinImage->mImageBytes.size()},
        {"skin_valid", fullSizeValid}};
    std::filesystem::path diagnostics;
    if (diagnose) diagnostics = paths::diagnostics(ll::mod::NativeMod::current()->getModDir()) / "skin-diagnostics.json";
    if (diagnose) std::ofstream(diagnostics) << trace.dump(2);
    if (!fullSizeValid) {
        mce::Image reduced(128, 128, 1, mce::ImageFormat::RGBA8Unorm, mce::ImageUsage::SRGB);
        reduced.mAlphaUsage = mce::AlphaUsage::Transparent;
        reduced.resizeImageBytesToFitImageDescription();
        for (int y = 0; y < 128; ++y) for (int x = 0; x < 128; ++x)
            std::memcpy(reduced.mImageBytes.data() + (y * 128 + x) * 4,
                image.mImageBytes.data() + ((y * height / 128) * width + x * width / 128) * 4, 4);

        auto& stored = *nextData.mGeometryData;
        auto const& geometries = std::as_const(stored)["minecraft:geometry"];
        bool reuseGeometry = geometries.isArray() && geometries.size() &&
            geometries[0]["description"]["identifier"].asString("") == geometryName;
        auto trial = std::make_unique<SerializedSkinRef>(
            reducedId, patch.dump(),
            reduced, static_cast<ushort>(128), static_cast<ushort>(128), cape,
            static_cast<ushort>(0), static_cast<ushort>(0), reuseGeometry ? std::move(stored) : readGeometry(), version,
            "", "", true, premium, false, false, false, true);
        trial->setFullId(reducedId);
        trial->setProfileHash(reducedId);
        bool reducedValid = trial->isValid();
        if (diagnose) trace["trial_128_valid"] = reducedValid;
        if (reducedValid) {
            next = std::move(trial);
            reducedTransport.emplace(std::move(reduced));
            if (diagnose) {
                trace["skin_transport_texture_size"] = 128;
                trace["reused_serialized_geometry"] = reuseGeometry;
            }
        }
        if (diagnose) std::ofstream(diagnostics) << trace.dump(2);
        if (!reducedValid) throw std::runtime_error("Game rejected serialized skin; see skin-diagnostics.json");
    }
    auto nextId = *next->mSkinImpl->mObject.mId;
    auto nextName = pack.currentTexture().name;
    if (!active) {
        if (!player.mSkin) throw std::runtime_error("Player skin is not ready");
        original = std::make_unique<SerializedSkinRef>();
        *original = *player.mSkin;
    }
    auto nextBinding = std::make_shared<TextureBindingState>();
    nextBinding->id = nextId;
    nextBinding->diagnostics = paths::diagnostics(ll::mod::NativeMod::current()->getModDir()) / "early-texture-bindings.json";

    auto group = client.getTextureGroup();
    if (!group) throw std::runtime_error("Client texture group is not ready");
    bool reused = false;
    auto uploadStarted = std::chrono::steady_clock::now();
    auto nextUpload = shared->acquire(group, reused);
    auto nextSet = nextUpload->textures();
    phase("upload_ms", uploadStarted);
    nextBinding->textures = nextSet;
    auto handsStarted = std::chrono::steady_clock::now();
    nextBinding->addonHands = NativeAddonHands::publish(geometryName, *next);
    nextBinding->addonHands->setSkinColor(nextSet.color);
    phase("addon_hands_ms", handsStarted);
    if (diagnose) trace["reused_owner_upload"] = reused;
    auto oldActive = active;
    auto oldImage = std::move(renderImage);
    auto oldResources = std::move(resources);
    auto oldUpload = std::move(resident);
    auto oldId = std::move(renderId);
    auto oldName = std::move(renderName);
    auto oldTexture = uploadedTexture;
    auto oldBinding = textureBinding.load(std::memory_order_acquire);
    active = true;
    renderImage = std::move(nextImage);
    renderId = std::move(nextId);
    renderName = std::move(nextName);
    resources = std::move(shared);
    resident = std::move(nextUpload);
    uploadedTexture = std::move(nextSet);
    textureBinding.store(std::move(nextBinding), std::memory_order_release);

    auto const* transportImage = reducedTransport ? &*reducedTransport : renderImage.get();
    auto publishStarted = std::chrono::steady_clock::now();
    try {
        player.updateSkin(*next, static_cast<int>(client.getClientSubId()));
        ClientSkinSystem::applySkinToPlayer(client, player, *next);
        ClientSkinSystem::createOrUpdate(client, player.getAnimationComponent(), *next, transportImage, &cape, false, [] {});
        phase("publish_ms", publishStarted);
    } catch (...) {
        active = oldActive;
        renderImage = std::move(oldImage);
        resident = std::move(oldUpload);
        resources = std::move(oldResources);
        renderId = std::move(oldId);
        renderName = std::move(oldName);
        uploadedTexture = std::move(oldTexture);
        textureBinding.store(std::move(oldBinding), std::memory_order_release);
        try {
            auto previous = oldActive ? applied.get() : original.get();
            if (previous) {
                player.updateSkin(*previous, static_cast<int>(client.getClientSubId()));
                ClientSkinSystem::applySkinToPlayer(client, player, *previous);
            }
            if (!oldActive) reset();
        } catch (...) { reset(); }
        throw;
    }
    activeKey = std::move(key);
    if (oldActive) ClientSkinSystem::remove(client, oldId);
    if (diagnose) {
        if (player.mSkin) trace["player_skin_id"] = player.mSkin->mSkinImpl->mObject.mId;
        trace["skin_initialized"] = ClientSkinSystem::isAnySkinOfNameInitialized(client, *next->mSkinImpl->mObject.mId);
        trace["transport_image_width"] = transportImage->mWidth;
        trace["native_geometry_parse_count"] = parseCount;
        trace["prepared_geometry_parse_ms"] = prepared ? prepared->parseMs : 0.;
        trace["native_geometry_parse_ms"] = std::chrono::duration<double, std::milli>(parseTime).count();
        trace["render_image_width"] = renderImage->mWidth;
        trace["texture_name"] = pack.currentTexture().name;
        trace["texture_set_layers"] = uploadedTexture.color->mTextureSetDescription->mLayerInfo->size();
        trace["material_layout"] = !uploadedTexture.material ? "none" : uploadedTexture.hasSubsurfaceChannel ? "MERS" : "MER";
        trace["pbr_normal_uploaded"] = static_cast<bool>(uploadedTexture.normal);
        trace["pbr_material_uploaded"] = static_cast<bool>(uploadedTexture.material);
        std::ofstream(diagnostics) << trace.dump(2);
    }
    applied = std::move(next);
    refreshBudget.published();
}

bool SkinRuntime::updateRenderTexture(IClientInstance& client, ClientSkinInfoData& skin, SerializedSkinRef const& serialized) {
    if (!active || !renderImage || *serialized.mSkinImpl->mObject.mId != renderId) return false;
    auto group = client.getTextureGroup();
    if (!group) return false;
    bool reuse = false;
    auto current = resources->acquire(group, reuse);
    if (current != resident) {
        auto binding = std::make_shared<TextureBindingState>();
        if (auto previous = textureBinding.load(std::memory_order_acquire)) binding->addonHands = previous->addonHands;
        binding->id = renderId;
        binding->textures = current->textures();
        if (binding->addonHands) binding->addonHands->setSkinColor(binding->textures.color);
        binding->diagnostics = paths::diagnostics(ll::mod::NativeMod::current()->getModDir()) / "early-texture-bindings.json";
        uploadedTexture = binding->textures;
        resident = std::move(current);
        textureBinding.store(std::move(binding), std::memory_order_release);
    }
    auto data = resident->colorHandle();
    auto& target = *skin.mSkinTexture;
    target.mBedrockTextureData = data;
    bindPbrLayers(target, uploadedTexture);
    if (!skinDiagnosticsWanted()) return true;
    std::ofstream(paths::diagnostics(ll::mod::NativeMod::current()->getModDir()) / "texture-status.json") << Json{
        {"width", data->mTextureDescription->mWidth}, {"height", data->mTextureDescription->mHeight},
        {"load_state", static_cast<unsigned char>(data->mTextureLoadState)},
        {"missing", data->mIsMissingTexture != IsMissingTexture::No},
        {"serialized_skin_valid", serialized.isValid()}, {"render_id", renderId}, {"reused_upload", reuse}}.dump(2);
    return true;
}

bool SkinRuntime::refreshIfReplaced(IClientInstance& client, Player& player, std::uint64_t frame) {
    if (!active || !applied || !player.mSkin) return false;
    if (!refreshBudget.allow(frame, *player.mSkin->mSkinImpl->mObject.mId != renderId)) return false;

    if (!player.mSkin->mSkinImpl->mObject.mId->starts_with("ysm.client."))
        *original = *player.mSkin;
    player.updateSkin(*applied, static_cast<int>(client.getClientSubId()));
    ClientSkinSystem::applySkinToPlayer(client, player, *applied);
    return true;
}

void SkinRuntime::restore(IClientInstance& client, Player& player) {
    if (active && original) {
        player.updateSkin(*original, static_cast<int>(client.getClientSubId()));
        ClientSkinSystem::applySkinToPlayer(client, player, *original);
        ClientSkinSystem::remove(client, renderId);
    }
    reset();
}
NativeTextureSet SkinRuntime::publishedTextures() const {
    auto state = textureBinding.load(std::memory_order_acquire);
    return state ? state->textures : NativeTextureSet{};
}
void SkinRuntime::bindResourceTexture(SerializedSkinRef const& skin, std::shared_ptr<ActorResourceDefinition> const& definition) {
    auto binding = textureBinding.load(std::memory_order_acquire);
    if (!binding || *skin.mSkinImpl->mObject.mId != binding->id || !definition) return;
    bool ownGeometry = std::any_of(definition->mGeometryMap->begin(), definition->mGeometryMap->end(), [](auto const& entry) {
        return entry.second.mGeometryInfoPtr && entry.second.mGeometryInfoPtr->mName->getString().starts_with("geometry.ysm_bedrock.");
    });
    auto found = definition->mTextureMap->find("default");
    if (!ownGeometry || found == definition->mTextureMap->end()) return;

    definition->mHideArmor = true;
    auto& target = found->second.mTexturePtrs->mColorTexture->mClientTexture;
    auto before = target ? target->mTextureDescription->mWidth : 0;
    target = binding->textures.color;
    if (!skinDiagnosticsWanted()) return;
    std::ofstream(binding->diagnostics) << Json{
        {"previous_width", before}, {"width", target->mTextureDescription->mWidth},
        {"height", target->mTextureDescription->mHeight}, {"own_geometry", ownGeometry},
        {"enable_attachables", static_cast<bool>(definition->mEnableAttachables)},
        {"hide_armor", static_cast<bool>(definition->mHideArmor)}}.dump(2);
}

void SkinRuntime::reset() {
    textureBinding.store({}, std::memory_order_release);
    active = false;
    applied.reset();
    refreshBudget = {};
    original.reset();
    renderImage.reset();
    uploadedTexture = {};
    resident.reset();
    resources.reset();
    activeKey.clear();
    renderId.clear();
    renderName.clear();
}
}
