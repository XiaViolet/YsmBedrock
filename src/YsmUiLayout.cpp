#include "ModelLocalization.h"
#include "YsmUi.h"
#include "ui/UiJava.h"
#include "ui/UiCardAnimator.h"
#include "ui/rewrite/ScreenKit.h"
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
    if (page == PageId::Models && !candidate && (!data.enabled || data.source.empty())) return;
    if (libraryPage && awaitingBrowse) return;
    scene.preview = r;
    scene.previewCamera = previewCamera;
    scene.previewClip = libraryPage ? previewClip : std::string{};
    scene.libraryPreview = candidate != nullptr;
    if (libraryPage) {
        auto const exists = [&](std::string const& name) {
            return !name.empty() && std::find(clips.begin(), clips.end(), name) != clips.end();
        };
        if (!exists(scene.previewClip)) {
            auto authored = page == PageId::Textures ? std::string{"idle"} : candidate ? candidate->animation : str(props(data.descriptor), "preview_animation");
            scene.previewClip = exists(authored) ? std::move(authored) : std::string{};
        }
    }
    if (candidate) {
        if (candidate->source == data.source) {
            auto it = std::find(candidate->textures.begin(), candidate->textures.end(), data.texture);
            if (it != candidate->textures.end()) scene.previewTexture = static_cast<std::size_t>(it - candidate->textures.begin());
        } else scene.previewTexture = candidateTexture.value_or(candidate->texture);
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
constexpr float hudHandleRadius = 5.f;
UiRect hudBodyFrame(UiRect portrait) {
    return {portrait.x + portrait.w * .25f, portrait.y, portrait.w * .5f, portrait.h};
}
UiRect hudHandle(float x, float y) {
    return {x - hudHandleRadius, y - hudHandleRadius, 2 * hudHandleRadius, 2 * hudHandleRadius};
}
constexpr float hudScreenMargin = 4.f;
UiRect visibilityBox(float width, float height) {
    float w = std::min(130.f, width);
    return {(width - w) / 2, height - 25, w, 20};
}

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
        drawLoadingOverlay(cachedScene, width, height);
        cachedScene.revision = ++sceneRevision;
        cachedWidth = width; cachedHeight = height; cachedHotbar = hotbarTop;
        sceneDirty = false;
        return cachedScene;
    }
    if (page == Page::Models || page == Page::Textures) {
        auto const tick = static_cast<int>(std::fmod(UiCardAnimator::seconds() * 4., 3.));
        auto version = UiCardAnimator::instance().version();
        if (cachedScene.loadingCards && tick != loadingDots) sceneDirty = true;
        if (!sceneDirty && version != drawnCardVersion) {
            // Animation changes only existing image slots. Avoid sorting the whole catalog and rebuilding text each frame.
            for (auto const& slot : cachedScene.cardFrames) {
                auto image = UiCardAnimator::instance().image({slot.source, slot.texture, slot.tiles});
                if (image) cachedScene.paint[slot.paintIndex].image = std::move(image);
            }
            cachedScene.revision = ++sceneRevision;
        }
        loadingDots = tick;
        drawnCardVersion = version;
    } else UiCardAnimator::instance().show({}, 1);
    if (sceneDirty || width != cachedWidth || height != cachedHeight || hotbarTop != cachedHotbar) {
        cachedScene = buildScene(width, height, hotbarTop);
        drawLoadingOverlay(cachedScene, width, height);
        cachedScene.revision = ++sceneRevision;
        cursorX = cursorY = -2;
        cachedWidth = width; cachedHeight = height; cachedHotbar = hotbarTop;
        sceneDirty = false;
    }
    if (mouseX != cursorX || mouseY != cursorY) {

        if (page == Page::Models && cachedScene.preview) {
            if (clickedModelCandidate() || (clickedModelSource.empty() && data.enabled)) {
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
            static auto const arrow = ui::rewrite::uiTexture("assets/ui/pointer.png");
            UiPaint pointer{{mouseX, mouseY, 14 * scale, 20 * scale}, 0xffffffff, {}};
            pointer.image = arrow;
            pointer.uv = {0, 0, 1, 1};
            cachedScene.cursor.push_back(std::move(pointer));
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
    auto const* candidate = libraryPage || page == Page::Info ? clickedModelCandidate() : nullptr;
    auto const& clips = candidate ? candidate->clips : data.clips;
    Json language = candidate ? modelLanguage(candidate->languages, data.locale) : data.language;
    auto metadata = (candidate ? candidate->descriptor : data.descriptor).value("metadata", Json::object());
    auto modelName = candidate ? localizedModelText(language, data.locale, "metadata.name", candidate->name)
        : (page == Page::Models && (!data.enabled || data.source.empty())) ? std::string{} : local("metadata.name", ui::str(metadata, "name", data.source));
    ui::Context ctx{
        .scene = scene, .painter = painter, .builder = builder, .metrics = metrics,
        .data = data, .page = page, .screenMouseX = mouseX, .screenMouseY = mouseY,
        .libraryPage = libraryPage, .awaitingBrowse = !clickedModelSource.empty() && !data.browseLoading.empty(),
        .candidate = candidate, .clips = clips, .language = language,
        .metadata = metadata, .modelName = modelName,
        .currentPack = currentPack, .categories = categories, .formButton = formButton, .formAction = formAction,
        .search = search, .previewClip = previewClip, .bindingRoute = bindingRoute,
        .searchFocused = searchFocused, .favoritesOnly = favoritesOnly, .authorizedOnly = authorizedOnly, .observersOpen = observersOpen,
        .listPage = listPage, .lastListPage = lastListPage, .texturePage = texturePage, .lastTexturePage = lastTexturePage,
        .textureCardPage = textureCardPage, .lastTextureCardPage = lastTextureCardPage,
        .previewPage = previewPage, .infoPage = infoPage, .playerPage = playerPage, .formPage = formPage, .radioPage = radioPage,
        .wheelBounds = wheelBounds, .wheelHovered = wheelHovered, .previewCamera = previewCamera, .candidateTexture = candidateTexture, .previewGround = previewGround,
        .wheelConfig = wheelConfig, .wheelConfigScroll = wheelConfigScroll,
        .wheelConfigMaxScroll = wheelConfigMaxScroll, .wheelConfigHovered = wheelConfigHovered,
    };

    if (!isWheel()) {
        // The 8-bit alpha ramp has only 17 distinct rows of color, even on a 4K viewport.
        for (int step = 0; step <= 16; ++step) {
            float top = std::round(height * std::max(0.f, step - .5f) / 16.f);
            float bottom = std::round(height * std::min(16.f, step + .5f) / 16.f);
            ui::rewrite::rawBox(painter, {-ox / scale, (top - oy) / scale, width / scale, (bottom - top) / scale},
                                0xc0101010u + (static_cast<std::uint32_t>(step) << 24));
        }
    }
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
    } else if (page == Page::Download) {
        buildDownloadPage(ctx);
    } else if (page == Page::ExtraPlayerConfig) {
        buildExtraPlayerConfigPage(ctx);
    } else if (page == Page::OpenModelFolder) {
        buildOpenModelFolderPage(ctx);
    } else if (page == Page::Info) {
        buildInfoPage(ctx);
    }
    scene.overlayStart = scene.paint.size();
    ui::java::tooltip(ctx, ctx.tooltipAnchor, ctx.tooltipText);
    for (auto i = scene.overlayStart; i < scene.paint.size(); ++i) scene.paint[i].overlay = true;

    auto transform = [&](UiRect& r) { r.x = ox + r.x * scale; r.y = oy + r.y * scale; r.w *= scale; r.h *= scale; };
    for (auto& paint : scene.paint) {
        transform(paint.rect);
        paint.scale *= scale;
        paint.radius *= scale;
        if (paint.line) { paint.endX = ox + paint.endX * scale; paint.endY = oy + paint.endY * scale; }
    }
    for (auto& hit : hits) transform(hit.rect);
    for (auto& range : ranges) transform(range.rect);
    if (scene.preview) {
        transform(*scene.preview);
        if (page != Page::ExtraPlayerConfig) previewArea = scene.preview;
    }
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
    auto const body = hudBodyFrame(rect);
    auto const grip = hudHandle(body.x + body.w, body.y + body.h);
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
            for (char const* key : {"hud_x", "hud_y", "hud_size", "hud_yaw"}) command("setting", key, data.settings.value(key, 0.0));
            return true;
        }
        if (hud.drag == 1) move(x - hud.grabX, y - hud.grabY);
        else if (hud.drag == 2) {
            float const side = std::max((x - rect.x) / .75f, y - rect.y);
            resize((side / minSide - hudSizeBase) / hudSizeSpan * 100.0);
        } else {
            double yaw = hud.startYaw + (x - hud.startX) * 2. / 3.6;
            set("hud_yaw", std::fmod(std::fmod(yaw, 100.) + 100., 100.));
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
    hud.startYaw = static_cast<float>(data.settings.value("hud_yaw", 50.0));
    if (button == 1 && visibilityBox(hud.viewW, hud.viewH).contains(x, y)) {
        bool visible = !data.settings.value("show_hud_avatar", true);
        data.settings["show_hud_avatar"] = visible;
        command("setting", "show_hud_avatar", visible);
        return true;
    }
    if (button == 1 && grip.contains(x, y)) {
        hud.drag = 2;
        hud.grabX = hud.grabY = 0;
        return true;
    }
    if (button == 2 || rect.contains(x, y) || hudHandle(body.x, body.y).contains(x, y)) {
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
    ui::Painter painter{scene};
    auto box = [&](UiRect r, std::uint32_t color) { ui::rewrite::rawBox(painter, r, color); };
    for (float x : {10.f, width / 2 - 1, width - 10}) box({x, 0, 1, height}, 0x9fffffff);
    for (float y : {10.f, height / 2 - 1, height - 10}) box({0, y, width, 1}, 0x9fffffff);
    auto const body = hudBodyFrame(rect);
    box(body, 0x4fffffff);
    box({body.x, body.y, body.w, 1}, 0xffff0000);
    box({body.x, body.y + body.h - 1, body.w, 1}, 0xffff0000);
    box({body.x, body.y, 1, body.h}, 0xffff0000);
    box({body.x + body.w - 1, body.y, 1, body.h}, 0xffff0000);
    box(hudHandle(body.x, body.y), 0xff00ff9f);
    box(hudHandle(body.x + body.w, body.y + body.h), 0xff00009f);
    float w = std::min(180.f, width);
    ui::rewrite::paintText(painter, {width - w, 15, w, 12},
        uiText(data.locale, "左键移动 / 缩放，右键旋转", "Drag to move / scale, RMB to rotate"), 0xffffffff, true);
    ui::rewrite::paintText(painter, {width - w, 28, w, 12},
        uiText(data.locale, "Alt+R 重置，Esc 完成", "Alt+R to reset, Esc to finish"), 0xffffffff, true);
    auto toggle = visibilityBox(width, height);
    box(toggle, 0xff434242);
    box({toggle.x + 4, toggle.y + 4, 12, 12}, 0xfff3efe0);
    box({toggle.x + 5, toggle.y + 5, 10, 10}, 0xff434242);
    if (data.settings.value("show_hud_avatar", true)) box({toggle.x + 7, toggle.y + 7, 6, 6}, 0xff00ff9f);
    ui::rewrite::paintText(painter, {toggle.x + 19, toggle.y + 5, toggle.w - 20, 12},
                           uiText(data.locale, "显示纸娃娃", "Show HUD avatar"), 0xffffffff, false);
    scene.preview = rect;
    scene.overlayStart = scene.paint.size();
    return scene;
}
}
