#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

LL_STATIC_HOOK(ClientSkinTickHook, ll::memory::HookPriority::Normal, &ClientSkinSystem::tick, void, IClientInstance& client) {
    origin(client);
    Mod::getInstance().tick(client);
}
LL_STATIC_HOOK(ClientSkinFrameHook, ll::memory::HookPriority::Normal, &ClientSkinSystem::frameUpdate, void,
    FrameUpdateContext& context, IClientInstance& client) {
    Mod::getInstance().frameUpdate(client);
    origin(context, client);
}
LL_STATIC_HOOK(SkinGeometryHook, ll::memory::HookPriority::Normal, &ClientSkinSystem::_updateClientSkin, void,
    IClientInstance& client, Bedrock::NotNullNonOwnerPtr<ResourceLoadManager> resources,
    ClientSkin& clientSkin, SerializedSkinRef const& skin, mce::Image const* image,
    mce::Image const* cape, bool async, std::function<void()> finished) {
    bool ours = skin.mSkinImpl->mObject.mId->starts_with("ysm.client.");
    origin(client, resources, clientSkin, skin, image, cape, ours ? false : async, std::move(finished));
    if (ours) {
        Mod::getInstance().geometryStatus(clientSkin, skin);
    }
}
LL_TYPE_INSTANCE_HOOK(SkinTextureHook, ll::memory::HookPriority::Normal, ClientSkinInfoData,
    &ClientSkinInfoData::$updateSkin, void, SerializedSkinRef const& skin, mce::Image const* image, mce::Image const* cape) {
    origin(skin, image, cape);
    Mod::getInstance().updateRenderTexture(*this, skin);
}
LL_STATIC_HOOK(EarlyResourceTextureHook, ll::memory::HookPriority::Normal,
    &ClientSkinSystem::_setupPersonaLodTextureAndGeometry, bool, ClientSkin const& clientSkin,
    SerializedSkinRef const& skin, std::shared_ptr<ActorResourceDefinition> const& definition,
    Bedrock::NotNullNonOwnerPtr<ActorResourceDefinitionGroup> const& definitions) {
    auto result = origin(clientSkin, skin, definition, definitions);
    Mod::getInstance().bindResourceTexture(skin, definition);
    return result;
}
LL_TYPE_INSTANCE_HOOK(PrepareGeometryHook, ll::memory::HookPriority::Normal, RenderController,
    &RenderController::getGeometry, std::shared_ptr<DataDrivenGeometry>, RenderParams& params) {
    auto geometry = origin(params);
    if (geometry) Mod::getInstance().prepareGeometry(*this, geometry, params);
    return geometry;
}
LL_TYPE_INSTANCE_HOOK(PlayerGeometryAliasHook, ll::memory::HookPriority::Normal, ActorResourceDefinition,
    &ActorResourceDefinition::getGeometry, GeometryPtr const, std::string_view name, bool fallback) {
    try { NativeAddonHands::resolve(*this, name); }
    catch (std::exception const& e) { ll::mod::NativeMod::current()->getLogger().debug("Add-on arm mapping: {}", e.what()); }
    return origin(name, fallback);
}

using SkinHooks = ll::memory::HookRegistrar<ClientSkinTickHook, ClientSkinFrameHook, SkinGeometryHook,
    SkinTextureHook, EarlyResourceTextureHook, PrepareGeometryHook, PlayerGeometryAliasHook>;
static std::unique_ptr<SkinHooks> skinHooks;
void installSkinHooks() { skinHooks = std::make_unique<SkinHooks>(); }
void removeSkinHooks() { skinHooks.reset(); }

}
