#include "mod/ModCore.h"
#include "mod/RenderSupport.h"
#include "ui/UiTextPrewarm.h"

namespace ysm {

bool Mod::usesArkeShader() const { return arkeShaderEnabled.load(std::memory_order_relaxed); }

std::shared_ptr<TextureImage const> Mod::loadUiImage(std::string const& relative) const {
    try {
        auto path = self->getModDir() / relative;
        if (!std::filesystem::exists(path)) return nullptr;
        auto size = std::filesystem::file_size(path);
        if (size == 0 || size > 4u * 1024 * 1024) return nullptr;
        std::ifstream stream(path, std::ios::binary);
        std::vector<unsigned char> bytes(size);
        stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
        if (!stream) return nullptr;
        return std::make_shared<TextureImage const>(decodeTexture(relative, std::move(bytes), 16u << 20));
    } catch (std::exception const&) { return nullptr; }
}

void Mod::saveUiSettings() {
    settingsSaveAt.reset();

    if (settings::save(self->getModDir(), uiSettings)) return;
    self->getLogger().warn("UI settings save failed");
    uiMessage = gameText("设置保存失败，请检查日志", "Could not save settings. Check the log.");
}

void Mod::refreshUi(IClientInstance& client) {
    updateCatalogCards();

    debugOverlay = settings::debugOverlayEnabled(self->getModDir(), uiSettings);
    bool enabled = runtime.isActive();
    auto locale = modelLocale(client.getOptions().getLanguage());
    auto progress = relay.loadingProgress();
    if (progress.phase == ModelLoadProgress::Idle)
        progress = ModelLoadProgress::local(pendingModel.has_value(),
            modelJob ? std::optional{modelJob->completed->load(std::memory_order_relaxed)} : std::nullopt,
            queuedModel.has_value() || !browseLoading.empty());
    auto session = ui.updateHud(enabled, enabled && debugOverlay, uiSettings, uiPreview, pack ? pack->selectedTexture : 0, progress, locale);
    if (!session) return;
    UiSnapshot snapshot; snapshot.generation = uiGeneration; snapshot.settings = uiSettings;
    snapshot.locale = std::move(locale);
    snapshot.enabled = enabled; snapshot.loading = modelJob.has_value() || pendingModel.has_value() || queuedModel.has_value(); snapshot.message = uiMessage;
    snapshot.browsing = browseInfo; snapshot.browseLoading = browseLoading;

    snapshot.uiIcons = uiIcons;
    snapshot.uiDefaultCard = uiDefaultCard;
    snapshot.debugOverlay = snapshot.enabled && debugOverlay;
    auto gunSupport = tacz::support();
    snapshot.tacz = gunSupport != tacz::Support::Missing;
    snapshot.taczState = gunSupport == tacz::Support::StateV1;
    snapshot.players = relay.playerRows(lastPlayer);
    snapshot.room = relay.roomInfo();
    if (library) {
        auto folder = std::filesystem::absolute(library->root()).u8string();
        snapshot.modelsFolder.assign(folder.begin(), folder.end());
        snapshot.source = library->source();
        for (auto const& row : library->catalogRows())
            if (row.value("kind", "") != "server") snapshot.catalog.push_back(row);
        for (auto const& row : relay.catalogRows()) snapshot.catalog.push_back(row);
    }
    if (pack) {
        snapshot.descriptor = pack->descriptor;
        snapshot.authorAvatars = pack->authorAvatars;
        snapshot.renderer = uiPreview;
        snapshot.language = modelLanguage(pack->languages, snapshot.locale);
        snapshot.texture = pack->currentTexture().name;
        for (auto const& texture : pack->textures) snapshot.textures.push_back(texture.name);
        for (auto const& [group, document] : pack->animations.items()) if (group != "fp_arm")
            for (auto const& [name, clip] : document.at("animations").items()) snapshot.clips.push_back(name);
        if (ui.showsForms()) snapshot.values = animation.modelUiValues();
    }
    uiTextPrewarm::observe(snapshot, ui.isOpen(), client, paths::config(self->getModDir()));
    ui.updateMenu(client, *session, std::move(snapshot), browseRenderer);
}

void Mod::uiCommands(IClientInstance& client, Player& player) {
    for (auto const& c : ui.takeCommands()) {
        if (c.generation != uiGeneration) continue;
        try {
            if (uiCommandBrowse(c)) continue;
            if (uiCommandRoom(c)) continue;
            if (uiCommandLibrary(client, c)) continue;
            if (uiCommandModel(client, player, c)) continue;
            if (uiCommandVisibility(c)) continue;
            uiCommandSettings(client, player, c);
        } catch (std::exception const& error) { uiMessage = gameText("操作失败，当前模型已保留", "Action failed. Current model retained."); self->getLogger().warn("UI action failed: {}", error.what()); }
    }
}

bool Mod::uiCommandBrowse(UiCommand const& c) {
    if (c.kind == "browse") {
        if(c.key.starts_with("server:")){
            relay.roomCommand("select:"+c.key.substr(7));
            if(!relay.modelChoices().contains(c.key)){uiMessage=gameText("正在优先下载此模型，完成后可预览", "Downloading this model first. Preview will be available when ready.");return true;}
        }
        requestBrowse(BrowseKind::Catalog, c.key);
    }
    return false;
}

bool Mod::uiCommandRoom(UiCommand const& c) {
    if(c.kind=="room") {
        if(c.key=="folder" || c.key=="settings"){
            auto path = c.key == "folder" ? self->getModDir() / "room-share"
                                         : paths::config(self->getModDir()) / "room-sync.json";
            auto result=ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            if(reinterpret_cast<std::intptr_t>(result)<=32)uiMessage=gameText("无法打开房间文件", "Could not open room file");
        } else relay.roomCommand(c.key);
    }
    return false;
}

bool Mod::uiCommandLibrary(IClientInstance& client, UiCommand const& c) {
    if (c.kind == "open_models_folder") {
        if (!library) { uiMessage = gameText("模型库尚未就绪", "Model library is not ready"); return true; }
        auto folder = std::filesystem::absolute(library->root());
        std::filesystem::create_directories(folder);
        auto result = ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        uiMessage = reinterpret_cast<std::intptr_t>(result) <= 32 ? gameText("无法打开模型文件夹", "Could not open model folder") : "";
    }
    else if (c.kind == "import_file" || c.kind == "import_folder") {
        returnAfterPicker = true;
        requestBrowse(c.kind == "import_file" ? BrowseKind::ImportFile : BrowseKind::ImportFolder);
    }
    else if (c.kind == "wear" && browseInfo && c.key == browseInfo->source && browseLoading.empty()) {
        uiMessage.clear(); requestModelLoad(client, c.key, true, c.texture);
    }
    else if (c.kind == "reload") {
        if (library) requestBrowse(BrowseKind::Catalog, browseInfo ? browseInfo->source : library->source());
    }
    return false;
}

bool Mod::uiCommandModel(IClientInstance& client, Player& player, UiCommand const& c) {
    if (c.kind == "toggle") toggleRequested = true;
    else if (c.kind == "texture") {
     invalidateModelLoad(); cycleTexture(client, player, c.key);
    }
    else if (c.kind == "extra") {
        if (!runtime.isActive()) uiMessage = gameText("请先启用模型", "Enable a model first");
        else if (!animation.playExtra(c.key)) uiMessage = gameText("模型没有提供这个动作片段", "This model does not provide that animation");
        else if (uiSettings.value("print_animation_roulette_msg", true)) {
            auto name = c.key;
            if (pack) {
                auto locale = modelLocale(client.getOptions().getLanguage());
                auto const& language = modelLanguage(pack->languages, locale);
                auto label = textField(language, "properties.extra_animation." + c.key, declaredEmoteName(pack->descriptor, c.key));
                if (!label.empty()) name = displayEmote(locale, std::move(label), c.key);
            }
            player.displayClientMessage(gameText("播放轮盘动作 ", "Playing roulette animation ") + name, std::nullopt);
        }

    }
    else if (c.kind == "stop") animation.stopExtra();
    else if (c.kind == "form") {
        if (!runtime.isActive() || !animation.modelUiAction(c.key, c.value, c.label)) uiMessage = gameText("模型设置未生效，请启用模型后重试", "Model settings were not applied. Enable the model and retry.");
    }
    return false;
}

bool Mod::uiCommandVisibility(UiCommand const& c) {
    if (c.kind == "favorite") {

        if (c.key.empty() || c.key.size() > settings::details::MaxFavoriteBytes) return false;
        auto& list = uiSettings["favorites"];
        if (!list.is_array()) list = Json::array();
        auto found = std::find(list.begin(), list.end(), c.key);
        if (found != list.end()) list.erase(found);
        else if (list.size() < settings::details::MaxFavorites) list.push_back(c.key);
        saveUiSettings();
    }
    else if (c.kind == "peer_visibility" && !c.key.empty() && c.key.size() <= 64 &&
    (c.key.starts_with("uuid:") || c.key.find_first_not_of("0123456789") == std::string::npos)) {
        auto& list = uiSettings["hidden_players"];
        auto found = std::find(list.begin(), list.end(), c.key);
        if (found != list.end()) list.erase(found);
        else if (list.size() < 1024) list.push_back(c.key);
        relay.setVisibility(uiSettings.value("disable_other_models", false), list);
        saveUiSettings();
    }
    return false;
}

bool Mod::uiCommandSettings(IClientInstance& client, Player& player, UiCommand const& c) {
    if (c.kind == "binding" && (c.key == "key_model_menu" || c.key == "key_roulette")) {
        auto action = c.key == "key_roulette" ? KeyAction::Roulette : KeyAction::ModelMenu;
        auto chord = KeyChord::captured(static_cast<int>(c.value), static_cast<unsigned>(c.label));
        if (chord.empty()) return true;
        auto const* other = action == KeyAction::ModelMenu ? "key_roulette" : "key_model_menu";
        auto otherChord = KeyChord::parse(uiSettings.value(other, std::string{}));
        if (otherChord && *otherChord == chord) {
            uiMessage = gameText("这个按键已经用于另一个功能", "That key is already used by the other action");
            return true;
        }
        uiSettings[c.key] = chord.text();
        applyInputSettings();
        saveUiSettings();
        uiMessage = gameText("按键已更新", "Key binding updated");
    }
    else if (c.kind == "setting" && uiSettings.contains(c.key)) {

        if (uiSettings.at(c.key).is_array()) {
            saveUiSettings();
            return false;
        }
        auto& slot = uiSettings.at(c.key);
        Json value = slot.is_boolean() ? Json(c.value != 0) : Json(static_cast<int>(c.value));
        if (!settings::details::accept(slot, value, slot, c.key)) return true;
        if (c.key == "arke_extra_emissive_layer") {
            nextArkeCheck = {};
            refreshArkeShader();
        }
        if (c.key == "disable_self_model") {
            if (c.value != 0 && runtime.isActive()) { endModel(client, player); runtime.restore(client, player); }
            else if (c.value == 0 && !runtime.isActive()) apply(client, player);
        }
        if (c.key == "disable_other_models")
            relay.setVisibility(uiSettings.at(c.key).get<bool>(), uiSettings.at("hidden_players"));
        if (c.key.starts_with("tacz_")) applyInputSettings();
        targetResources.presentation(!uiSettings.value("disable_vehicle_model", false), !uiSettings.value("disable_projectile_model", false));
        if (uiSettings.at(c.key).is_number()) settingsSaveAt=std::chrono::steady_clock::now()+std::chrono::milliseconds(300);
        else saveUiSettings();
    }
    else if (c.kind == "link" && c.key.size() < 2048 && (c.key.starts_with("https://") || c.key.starts_with("http://"))) {
        auto wide = std::filesystem::path(std::u8string(c.key.begin(), c.key.end())).wstring();
        ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    return false;
}

}
