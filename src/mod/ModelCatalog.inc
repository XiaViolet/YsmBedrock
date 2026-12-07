#include "mod/ModCore.h"
#include "mod/RenderSupport.h"
#include "mod/ModelWarnings.h"
#include "ui/UiCatalogWorker.h"

namespace ysm {

void Mod::updateCatalogCards() {

    if (library) {
        uiCatalogWorker().configure(library->root(), paths::cache(self->getModDir()) / "card-art");

        if (!cardPrewarmed) {
            std::vector<std::string> sources;
            for (auto const& row : library->catalogRows()) {
                auto source = row.value("source", std::string{});
                if (!source.empty()) sources.push_back(std::move(source));
            }
            if (!sources.empty()) {
                uiCatalogWorker().prewarm(sources);
                cardPrewarmed = true;
            }
        }
    }
    for (auto const& failure : uiCatalogWorker().takeFailures()) {
        if (failure.loadFailed && library)
            modelwarnings::record(library->root() / cardart::pathOf(failure.source), {failure.error});
        self->getLogger().warn("Cannot render model card {}: {}", failure.source, failure.error);
    }
    if (!library || modelJob || pendingModel || queuedModel) return;
    if (cardRead) {
        if (cardRead->future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        try {
            if (auto metadata = cardRead->future.get()) library->applyCard(cardRead->request, std::move(*metadata));
        } catch (std::exception const& error) {
            self->getLogger().warn("Cannot read model card {}: {}", cardRead->request.source, error.what());
        }
        cardRead.reset();
    }
    if (ui.showsModels()) {
        if (auto request = library->takeUnreadCard()) {
            try {
                auto task = std::async(std::launch::async, ModelLibrary::readCard, *request);
                cardRead.emplace(CardRead{std::move(*request), std::move(task)});
            } catch (std::system_error const& error) {
                self->getLogger().warn("Cannot start model card reader: {}", error.what());
            }
        }
    }
}

void Mod::resetBrowse() {
    browseStop.request_stop();
    returnAfterPicker = false;
    nextBrowse.reset(); browseLoading.clear(); browseRenderer.reset(); browseInfo.reset();
}

void Mod::requestBrowse(BrowseKind kind, std::string const& source) {
    HWND owner = GetForegroundWindow();
    DWORD process{};
    GetWindowThreadProcessId(owner, &process);
    if (process != GetCurrentProcessId()) owner = nullptr;
    browseStop.request_stop();
    nextBrowse = BrowseRequest{kind, source, owner};
    browseLoading = kind == BrowseKind::Catalog ? (source.empty() ? gameText("模型库", "Model Library") : source) : gameText("导入模型", "Import Model");
    uiMessage.clear();
}

void Mod::pollBrowse() {
    if (!library) return;
    if (browseJob.valid() && browseJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto result = browseJob.get();
            if (!browseStop.stop_requested()) {
                browseLoading.clear();
                if (result.scanned) library->observe(result.choice);
                if (result.info) {
                    browseRenderer = std::move(result.renderer);
                    browseInfo = std::move(result.info);
                } else if (!result.choice.diagnostics.empty()) uiMessage = gameText("模型无法预览：", "Cannot preview model: ") + result.choice.diagnostics.front();
            }
        } catch (std::exception const& e) {
            if (!browseStop.stop_requested()) { browseLoading.clear(); uiMessage = e.what(); }
        }
    }
    if (!nextBrowse || browseJob.valid()) return;
    auto request = std::move(*nextBrowse);
    nextBrowse.reset();
    browseStop = std::stop_source{};
    auto snapshot = *library;
    snapshot.shared(relay.modelChoices());
    try {
        browseJob = std::async(std::launch::async, [request, snapshot=std::move(snapshot), stop=browseStop.get_token()]() mutable {
            BrowseResult result;
            if (request.kind != BrowseKind::Catalog) {
                auto path = pickModelSource(request.kind == BrowseKind::ImportFolder, request.owner, stop);
                if (!path || stop.stop_requested()) return result;
                result.choice = snapshot.importSource(*path, stop);
            } else result.choice = snapshot.browse(request.source, stop);
            result.scanned = true;
            if (!result.choice.pack || stop.stop_requested()) return result;
            auto const& model = *result.choice.pack;
            auto info = std::make_shared<LibraryPreview>();
            info->source = result.choice.source;
            info->name = model.descriptor.at("metadata").value("name", model.id);
            info->languages = model.languages;
            info->descriptor = model.descriptor;
            auto const& properties = model.descriptor.at("properties");
            info->animation = properties.value("preview_animation", std::string{});
            info->fixedRotation = properties.value("disable_preview_rotation", false);
            info->texture = model.selectedTexture;
            std::set<std::string> unique;
            for (auto const& [group, doc] : model.animations.items()) if (group != "fp_arm")
                for (auto const& [name, clip] : doc.at("animations").items())
                    if (unique.insert(name).second) info->clips.push_back(name);
            result.renderer = std::make_shared<ModelPreview>(model);
            info->renderer = result.renderer;
            info->authorAvatars = model.authorAvatars;
            for (auto const& texture : model.textures) info->textures.push_back(texture.name);
            info->previewBackground = model.previewBackground;
            info->previewForeground = model.previewForeground;
            result.info = std::move(info);
            result.choice.pack.reset();
            return result;
        });
    } catch (std::exception const& error) { browseLoading.clear(); uiMessage = error.what(); }
}

}
