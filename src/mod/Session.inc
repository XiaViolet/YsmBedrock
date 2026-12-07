#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

void Mod::frameUpdate(IClientInstance& client) {
    ui.maintainMouse(client);
    ++skinFrame;
    ui.beginFrame();
    relay.frame();
    if (targetRenderingEnabled)
        targetResources.preparePeerArrows(client, paths::diagnostics(self->getModDir()) / "target-render-probe-status.json");
    if (runtime.isActive()) {
        bool inGame = client.getTopScreenName() == "hud_screen" && !ui.isOpen();
        if (client.getTopScreenName() != "hud_screen") input.keys.reset();
        animation.setHostInputs(input.keys.glfwKeys(), inGame, input.modVersions, true);
        animation.setPaused(client.isShowingPauseScreen() && client.isEligibleForPauseFeature());
    }
}

void Mod::resetRoamingConnection() { roaming.resetConnection(); roamingLevel = nullptr; clearShoulderPassengers(); }

RoamingInstallationId Mod::drainRoaming(AnimationRuntime& source, bool retire) {
    auto update = source.takeRoamingChanges(retire);
    if (update.installation) roaming.adopt(update.installation, update.delta);
    return update.installation;
}

void Mod::endModel(IClientInstance& client, Player& player) {
    ++uiGeneration;
    if (targetRenderingEnabled) targetResources.clearOwner(player.getOrCreateUniqueID().rawID);
    stopModelAudio(client);
    animation.suspend(player);
    roaming.modelEnded(drainRoaming(animation));
    animation.detach(player);
}

void Mod::dispatchAnimationEffects(IClientInstance& client, Player& player) {
    std::vector<ParticleCue> particles;
    std::size_t remaining = 4096;
    auto appendParticles = [&](std::vector<ParticleCue> cues) {
        for (auto& cue : cues) {
            if (cue.spawns.size() > remaining) continue;
            remaining -= cue.spawns.size();
            particles.push_back(std::move(cue));
        }
    };
    if (runtime.isActive() && pack) {
        playModelAudio(client, *pack, player.getEntityContext().getWeakRef(), animation.takeSoundCues());
        appendParticles(animation.takeParticleCues());
    }
    auto appendEffects = [&](std::vector<ModelEffects> batches) {
        for (auto& batch : batches) {
            playModelAudio(client, *batch.model, batch.entity, batch.sounds, batch.owner);
            appendParticles(std::move(batch.particles));
        }
    };
    appendEffects(relay.takeEffects(player));
    if (targetRenderingEnabled) appendEffects(targetResources.takeEffects());
    updateModelAudio(client);
    batchCampfireSmoke(particles);
    dispatchModelParticles(client, particles);
    static auto lastParticleReport = std::chrono::steady_clock::time_point{};
    auto now = std::chrono::steady_clock::now();
    if (debugOverlay && now - lastParticleReport > std::chrono::seconds(1)) {
        auto report = particleRenderReport();
        if (report.at("requested").get<std::uint64_t>() > 0)
            reports.write("particle-status.json", report);
        lastParticleReport = now;
    }
}

void Mod::tick(IClientInstance& client) {
    loadprofile::configure(paths::diagnostics(self->getModDir()), debugOverlay);
    loadprofile::pollApplyCycle();
    prepareMenuScreenQuery(client);
    if(settingsSaveAt && std::chrono::steady_clock::now()>=*settingsSaveAt)saveUiSettings();
    setGameLanguage(client.getOptions().getLanguage());
    auto* player = client.getLocalPlayer();
    if (!player) {
        tickWithoutPlayer(client);
        return;
    }
    tickPlayerSwitch(client, player);
    tickModelTick(client, player);
}

void Mod::tickWithoutPlayer(IClientInstance& client) {
    if (lastPlayer) { resetBrowse(); resetModelParticleTransitions(); }
    relay.tick(client, nullptr, nullptr, animation, targetResources, skinFrame.load());
    ui.close(&client); queuedModel.reset();
    stopModelAudio(client, true);
    input.keys.reset();
    if (lastPlayer || pendingModel) invalidateModelLoad();
    if (lastPlayer || roamingLevel) resetRoamingConnection();
    animation.reset(true); runtime.reset(); targetResources.reset(); lastPlayer = nullptr; applyAfter.reset();
    applyWaitStarted = {}; applyWaitFallback = false;
    toggleRequested = false;
    pollModelLoad(client, nullptr);
    return;
}

void Mod::tickPlayerSwitch(IClientInstance& client, Player* player) {
    refreshArkeShader();
    auto* level = &player->getLevel();
    if (player != lastPlayer || roamingLevel != level) {
        ui.close(&client); resetBrowse(); queuedModel.reset(); ++uiGeneration;
        stopModelAudio(client, true);
        input.keys.reset();
        uiRenderContexts = Json::array();
        invalidateModelLoad();
        if (roamingLevel && roamingLevel == level) roaming.modelEnded(drainRoaming(animation, true));
        else { animation.takeRoamingChanges(true); resetRoamingConnection(); }
        animation.reset(true);
        runtime.reset();
        targetResources.reset();
        auto server = ll::service::getMinecraft(false);
        targetResources.attachAuthority(server ? server->getLevel() : nullptr, level);
        lastPlayer = player;
        roamingLevel = level;

        applyWaitStarted = std::chrono::steady_clock::now();
        applyWaitFallback = false;
        skinOverwriteRefreshes = 0;
        applyAfter = applyWaitStarted + std::chrono::seconds(3);

        earlySkinApply = std::filesystem::exists(paths::config(self->getModDir()) / "early-skin-apply.enable");
        loadprofile::markWorldEntry();
        status("waiting_for_player_skin");
    }
    if (applyAfter) {

        auto now = std::chrono::steady_clock::now();
        auto readiness = SkinRuntime::playerSkinReadiness(client, *player);
        bool ready = readiness == "ready";

        bool early = !ready && earlySkinApply && readiness == "skin_initialized";
        if (!ready) loadprofile::setText("world_entry", "skin_blocker", std::string(readiness));
        if (ready || early || now >= *applyAfter) {
            auto waited = std::chrono::duration<double, std::milli>(now - applyWaitStarted).count();
            applyWaitFallback = !ready;
            applyAfter.reset();
            loadprofile::setValue("world_entry", "wait_ms", waited);
            loadprofile::setValue("world_entry", "fallback", applyWaitFallback ? 1. : 0.);
            loadprofile::setValue("world_entry", "early_apply", early ? 1. : 0.);
            loadprofile::setText("world_entry", "screen", client.getTopScreenName());
            self->getLogger().info("Model apply wait: {:.0f} ms (skin_ready={}, fallback={}, early_apply={})",
                waited, ready, applyWaitFallback, early);
            if (!uiSettings.value("disable_self_model", false)) apply(client, *player);
        }
    }
    if (ui.isOpen() && client.getTopScreenName() != "hud_screen") ui.close(&client);
    if (!returnAfterPicker && !ui.isOpen() && (!browseLoading.empty() || browseInfo)) resetBrowse();
    uiCommands(client, *player);
    pollBrowse();
    if (returnAfterPicker && !nextBrowse && !browseJob.valid() && client.getTopScreenName() == "hud_screen") {
        if (!ui.isOpen()) ui.toggle(client, false);
        returnAfterPicker = false;
    }
    if (runtime.isActive()) {
        drainRoaming(animation);
        animation.setPaused(client.isShowingPauseScreen() && client.isEligibleForPauseFeature());
        if (runtime.refreshIfReplaced(client, *player, skinFrame.load())) {
            if (skinOverwriteRefreshes++ < 3)
                self->getLogger().warn("Player skin was replaced after entry; re-applied YSM skin");
            loadprofile::setValue("world_entry", "skin_refresh_count", static_cast<double>(skinOverwriteRefreshes));
        }
        animation.attach(*player);
        if (uiSettings.value("show_hud_avatar", false)) {
            observeShoulderPassengers(*player, targetResources);
        }
    }

    if (client.getTopScreenName() != "hud_screen") input.keys.reset();
}

void Mod::tickModelTick(IClientInstance& client, Player* player) {
    if (toggleRequested.exchange(false)) {
        if (client.getTopScreenName() != "hud_screen") return;
        invalidateModelLoad();
        applyAfter.reset();
        self->getLogger().info("Model visibility changed from menu");
        if (runtime.isActive()) { endModel(client, *player); runtime.restore(client, *player); uiSettings["disable_self_model"] = true; status("restored"); }
        else { uiSettings["disable_self_model"] = false; apply(client, *player); }
        saveUiSettings();
    }
    pollModelLoad(client, player);
    if (queuedModel && !modelJob && client.getTopScreenName() == "hud_screen") { auto target = std::move(*queuedModel); queuedModel.reset(); requestModelLoad(client, std::move(target.source), target.wear, std::move(target.texture)); }
    if (targetRenderingEnabled) {
        if (library) targetResources.resolveSavedModels(*library);
        targetResources.collectRetired();
    }
    if (targetRenderingEnabled && runtime.isActive() && pack) {
        targetResources.updateOwner(player->getOrCreateUniqueID().rawID, pack, animation.roamingSnapshot());
        animation.trackSeats(targetStorage);
        targetResources.observeMount(*player);
    }
    static auto lastAssignmentReport = std::chrono::steady_clock::time_point{};
    if (auto now = std::chrono::steady_clock::now(); debugOverlay && now - lastAssignmentReport > std::chrono::seconds(1)) {
        reports.write("target-assignments-status.json", targetResources.assignmentReport(targetRenderingEnabled));
        lastAssignmentReport = now;
    }
    if (runtime.isActive() && !ui.isOpen() && client.getTopScreenName() == "hud_screen") {
        if (auto input=ClientMoveInputHandler::getMoveInput(client)) {
            auto const& flags=*input->mInputState->mFlagValues;
            animation.updateExtraMovement(uiSettings.value("movement_lock",false),input->mMove->x,input->mMove->y,
                flags.test(static_cast<int>(MoveInputState::Flag::JumpInputCurrentlyDown)) ||
                    flags.test(static_cast<int>(MoveInputState::Flag::JumpDown)),
                flags.test(static_cast<int>(MoveInputState::Flag::SneakInputCurrentlyDown)) ||
                    input->mFlagValues->test(static_cast<int>(MoveInputComponent::Flag::Sneaking)));
        }
    }
    relay.tick(client, player, runtime.isActive() && pack ? &*pack : nullptr, animation, targetResources, skinFrame.load());
    if (targetRenderingEnabled) relay.updateEntityOwners(targetResources, *player);
    if (runtime.isActive() && library && !relay.canSelect(library->source())) {
        endModel(client, *player);
        runtime.restore(client, *player);
        uiMessage = gameText("服务器模型已离线", "Server model is offline");
    }
    dispatchAnimationEffects(client, *player);
    refreshUi(client);
}

}
