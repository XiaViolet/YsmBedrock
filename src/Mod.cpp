#include "mod/ModCore.h"
#include "mod/ModelWarnings.h"
#include "ui/UiImeInput.h"
#include "ui/rewrite/ScreenKit.h"

namespace ysm {

namespace {

void installHooks() {
    installGunArmHooks();
    installSkinHooks();
    installHandHooks();
    installRenderHooks();
    installMiscHooks();
#ifdef YSM_COMPARE_EQUIPMENT
    installEquipmentEvaluation();
#endif
    installEquipmentSetupHooks();
    installTargetHooks();
}

void removeHooks() {
    removeGunArmHooks();
#ifdef YSM_COMPARE_EQUIPMENT
    removeEquipmentEvaluation();
#endif
    removeMenuQueryHook();
    removeEquipmentSetupHooks();
    removeTargetHooks();
    removeSurfaceHooks();
    removeMiscHooks();
    removeRenderHooks();
    removeHandHooks();
    removeSkinHooks();
    setSurfaceRouteSupport(false);
}
}

bool Mod::load() {
    self = ll::mod::NativeMod::current().get();
    reports.attach(self->getModDir());
    modelwarnings::sink.store(&modelwarnings::reportLoad, std::memory_order_release);

    paths::migrate(self->getModDir());
    relay.configure(self->getModDir());
    debugOverlay = std::filesystem::exists(paths::config(self->getModDir()) / "diagnostics.enable");
    ui.diagnostics(self->getModDir(),debugOverlay);
    targetRenderingEnabled = std::filesystem::exists(paths::config(self->getModDir()) / "target-render-probe.enable");
    self->getLogger().setFlushLevel(ll::io::LogLevel::Info);
    ui::rewrite::setUiAssetRoot(self->getModDir());
    uiIcons = loadUiImage("assets/ui/icon.png");
    uiDefaultCard = loadUiImage("assets/ui/default_pack_icon.png");
    uiSettings = settings::load(self->getModDir(), std::move(uiSettings));
    if (!std::filesystem::exists(settings::file(self->getModDir())))
        self->getLogger().info("ui-settings.json 不存在，使用默认设置");
    applyInputSettings();
    relay.setVisibility(uiSettings.value("disable_other_models", false), uiSettings.at("hidden_players"));
    targetResources.presentation(!uiSettings.value("disable_vehicle_model", false), !uiSettings.value("disable_projectile_model", false));
    try {
        auto directory = self->getModDir() / "models";
        std::filesystem::create_directories(directory);
        library.emplace(directory, paths::config(self->getModDir()) / "selection.json");
        auto choice = library->initial([&](ModelPack const& model) {
            startupAnimation = AnimationRuntime::prepare(model, animationDiagnostics());
        });
        for (auto const& message : choice.diagnostics) self->getLogger().warn("{}", message);
        if (!choice.pack) {
            library->observe(choice);
            startupAnimation.reset();
            reports.write("model-library.json", library->report());
            return true;
        }
        for (auto const& message : AnimationRuntime::preparedDiagnostics(startupAnimation)) choice.diagnostics.push_back(message);
        library->accept(choice);
        pack = std::make_shared<ModelPack>(std::move(*choice.pack));
        uiPreview = std::make_shared<ModelPreview>(*pack, AnimationRuntime::preparedBodySampler(startupAnimation));
        reports.write("model-library.json", library->report());
        reports.write("inspection.json", pack->summary());
        self->getLogger().info("Loaded source package: {} bones, {} cubes, {} animation clips", pack->boneCount, pack->cubeCount, pack->animationCount);
    } catch (std::exception const& error) {
        self->getLogger().error("Model load failed: {}", error.what());
        return false;
    }

    setBackgroundParsingAllowed(true);
    return true;
}

bool Mod::enable() {
    modelwarnings::sink.store(&modelwarnings::reportLoad, std::memory_order_release);
    input.keys.reset();
    input.modVersions.clear();
    for (auto& mod : ll::mod::ModManagerRegistry::getInstance().mods()) {
        auto const& version = mod.getManifest().version;
        if (version) input.modVersions[mod.getName()] = version->to_string();
    }

    if (auto const& version = self->getManifest().version) input.modVersions["ysm"] = version->to_string();
    clearNativeWeather();
    installHooks();
    startPbrDrawProbe(self->getModDir(), runtime);
    auto& bus = ll::event::EventBus::getInstance();
    weatherListeners.push_back(bus.emplaceListener<ll::event::ServerLevelTickEvent>([this](auto& event) {
        targetResources.serverTick(event.level());
        relay.serverTick(event.level());
    }));
    weatherListeners.push_back(bus.emplaceListener<ll::event::ClientStartJoinLevelEvent>([this](auto&) { clearNativeWeather(); resetRoamingConnection(); relay.boundary(); }));
    weatherListeners.push_back(bus.emplaceListener<ll::event::ClientExitLevelEvent>([this](auto&) { clearNativeWeather(); resetRoamingConnection(); relay.boundary(); }));
    weatherListeners.push_back(bus.emplaceListener<ll::event::ClientCancelJoinLevelEvent>([this](auto&) { clearNativeWeather(); resetRoamingConnection(); relay.boundary(); }));
    keyListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::KeyInputEvent>([this](auto& event) {
        auto action = input.keys.feed(event.keyCode(), event.isDown());
        auto client = ll::service::getClientInstance();
        if (client) {
            if (ui.isOpen()) {

                if (event.isDown() && ui::ImeTextCapture::instance().route(event.keyCode()) ==
                    ui::ime::KeyRoute::Ime) {
                    event.cancel();
                    return;
                }

                if (action == KeyAction::ModelMenu && !ui.capturingKey()) { ui.toggle(*client, false); event.cancel(); return; }
                if (ui.key(*client, event.keyCode(), event.isDown(), (input.keys.modifiers() & 2u) != 0)) {
                    if (!ui.isOpen()) input.keys.reset();
                    event.cancel();
                    return;
                }
            }
            if (action != KeyAction::None && client->getLocalPlayer() && client->getTopScreenName() == "hud_screen") {
                ui.toggle(*client, action == KeyAction::Roulette);
                event.cancel();
            }
        }
    });
    mouseListener = bus.emplaceListener<ll::event::MouseInputEvent>([this](auto& event) {
        if (auto client = ll::service::getClientInstance())
            if (ui.mouse(*client, event.actionButtonId(), event.buttonData(), event.x(), event.y(), event.dx(), event.dy())) event.cancel();
    });
    uiListener = bus.emplaceListener<ll::event::AfterUIRenderEvent>([this](auto& event) {
        try { ui.render(event.uiRenderContext(), animation); }
        catch (std::exception const& error) { self->getLogger().error("UI drawing failed: {}", error.what()); if (auto client = ll::service::getClientInstance()) ui.close(&*client); }
    });
    self->getLogger().info("YsmBedrock enabled; {} model menu, {} animation roulette",
        input.keys.chord(KeyAction::ModelMenu).label(), input.keys.chord(KeyAction::Roulette).label());
    status("enabled");
    return true;
}

bool Mod::disable() {
    modelwarnings::sink.store(nullptr, std::memory_order_release);
    if(settingsSaveAt)saveUiSettings();
    if (auto client = ll::service::getClientInstance()) ui.close(&*client);
    NativeMenuTouch::shutdown();
    if (mouseListener) ll::event::EventBus::getInstance().removeListener(mouseListener);
    if (uiListener) ll::event::EventBus::getInstance().removeListener(uiListener);
    mouseListener.reset(); uiListener.reset(); queuedModel.reset();
    if (keyListener) ll::event::EventBus::getInstance().removeListener(keyListener);
    keyListener.reset();
    for (auto const& listener : weatherListeners) ll::event::EventBus::getInstance().removeListener(listener);
    weatherListeners.clear();
    input.keys.reset();
    invalidateModelLoad();

    if (modelJob) { modelJob->future.wait(); modelJob.reset(); }
    resetBrowse();
    if (browseJob.valid()) { browseJob.wait(); browseJob = {}; }
    ui.retireLibraryPreview();
    if (cardRead) { cardRead->future.wait(); cardRead.reset(); }
    if (auto client = ll::service::getClientInstance()) relay.stop(&*client);
    else relay.stop(nullptr);
    if (auto client = ll::service::getClientInstance()) {
        stopModelAudio(*client, true);
        if (auto* player = client->getLocalPlayer(); player && player == lastPlayer) {
            animation.detach(*player);
            runtime.restore(*client, *player);
        }
    }
    runtime.reset();
    animation.reset();
    targetResources.reset();
    lastPlayer = nullptr;
    applyAfter.reset();
    toggleRequested = false;
    stopPbrDrawProbe();
    removeHooks();
    clearNativeWeather();
    resetRoamingConnection();
    return true;
}

}

#include "mod/Session.inc"
#include "mod/Audio.inc"
#include "mod/Input.inc"
#include "mod/Diag.inc"
#include "mod/UiShell.inc"
#include "mod/ModelCatalog.inc"
#include "mod/ModelLoad.inc"
#include "mod/RenderBridge.inc"
#include "mod/TargetRender.inc"
#include "mod/HooksSkin.inc"
#include "mod/HooksHand.inc"
#include "mod/HooksRender.inc"
#include "mod/HooksMisc.inc"
#include "mod/HooksTarget.inc"

LL_REGISTER_MOD(ysm::Mod, ysm::Mod::getInstance());
