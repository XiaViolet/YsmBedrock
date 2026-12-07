#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

LL_TYPE_INSTANCE_HOOK(InitialWeatherHook, ll::memory::HookPriority::Normal, LegacyClientNetworkHandler,
    static_cast<void (LegacyClientNetworkHandler::*)(NetworkIdentifier const&, StartGamePacket const&)>(&LegacyClientNetworkHandler::$handle),
    void, NetworkIdentifier const& source, StartGamePacket const& packet) {
    origin(source, packet);
    initializeNativeWeather(mClient.getLevel(), packet.mSettings->mRainLevel, packet.mSettings->mLightningLevel);
}
LL_TYPE_INSTANCE_HOOK(WeatherEventHook, ll::memory::HookPriority::Normal, ClientNetworkHandler,
    static_cast<void (ClientNetworkHandler::*)(NetworkIdentifier const&, LevelEventPacket const&)>(&ClientNetworkHandler::$handle),
    void, NetworkIdentifier const& source, LevelEventPacket const& packet) {
    origin(source, packet);
    receiveNativeWeather(mClient.getLevel(), packet.mEventId, packet.mData);
}

static uintptr_t menuScreenQueryAddress = 0;
static bool menuQueryAttempted = false;
static bool menuQueryInstalled = false;
LL_TYPE_INSTANCE_HOOK(MenuWorldInputHook, ll::memory::HookPriority::Normal, IClientInstance,
    menuScreenQueryAddress, bool) {
    return !Mod::getInstance().ownsMenuPointer(*this) && origin();
}
void prepareMenuScreenQuery(IClientInstance& client) {
    if (menuQueryAttempted) return;
    menuQueryAttempted = true;

    if (auto slot = ll::memory::getVtableIndex(&IClientInstance::isInWorldAndNotShowingAnyMenuScreens)) {
        menuScreenQueryAddress = (*reinterpret_cast<uintptr_t const* const*>(&client))[*slot];
        menuQueryInstalled = menuScreenQueryAddress && MenuWorldInputHook::hook() == 0;
    }
    if (!menuQueryInstalled)
        ll::mod::NativeMod::current()->getLogger().warn("Menu screen query unavailable; using game mouse capture fallback");
}
LL_TYPE_INSTANCE_HOOK(MenuMouseCaptureHook, ll::memory::HookPriority::Normal, ClientInstance,
    &ClientInstance::$grabMouse, void) {
    if (Mod::getInstance().suppressMenuMouseCapture(*this)) return;
    origin();
}

LL_TYPE_INSTANCE_HOOK(UiContextCreateHook, ll::memory::HookPriority::Normal, MinecraftUIRenderContext,
    &MinecraftUIRenderContext::$ctor, void*, IClientInstance& client, ScreenContext& screen, UIScene const& scene) {
    auto* result = origin(client, screen, scene);
    UiRenderContextTracker::enter(this);
    return result;
}
LL_TYPE_INSTANCE_HOOK(UiContextDestroyHook, ll::memory::HookPriority::Normal, MinecraftUIRenderContext,
    &MinecraftUIRenderContext::$dtor, void) {
    UiRenderContextTracker::leave(this);
    origin();
}

using MiscHooks = ll::memory::HookRegistrar<InitialWeatherHook, WeatherEventHook, UiContextCreateHook,
    UiContextDestroyHook, MenuMouseCaptureHook>;
static std::unique_ptr<MiscHooks> miscHooks;
void installMiscHooks() { miscHooks = std::make_unique<MiscHooks>(); }
void removeMiscHooks() { miscHooks.reset(); }
void removeMenuQueryHook() {
    if (menuQueryInstalled) MenuWorldInputHook::unhook();
    menuQueryInstalled = menuQueryAttempted = false;
}

}
