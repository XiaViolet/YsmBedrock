#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

void Mod::cycleTexture(IClientInstance& client, Player& player, std::string const& selected) {
    if (!pack || pack->textures.empty()) return;
    auto previous = pack->selectedTexture;
    if (selected.empty()) pack->selectedTexture = (previous + 1) % pack->textures.size();
    else if (!pack->selectTexture(selected)) throw std::runtime_error("Unknown UI texture");
    try {
        if (runtime.isActive()) {
            {
                ScopedSkinPublish publish(skinPublishDepth);
                runtime.apply(client, player, *pack, {}, animation.skinGeometry());
            }
            animation.setRenderTexture(runtime.renderTexture(), runtime.textureName());
            animation.attach(player);
        }
    } catch (std::exception const& error) {
        pack->selectedTexture = previous;
        if (runtime.isActive()) {
            animation.setRenderTexture(runtime.renderTexture(), runtime.textureName());
            animation.attach(player);
        }
        else endModel(client, player);
        self->getLogger().error("Cannot switch texture: {}", error.what());

        self->getLogger().warn("{}", gameText("纹理切换失败，保留原纹理", "Texture change failed. Previous texture retained."));
        return;
    }
    auto const& name = pack->currentTexture().name;
    reports.write("inspection.json", pack->summary());
    try {
        if (library) { library->rememberTexture(*pack); library->save(); }
    } catch (std::exception const& error) {
        self->getLogger().error("Texture applied but selection could not be saved: {}", error.what());
        self->getLogger().warn("{}", gameText("纹理已切换，但选择保存失败", "Texture changed, but the selection could not be saved"));
    }
    self->getLogger().info("Selected texture: {}", name);
}

void Mod::apply(IClientInstance& client, Player& player) {
    if (library && !relay.canSelect(library->source())) return;
    if (!pack) return;

    loadprofile::beginApplyCycle();
    [[maybe_unused]] auto applyTotal = loadprofile::Scope("apply", "total_ms");
    try {
        AnimationRuntime::Prepared next;
        if (startupAnimation) next = std::exchange(startupAnimation, {});
        else {
            [[maybe_unused]] auto prepareScope = loadprofile::Scope("apply", "animation_prepare_ms");
            next = AnimationRuntime::prepare(*pack, animationDiagnostics());
        }
        publishModel(client, player, pack, std::move(next));
        self->getLogger().info("Applied YSM geometry and texture to local player");
        status("skin_submitted");
    } catch (std::exception const& error) {
        self->getLogger().error("Cannot apply model: {}", error.what());
        status(std::string("failed: ") + error.what());
    }
}

void Mod::invalidateModelLoad() {
    ++selectionEpoch;
    if (modelJob) modelJob->cancellation.request_stop();
    pendingModel.reset();
    queuedModel.reset();
}

void Mod::requestModelLoad([[maybe_unused]] IClientInstance& client, std::string target, bool wear, std::string texture) {
    if (!library) return;
    if (modelJob || pendingModel) {
        if (!target.empty()) { invalidateModelLoad(); queuedModel = LoadRequest{std::move(target), wear, std::move(texture)}; }
        return;
    }
    std::stop_source cancellation;
    ++selectionEpoch;
    auto token = cancellation.get_token();
    auto snapshot = *library;
    snapshot.shared(relay.modelChoices());
    auto diagnostics = animationDiagnostics();
    try {
        auto completed = std::make_shared<std::atomic<unsigned>>(0);
        auto task = std::async(std::launch::async, [completed, snapshot = std::move(snapshot), token, diagnostics, wear, texture = std::move(texture), target = std::move(target)]() mutable {
            PreparedSelection result;
            result.wear = wear;
            auto validate = [&](ModelPack const& model) {
                completed->store(1, std::memory_order_relaxed);
                result.animations = AnimationRuntime::prepare(model, diagnostics);
                completed->store(2, std::memory_order_relaxed);
                [[maybe_unused]] auto previewScope = loadprofile::Scope("preview", "build_ms");
                result.preview = std::make_shared<ModelPreview>(model, AnimationRuntime::preparedBodySampler(result.animations));
            };
            result.choice = !target.empty() ? snapshot.select(target, validate, token, texture)
                : snapshot.source().empty() ? snapshot.initial(validate, token) : snapshot.next(validate, token);
            if (result.choice.pack) {
                if (token.stop_requested()) { result.choice.cancelled = true; return result; }
                completed->store(3, std::memory_order_relaxed);
                result.skin = SkinRuntime::prepare(*result.choice.pack, {}, AnimationRuntime::preparedSkinGeometry(result.animations));
                for (auto const& message : AnimationRuntime::preparedDiagnostics(result.animations)) result.choice.diagnostics.push_back(message);
                snapshot.accept(result.choice);
                result.library = std::move(snapshot);
            } else { result.animations.reset(); }
            return result;
        });
        modelJob.emplace(ModelJob{std::move(task), std::move(completed), std::move(cancellation), selectionEpoch});
    } catch (std::exception const& error) {
        self->getLogger().error("Cannot start model preparation: {}", error.what());
        self->getLogger().warn("{}", gameText("模型读取未能开始", "Could not start loading model"));
    }
}

void Mod::pollModelLoad(IClientInstance& client, Player* player) {
    if (modelJob && modelJob->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto epoch = modelJob->epoch;
        try {
            auto candidate = modelJob->future.get();
            modelJob.reset();
            if (epoch == selectionEpoch && player && player == lastPlayer && !candidate.choice.cancelled) {
                if (candidate.choice.pack) pendingModel = std::move(candidate);
                else {
                    for (auto const& message : candidate.choice.diagnostics) self->getLogger().warn("{}", message);
                    library->observe(candidate.choice);
                    uiMessage = gameText("模型读取失败，保留当前模型", "Model load failed. Current model retained.");
                    reports.write("model-library.json", library->report());
                }
            }
        } catch (std::exception const& error) {
            modelJob.reset();
            self->getLogger().error("Model preparation failed: {}", error.what());
            self->getLogger().warn("{}", gameText("模型读取失败，保留当前选择", "Model load failed. Current selection retained."));
        }
    }
    if (!pendingModel || !player || player != lastPlayer || client.getTopScreenName() != "hud_screen") return;
    auto candidate = std::move(*pendingModel);
    pendingModel.reset();
    if (!relay.canSelect(candidate.choice.source)) { uiMessage = gameText("服务器模型已离线", "Server model is offline"); return; }
    std::shared_ptr<ModelPack> nextPack;
    try {
        nextPack = std::make_shared<ModelPack>(std::move(*candidate.choice.pack));
        publishModel(client, *player, nextPack, std::move(candidate.animations), candidate.wear, std::move(candidate.skin));
    } catch (std::exception const& error) {
        self->getLogger().error("Cannot publish prepared model: {}", error.what());
        self->getLogger().warn("{}", gameText("模型启用失败，保留原选择", "Could not enable model. Previous selection retained."));
        return;
    }
    library = std::move(candidate.library);
    pack = std::move(nextPack);
    uiPreview = std::move(candidate.preview); resetBrowse(); uiMessage.clear();
    if (candidate.wear && uiSettings.value("disable_self_model", false)) {
        uiSettings["disable_self_model"] = false;
        saveUiSettings();
    }
    startupAnimation.reset();
    applyAfter.reset();
    for (auto const& message : candidate.choice.diagnostics) self->getLogger().warn("{}", message);
    try {
        reports.write("inspection.json", pack->summary());
        reports.write("model-library.json", library->report());
        status("model_selected");
    } catch (std::exception const& error) {
        self->getLogger().warn("Model applied but diagnostics could not be recorded: {}", error.what());
    }
    try { library->save(); }
    catch (std::exception const& error) {
        self->getLogger().error("Model applied but selection could not be saved: {}", error.what());
        self->getLogger().warn("{}", gameText("模型已切换，但选择保存失败", "Model changed, but the selection could not be saved"));
    }
}

void Mod::publishModel(IClientInstance& client, Player& player, std::shared_ptr<ModelPack> const& source, AnimationRuntime::Prepared prepared, bool wear, SkinRuntime::Prepared skin) {
    [[maybe_unused]] auto publishTotal = loadprofile::Scope("apply", "publish_total_ms");
    auto const& incoming = *source;
    AnimationRuntime previous;
    bool wasActive = runtime.isActive(), publishedSkin = false, swapped = false;
    {
        [[maybe_unused]] auto scope = loadprofile::Scope("apply", "suspend_ms");
        animation.suspend(player);
    }
    try {
        drainRoaming(animation);
        auto info = AnimationRuntime::roamingPreparation(prepared);

        auto restore = roaming.prepare(incoming.localContentKey, std::move(info.installation), std::move(info.fields), true);
        AnimationRuntime::restoreRoaming(prepared, restore.values());
        {
            [[maybe_unused]] auto scope = loadprofile::Scope("apply", "animation_start_ms");
            previous.start(std::move(prepared));
        }
        {
            [[maybe_unused]] auto scope = loadprofile::Scope("apply", "swap_attach_ms");
            animation.swap(previous);
            swapped = true;
            animation.setHostInputs(input.keys.glfwKeys(), client.getTopScreenName() == "hud_screen", input.modVersions);
        }
        {
            [[maybe_unused]] auto scope = loadprofile::Scope("apply", "skin_apply_ms");
            ScopedSkinPublish publish(skinPublishDepth);
            runtime.apply(client, player, incoming, {}, animation.skinGeometry(), {}, std::move(skin));
        }
        publishedSkin = true;
        {
            [[maybe_unused]] auto scope = loadprofile::Scope("apply", "render_texture_ms");
            animation.setRenderTexture(runtime.renderTexture(), runtime.textureName());
            animation.attach(player);
        }
        roaming.activate(std::move(restore));
        if (targetRenderingEnabled) {
            [[maybe_unused]] auto scope = loadprofile::Scope("apply", "targets_ms");
            targetResources.updateOwner(player.getOrCreateUniqueID().rawID, source, animation.roamingSnapshot());
            targetResources.observeMount(player);
        }
        stopModelAudio(client);
        if (!wear && uiSettings.value("disable_self_model", false)) { endModel(client, player); runtime.restore(client, player); }
        ++uiGeneration;
    } catch (...) {
        if (publishedSkin) {
            try {
                ScopedSkinPublish publish(skinPublishDepth);
                if (wasActive && pack) runtime.apply(client, player, *pack, {}, previous.skinGeometry());
                else runtime.restore(client, player);
            } catch (...) { runtime.reset(); }
        }
        if (swapped) {
            animation.detach(player);
            animation.swap(previous);
        }
        if (runtime.isActive()) {
            animation.setRenderTexture(runtime.renderTexture(), runtime.textureName());
            animation.attach(player);
        } else { roaming.modelEnded(drainRoaming(animation, true)); animation.reset(); }
        throw;
    }
}

}
