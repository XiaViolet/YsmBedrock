#include "ModelLocalization.h"
#include "YsmUi.h"
#include "ui/UiContext.h"
#include "ui/UiJson.h"
#include "ui/UiPreviewFrame.h"
#include "ui/screens/PortBar.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ysm {
namespace ui {

void Context::preview(UiRect r) {
    if (page == PageId::Models && !candidate) return;
    if (libraryPage && !data.browseLoading.empty()) return;
    scene.preview = r;
    scene.previewCamera = previewCamera;
    scene.previewClip = libraryPage ? previewClip : std::string{};
    scene.libraryPreview = candidate != nullptr;
    if (libraryPage) {
        auto const exists = [&](std::string const& name) {
            return !name.empty() && std::find(clips.begin(), clips.end(), name) != clips.end();
        };
        if (!exists(scene.previewClip)) {
            auto authored = candidate ? candidate->animation : str(props(data.descriptor), "preview_animation");
            scene.previewClip = exists(authored) ? std::move(authored) : std::string{};
        }
    }
    if (libraryPage) scene.animatePreview = true;
}

void Context::modelStage(UiRect r) {
    if (page == PageId::Models) {
        preview(javaPreviewRect(r.x, r.y));
        return;
    }
    painter.box(r, 0xffeaf1e5, 10);
    painter.box({r.x + 14, r.y + 14, 75, 20}, 0xcfffffff, 10);
    painter.text(r.x + 14, r.y + 20, 75, tr("当前模型", "Current model"), teal, .75f, true);
    preview({r.x + 12, r.y + 47, r.w - 24, r.h - 126});
    if (!data.browseLoading.empty()) {
        painter.text(r.x + 18, r.y + r.h / 2, r.w - 36, tr("正在读取模型…", "Loading model…"), muted, .9f, true);
        return;
    }
    painter.text(r.x + 18, r.y + r.h - 66, r.w - 36, fitText(modelName, r.w - 36, 1.12f), ink, 1.12f);
    painter.text(r.x + 18, r.y + r.h - 40, r.w - 36,
                 fitText(local("metadata.tips", str(metadata, "tips", tr("陪你开始一段新的冒险", "Start a new adventure together"))),
                        r.w - 36, .8f),
                 muted, .8f);
}

}

namespace {
constexpr float hudSizeBase = .08f;
constexpr float hudSizeSpan = .30f;
constexpr float hudMinSize = 10.f;
constexpr float hudMaxSize = 100.f;
constexpr float hudWheelStep = 5.f;
constexpr float hudHandlePixels = 8.f;
constexpr float hudScreenMargin = 4.f;
constexpr std::uint32_t hudBorderIdle = 0x99e6f5eb;
constexpr std::uint32_t hudBorderActive = 0xffe6f5eb;
constexpr std::uint32_t hudHandleFill = 0xcc2f6f63;
constexpr std::uint32_t hudHandleFillActive = 0xff2f6f63;
constexpr std::uint32_t hudHandleEdge = 0xff102a24;

float hudSide(float width, float height, double percent) {
    return std::min(width, height) * (hudSizeBase + hudSizeSpan *
        static_cast<float>(std::clamp(percent, double{hudMinSize}, double{hudMaxSize})) / 100.f);
}

float hudClampSpan(float value, float span) {
    float const middle = span * .5f;
    return std::clamp(value, std::min(hudScreenMargin, middle), std::max(span - hudScreenMargin, middle));
}
}

UiScene const& YsmUi::draw(float width, float height, float hotbarTop) {
    if (!isOpen()) {
        cachedScene = hudScene(width, height);
        cachedScene.revision = ++sceneRevision;
        cachedWidth = width; cachedHeight = height; cachedHotbar = hotbarTop;
        sceneDirty = false;
        return cachedScene;
    }
    if (sceneDirty || width != cachedWidth || height != cachedHeight || hotbarTop != cachedHotbar) {
        cachedScene = buildScene(width, height, hotbarTop);
        cachedScene.revision = ++sceneRevision;
        cursorX = cursorY = -2;
        cachedWidth = width; cachedHeight = height; cachedHotbar = hotbarTop;
        sceneDirty = false;
    }
    if (mouseX != cursorX || mouseY != cursorY) {

        if (page == Page::Models && cachedScene.preview) {
            if (clickedModelCandidate()) {
                float const scale = ui::designScale(width, height);
                auto const& box = *cachedScene.preview;

                float const pointerX = previewDrag ? previewDrag->startX : mouseX;
                float const pointerY = previewDrag ? previewDrag->startY : mouseY;
                cachedScene.previewCamera = ui::javaLibraryPreviewCamera(
                    {box.x / scale, box.y / scale, box.w / scale, box.h / scale},
                    pointerX / scale, pointerY / scale, previewCamera);
            }
        }
        cursorX = mouseX; cursorY = mouseY; cachedScene.cursor.clear();
        if (isOpen() && mouseX >= 0 && mouseY >= 0) {
            auto scale = ui::designScale(width, height);
            auto line = [&](float x, float y, float ex, float ey, std::uint32_t color, float weight) {
                cachedScene.cursor.push_back({{mouseX + x * scale, mouseY + y * scale, weight * scale, weight * scale},
                    color, {}, 1, false, 0, -1, true, mouseX + ex * scale, mouseY + ey * scale});
            };
            line(1, 2, 1, 17, 0x90000000, 3); line(1, 2, 12, 12, 0x90000000, 3);
            line(0, 0, 0, 15, 0xffffffff, 2.4f); line(0, 0, 10, 10, 0xffffffff, 2.4f);
            line(0, 0, 0, 12, 0xff142033, 1); line(0, 0, 8, 8, 0xff142033, 1);
        }
    }
    return cachedScene;
}

UiScene YsmUi::buildScene(float width, float height, float hotbarTop) {
    previewArea.reset();
    UiScene scene;
    hits.clear(); ranges.clear();
    if (!isOpen() || width <= 0 || height <= 0) return scene;
    ui::Metrics metrics = page == Page::OtherSettings
        ? ui::other_settings::measure(width, height, mouseX, mouseY, data.settings.value("ui_scale", ui::uiScaleDefault))
        : ui::measure(width, height, hotbarTop, mouseX, mouseY);
    if (!metrics.valid) return scene;
    auto scale = metrics.scale, ox = metrics.ox, oy = metrics.oy, mx = metrics.mouseX, my = metrics.mouseY;
    ui::Painter painter{scene};
    ui::Builder builder{painter, scene, hits, ranges, data, focusId, mx, my};

    bool libraryPage = page == Page::Models || page == Page::Textures;
    auto const* candidate = page == Page::Models ? clickedModelCandidate()
        : page == Page::Textures ? data.browsing.get() : nullptr;
    auto const& clips = candidate ? candidate->clips : data.clips;
    Json language = candidate ? modelLanguage(candidate->languages, data.locale) : data.language;
    auto metadata = data.descriptor.value("metadata", Json::object());
    auto modelName = candidate ? localizedModelText(language, data.locale, "metadata.name", candidate->name)
        : page == Page::Models ? std::string{} : local("metadata.name", ui::str(metadata, "name", data.source));
    ui::Context ctx{
        .scene = scene, .painter = painter, .builder = builder, .metrics = metrics,
        .data = data, .page = page, .screenMouseX = mouseX, .screenMouseY = mouseY,
        .libraryPage = libraryPage, .candidate = candidate, .clips = clips, .language = language,
        .metadata = metadata, .modelName = modelName,
        .currentPack = currentPack, .categories = categories, .formButton = formButton, .formAction = formAction,
        .search = search, .previewClip = previewClip, .bindingRoute = bindingRoute,
        .searchFocused = searchFocused, .favoritesOnly = favoritesOnly, .observersOpen = observersOpen,
        .listPage = listPage, .lastListPage = lastListPage, .texturePage = texturePage, .lastTexturePage = lastTexturePage,
        .previewPage = previewPage, .infoPage = infoPage, .playerPage = playerPage, .formPage = formPage, .radioPage = radioPage,
        .wheelBounds = wheelBounds, .wheelHovered = wheelHovered, .previewCamera = previewCamera,
        .wheelConfig = wheelConfig, .wheelConfigScroll = wheelConfigScroll,
        .wheelConfigMaxScroll = wheelConfigMaxScroll, .wheelConfigHovered = wheelConfigHovered,
    };

    if (isWheel()) {
        buildWheelPage(ctx);
    } else if (page == Page::Models) {
        buildModelsPage(ctx);
    } else if (page == Page::Settings) {
        buildSettingsPage(ctx);
    } else if (page == Page::OtherSettings) {
        buildOtherSettingsPage(ctx);
    } else if (page == Page::Textures) {
        buildTexturesPage(ctx);
    } else if (page == Page::Info) {
        buildInfoPage(ctx);
    }
    scene.overlayStart = scene.paint.size();

    auto transform = [&](UiRect& r) { r.x = ox + r.x * scale; r.y = oy + r.y * scale; r.w *= scale; r.h *= scale; };
    for (auto& paint : scene.paint) {
        transform(paint.rect);
        paint.scale *= scale;
        paint.radius *= scale;
        if (paint.line) { paint.endX = ox + paint.endX * scale; paint.endY = oy + paint.endY * scale; }
    }
    for (auto& hit : hits) transform(hit.rect);
    for (auto& range : ranges) transform(range.rect);
    if (scene.preview) { transform(*scene.preview); previewArea = scene.preview; }
    return scene;
}

UiRect YsmUi::hudRect(float width, float height) const {
    if (!(width > 0 && height > 0)) return {};
    float const side = hudSide(width, height, data.settings.value("hud_size", 40.0));
    double const xPercent = std::clamp(data.settings.value("hud_x", 12.0), 0.0, 100.0);
    double const yPercent = std::clamp(data.settings.value("hud_y", 82.0), 0.0, 100.0);
    return {static_cast<float>((width - side) * xPercent / 100.0),
            static_cast<float>((height - side) * yPercent / 100.0), side, side};
}

bool YsmUi::hudPointer(int button, int value, float x, float y) {
    if (!hud.active) return false;
    if (button == -1) {
        hud.active = false;
        hud.drag = 0;
        sceneDirty = true;
        return true;
    }
    if (!(hud.viewW > 0 && hud.viewH > 0)) return true;
    hud.mouseX = x; hud.mouseY = y;
    auto set = [&](char const* key, double next) {
        int const rounded = static_cast<int>(std::lround(next));
        if (static_cast<int>(std::lround(data.settings.value(key, 0.0))) == rounded) return;
        data.settings[key] = rounded;
        command("setting", key, rounded);
        sceneDirty = true;
    };
    UiRect const rect = hudRect(hud.viewW, hud.viewH);
    UiRect const grip{rect.x + rect.w - hudHandlePixels, rect.y + rect.h - hudHandlePixels, hudHandlePixels,
        hudHandlePixels};
    float const minSide = std::min(hud.viewW, hud.viewH);
    auto move = [&](float px, float py) {
        float const side = hudSide(hud.viewW, hud.viewH, data.settings.value("hud_size", 40.0));
        float const spanX = hud.viewW - side, spanY = hud.viewH - side;
        if (!(spanX > 0 && spanY > 0)) return;
        auto percent = [](float value, float span) {
            int const margin = std::min(50, static_cast<int>(std::ceil(hudScreenMargin / span * 100.f)));
            int const pct = static_cast<int>(std::lround(hudClampSpan(value, span) / span * 100.f));
            return std::clamp(pct, margin, 100 - margin);
        };
        set("hud_x", percent(px, spanX));
        set("hud_y", percent(py, spanY));
    };
    auto resize = [&](double percent) {
        set("hud_size", std::clamp(percent, double{hudMinSize}, double{hudMaxSize}));
        move(rect.x, rect.y);
    };
    if (hud.drag) {
        if (button == hud.button && value == 0) {
            hud.drag = 0;
            for (char const* key : {"hud_x", "hud_y", "hud_size"}) command("setting", key, data.settings.value(key, 0.0));
            return true;
        }
        if (hud.drag == 1) move(x - hud.grabX, y - hud.grabY);
        else if (hud.drag == 2) {
            float const side = std::max(x - rect.x, y - rect.y);
            resize((side / minSide - hudSizeBase) / hudSizeSpan * 100.0);
        } else {
            float const delta = ((x - hud.startX) + (y - hud.startY)) * .5f;
            resize(hud.startSize + static_cast<double>(delta / (minSide * hudSizeSpan) * 100.f));
        }
        return true;
    }
    if (button == 4) {
        if (value != 0 && rect.contains(x, y))
            resize(data.settings.value("hud_size", 40.0) + (value > 0 ? hudWheelStep : -hudWheelStep));
        return true;
    }
    if (button != 1 && button != 2) return true;
    if (value == 0) return true;
    hud.startX = x; hud.startY = y; hud.button = button;
    hud.startSize = static_cast<float>(data.settings.value("hud_size", 40.0));
    if (button == 1 && grip.contains(x, y)) {
        hud.drag = 2;
        hud.grabX = hud.grabY = 0;
        return true;
    }
    if (rect.contains(x, y)) {
        hud.drag = button == 1 ? 1 : 3;
        hud.grabX = button == 1 ? x - rect.x : 0.f;
        hud.grabY = button == 1 ? y - rect.y : 0.f;
        return true;
    }
    hud.active = false;
    hud.drag = 0;
    return true;
}

UiScene YsmUi::hudScene(float width, float height) {
    UiScene scene;
    if (!hud.active) return scene;
    if (width > 0 && height > 0) { hud.viewW = width; hud.viewH = height; }
    if (!(hud.viewW > 0 && hud.viewH > 0)) return scene;
    UiRect const rect = hudRect(hud.viewW, hud.viewH);
    bool const dragging = hud.drag != 0;
    bool const resizing = hud.drag == 2 || hud.drag == 3;
    bool const hovered = rect.contains(hud.mouseX, hud.mouseY);
    ui::Painter painter{scene};
    if (hovered || dragging) {
        std::uint32_t const color = dragging ? hudBorderActive : hudBorderIdle;
        painter.box({rect.x, rect.y, rect.w, 1}, color);
        painter.box({rect.x, rect.y + rect.h - 1, rect.w, 1}, color);
        painter.box({rect.x, rect.y + 1, 1, rect.h - 2}, color);
        painter.box({rect.x + rect.w - 1, rect.y + 1, 1, rect.h - 2}, color);
    }
    UiRect const grip{rect.x + rect.w - hudHandlePixels, rect.y + rect.h - hudHandlePixels, hudHandlePixels,
        hudHandlePixels};
    painter.box(grip, hudHandleEdge);
    painter.box({grip.x + 1, grip.y + 1, grip.w - 2, grip.h - 2}, resizing ? hudHandleFillActive : hudHandleFill);
    scene.preview = rect;
    scene.overlayStart = scene.paint.size();
    return scene;
}
}
