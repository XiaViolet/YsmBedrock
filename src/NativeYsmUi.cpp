#include "NativeYsmUi.h"
#include "NativeTextureResidency.h"
#include "ModPaths.h"
#include "PortraitCadence.h"
#include "NativeMenuPreview.h"
#include "ui/UiPreviewFrame.h"
#include "ui/UiCardAnimator.h"
#include "PreviewDepthRenderer.h"
#include "PreviewWorker.h"
#include "NativePortraitParrots.h"
#include "NativePortraitHeldItems.h"
#include "NativeShoulderParrot.h"
#include "mc/client/player/LocalPlayer.h"
#include "AnimationRuntime.h"
#include "UiPointer.h"
#include "NativeMenuTouch.h"
#include "UiTouchDelivery.h"
#include "UiMesh.h"
#include "UiMouseCapture.h"
#include "ui/UiImeInput.h"
#include "UiTextAtlas.h"
#include "ui/UiFrameStats.h"
#include "UiTheme.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/gui/ScreenSizeData.h"
#include "mc/client/gui/TextMeasureData.h"
#include "mc/client/gui/CaretMeasureData.h"
#include "mc/client/renderer/screen/MinecraftUIRenderContext.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/input/RectangleArea.h"
#include "mc/client/renderer/TextureGroup.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTexture.h"
#include "mc/deps/minecraft_renderer/renderer/TexturePtr.h"
#include "mc/deps/core_graphics/ImageBuffer.h"
#include "mc/deps/core/image/Image.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "mc/client/gui/ScreenRenderer.h"
#include "mc/client/renderer/Tessellator.h"
#include "mc/common/client/renderer/helpers/MeshHelpers.h"
#include "mc/deps/minecraft_renderer/resources/OffscreenCaptureDescription.h"
#include "mc/deps/minecraft_renderer/renderer/MaterialPtr.h"
#include "mc/deps/core/renderer/RenderMaterialInfo.h"
#include "mc/deps/renderer/ShaderColor.h"
#include <Windows.h>
#include <mutex>
#include <future>
#include <chrono>
#include <cstring>
#include <array>
#include <cmath>
#include <utility>
#include <fstream>
#include <filesystem>

namespace ysm {
namespace {
std::string utf8(std::wstring const& w) {
    if(w.empty())return {};auto n=WideCharToMultiByte(CP_UTF8,0,w.data(),static_cast<int>(w.size()),nullptr,0,nullptr,nullptr);
    std::string out(n,0);WideCharToMultiByte(CP_UTF8,0,w.data(),static_cast<int>(w.size()),out.data(),n,nullptr,nullptr);return out;
}
std::string clipboardText() {
    std::wstring value;
    if(OpenClipboard(nullptr)){if(auto data=GetClipboardData(CF_UNICODETEXT))if(auto* p=static_cast<wchar_t const*>(GlobalLock(data))){std::size_t n=0;while(n<ui::ime::searchBytes&&p[n])++n;value.assign(p,n);GlobalUnlock(data);}CloseClipboard();}
    return utf8(value);
}
std::string rawKeyText(int key) {
    BYTE state[256]{};if(key<0 || key>=sizeof(state) || !GetKeyboardState(state))return {};state[key]|=0x80;
    wchar_t value[8]{};auto count=ToUnicodeEx(key,MapVirtualKeyW(key,MAPVK_VK_TO_VSC),state,value,8,4,GetKeyboardLayout(0));
    if(count<=0)return {};std::wstring text;for(int i=0;i<count;++i)if(value[i]>=32)text+=value[i];return utf8(text);
}
struct ClientPointer { UiPoint position; float width,height; };
HWND foregroundClientWindow() {
    HWND window=GetForegroundWindow();DWORD process=0;GetWindowThreadProcessId(window,&process);
    return process==GetCurrentProcessId()?window:nullptr;
}
bool desktopCursorVisible() {
    CURSORINFO cursor{};
    cursor.cbSize = sizeof(cursor);
    return !GetCursorInfo(&cursor) || ((cursor.flags & CURSOR_SHOWING) != 0 && (cursor.flags & CURSOR_SUPPRESSED) == 0);
}
bool isTouchMessage() {
    INPUT_MESSAGE_SOURCE source{};
    if (GetCurrentInputMessageSource(&source) && source.deviceType == IMDT_TOUCH) return true;

    return (static_cast<ULONG_PTR>(GetMessageExtraInfo()) & 0xffffff80u) == 0xff515780u;
}
std::optional<ClientPointer> clientPointer(HWND window, bool touch = false) {
    if (!window) return {};
    RECT area{};POINT point{};
    if (touch) {
        auto pos = GetMessagePos();
        point = {static_cast<short>(LOWORD(pos)),static_cast<short>(HIWORD(pos))};
    } else if (!GetCursorPos(&point)) return {};
    if(!GetClientRect(window,&area)||!ScreenToClient(window,&point)||area.right<=0||area.bottom<=0)return {};
    return ClientPointer{{static_cast<float>(point.x),static_cast<float>(point.y)},static_cast<float>(area.right),static_cast<float>(area.bottom)};
}
void restoreMouse(IClientInstance* client,bool restore) {
    if(restore&&client&&client->getLocalPlayer()&&client->getTopScreenName()=="hud_screen"&&foregroundClientWindow())client->grabMouse();
}
std::size_t drawMesh(ScreenContext& screen,std::span<UiVertex const> vertices,uiframe::Counters& counts) {
    if(vertices.empty())return 0;
    auto& material=ScreenRenderer::mScreenMaterials()[static_cast<int>(ScreenRenderer::ScreenMaterial::FillGradient)];
    if(!material.mRenderMaterialInfoPtr||!material.mRenderMaterialInfoPtr->mPtr)return 0;
    Tessellator& tessellator=screen.tessellator;ShaderColor& shader=screen.currentShaderColor;
    struct Restore {ShaderColor& shader;mce::Color previous;~Restore(){*shader.color=previous;shader.dirty=true;}} restore{shader,*shader.color};
    *shader.color=mce::Color(255,255,255);shader.dirty=true;
    OffscreenCaptureDescription capture;std::size_t draws=0,colorCalls=0;
    for(std::size_t start=0;start<vertices.size();start+=uiBatchVertices){auto count=std::min(uiBatchVertices,vertices.size()-start);
        tessellator.begin({},mce::PrimitiveMode::TriangleList,static_cast<int>(count),false);

        std::uint32_t color=0;bool hasColor=false;
        for(auto const& vertex:vertices.subspan(start,count)){
            if(!hasColor||vertex.color!=color){color=vertex.color;hasColor=true;++colorCalls;
                tessellator.color(((color>>16)&255)/255.f,((color>>8)&255)/255.f,(color&255)/255.f,((color>>24)&255)/255.f);}
            tessellator.vertex(vertex.x,vertex.y,0.f);
        }
        MeshHelpers::renderMeshImmediately(screen,tessellator,material,capture);++draws;
    }
    counts.meshVertexCalls+=vertices.size();counts.meshColorCalls+=colorCalls;
    return draws;
}
std::uint64_t elapsedUs(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
}

RectangleArea clipArea(UiRect rect) {
    return RectangleArea{rect.x, rect.x + rect.w, rect.y, rect.y + rect.h};
}

constexpr unsigned kPreviewStaticConfirmFrames = 1;

constexpr unsigned kPreviewRetryCapFrames = 120;

constexpr int kPortraitFpsCeiling = 60;

int windowRefreshHz(HWND window) {
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!window || !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) ||
        !EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) || mode.dmDisplayFrequency <= 1)
        return 60;
    return static_cast<int>(std::clamp<DWORD>(mode.dmDisplayFrequency, 60, kMenuPreviewFpsCeiling));
}
}
struct NativeYsmUi::Impl {
    mutable std::mutex mutex;
    YsmUi ui;
    std::uint64_t menuSession = 0;
    bool menuReady = false;
    struct OpeningKey { int code; bool control, shift, alt; };
    std::vector<OpeningKey> openingKeys;
    UiFrameGate frames;
    UiMouseCapture mouseCapture;
    std::atomic<std::uint64_t> releaseRetries=0;
    std::shared_ptr<ModelPreview const> preview, candidate;
    std::weak_ptr<ModelPreview const> lastRenderer;
    struct PreviewWorkerFrame : MenuPreviewFrame {
        PreviewHandGrips portraitGrips;
    };
    using Worker = PreviewWorker<std::unique_ptr<PreviewDepthRenderer>, PreviewWorkerFrame>;
    PortraitHeldItems displayedPortraitItems;
    PreviewHandGrips displayedPortraitGrips;
    std::unique_ptr<Worker> previewWorker;

    std::shared_ptr<uiframe::PreviewWorkerStats> previewWorkerStats = std::make_shared<uiframe::PreviewWorkerStats>();
    NativeMenuPreview nativePreview;
    std::optional<MenuPreviewFrame> menuFrame;
    std::uint64_t meshRevision = 0, previewGeneration = 0;
    PortraitCadence menuCadence;
    int previewQuality=1;
    int requestedMenuFps = 0, displayHz = 60;
    HWND displayWindow{};
    void refreshDisplay(HWND window) {
        displayWindow = window;
        displayHz = windowRefreshHz(window);
        menuCadence.rate(menuPreviewFps(requestedMenuFps, displayHz, previewQuality));
        UiCardAnimator::instance().setDisplayRefreshHz(displayHz);
    }

    uiframe::SceneGate sceneGate;
    bool textPresent=false;
    float lastTextDensity=0;

    uiframe::Counters frameStats;
    uiframe::Counters reportedStats;
    uiframe::PreviewSnapshot reportedPreview;

    std::uint64_t cardPreviewDraws = 0, cardPreviewFlushes = 0, cardPreviewSkipped = 0;
    std::uint64_t cardPreviewSlotsLast = 0;
    uiframe::FrameClock frameClock;
    uiframe::WriteThrottle frameWrite;
    std::filesystem::path frameDiagnostics;

    std::vector<uiframe::ImageSlot> imageSlots;

    struct ResolvedImage {
        std::shared_ptr<TextureImage const> image;
        std::shared_ptr<BedrockTextureData const> texture;
    };
    std::vector<ResolvedImage> imageResolved;
    std::vector<int> cardSlotAt;
    std::uint64_t drawnCardRevision = 0;
    std::weak_ptr<mce::TextureGroup> imageSlotsGroup;

    std::vector<UiVertex> cursorMesh;
    bool nativeEnabled = true;
    std::string nativeFailure;

    std::weak_ptr<ModelPreview const> failedRenderer;
    std::weak_ptr<ModelPreview const> failedBitmapRenderer;
    std::size_t failedTexture = 0;
    unsigned nativeFailures = 0;
    unsigned retryBackoff = 3;
    unsigned retryCountdown = 0;
    bool staticFallbackFailed = false;
    bool thumbnailTried = false;
    bool staticFromThumbnail = false;
    struct CandidateFrame {
        std::uint64_t generation;
        bool native;
        bool retry = false;
        uiframe::PreviewKey key;
        std::future<PreviewWorkerFrame> pixels;
        PortraitHeldItems portraitItems;
    };
    std::optional<CandidateFrame> candidateFrame;
    bool primeCandidate = true;
    std::size_t candidateTexture = 0;

    uiframe::PreviewKey previewKey;
    bool previewKeyValid = false;

    uiframe::PreviewKey displayedKey;
    std::uint64_t displayedDigest = 0;
    bool digestValid = false;
    unsigned digestStableFrames = 0;
    bool previewStatic = false;
    bool staticProbeIssued = false;

    bool firstFrameArmed = false;
    std::chrono::steady_clock::time_point previewRequestedAt{};
    unsigned previewPixels = 0;

    unsigned previewRtWidth = 0, previewRtHeight = 0, previewModelPixels = 0;
    std::array<int, 4> previewModelBBox{};

    unsigned previewTargetWidth = 0, previewTargetHeight = 0;
    bool capture=false;
    std::array<bool,4> gameButtons{},uiButtons{};
    std::size_t textureIndex=0;
    float width=0,height=0;
    UiPointer pointer;
    bool forceRelative = false;
    std::filesystem::path diagnostics;
    std::filesystem::path touchDiagnostics;
    std::filesystem::path mouseDiagnostics;
    struct MouseTrace {
        unsigned moves = 0, deltas = 0, gameChanges = 0, desktopChanges = 0, buttons = 0;
        std::optional<UiPoint> game, desktop;
        std::chrono::steady_clock::time_point nextWrite{};
        static void observe(std::optional<UiPoint>& last, unsigned& changes, UiPoint point) {
            if (last && (last->x != point.x || last->y != point.y)) ++changes;
            last = point;
        }
    } mouseTrace;
    HWND touchWindow{};
    bool promotedTouch = false, deliveredTouch = false;
    int reportedTouchFlags = -1;
    void reportTouch() {
        if (touchDiagnostics.empty()) return;
        auto info = NativeMenuTouch::stats();
        int flags = int(info.attached) | (int(info.pointerMessages != 0) << 1) |
            (int(info.touchMessages != 0) << 2) | (int(promotedTouch) << 3) | (int(deliveredTouch) << 4) |
            (int(info.pointerLookupFailed) << 5) | (int(info.touchReadFailed) << 6);
        if (flags == reportedTouchFlags) return;
        reportedTouchFlags = flags;
        std::ofstream(touchDiagnostics) << Json{{"session",menuSession},{"attached",info.attached},
            {"attach_error",info.attachError},{"wm_pointer_seen",info.pointerMessages!=0},
            {"wm_touch_seen",info.touchMessages!=0},{"promoted_mouse_seen",promotedTouch},
            {"native_contact_delivered",deliveredTouch},{"pointer_lookup_failed",info.pointerLookupFailed},
            {"touch_read_failed",info.touchReadFailed}}.dump(2);
    }
    std::uint64_t renderedFrames=0,skippedViews=0;
    std::chrono::steady_clock::time_point reportAt{};
    bool retireTexture=false;
    bool portrait = false;
    PortraitCadence portraitCadence;
    NativePortraitParrots portraitParrots;
    bool debugOverlay = false;

    int uiScale = ui::uiScaleDefault;
    float portraitX = .12f, portraitY = .82f, portraitSize = .4f, portraitYaw = 0;
    std::chrono::steady_clock::time_point previewStarted{};
    std::chrono::steady_clock::time_point opened=std::chrono::steady_clock::now();
    std::weak_ptr<mce::TextureGroup> group;
    std::unique_ptr<ResourceLocation> location;
    std::shared_ptr<BedrockTextureData const> texture;
    std::uint64_t imageId=0;
    UiTextAtlas textAtlas;
    UiTextMaskCache textMasks;
    std::vector<UiVertex> cachedMainMesh;
    std::uint64_t shapeKey = 0;
    std::uint64_t textKey=0;
    std::weak_ptr<mce::TextureGroup> textGroup;

    struct ImageTexture {
        std::unique_ptr<ResourceLocation> location;
        std::shared_ptr<BedrockTextureData const> texture;
        std::weak_ptr<mce::TextureGroup> group;

        std::weak_ptr<TextureImage const> owner;
    };
    std::map<void const*, ImageTexture> imageTextures;
    std::array<ImageTexture, 10> cardTextures;
    ImageTexture cardAtlas;
    bool atlasValid=false;
    std::shared_ptr<TextureImage> atlasPixels;
    std::array<std::weak_ptr<TextureImage const>,10> atlasSources;
    std::uint64_t cardAtlasUploads=0,cardAtlasUploadUs=0;
    static constexpr int atlasSlot=-2;
    uiframe::WriteThrottle catalogImageReport;
    std::unique_ptr<ResourceLocation> textLocation;
    std::shared_ptr<BedrockTextureData const> textTexture;
    std::weak_ptr<mce::TextureGroup> previousTextGroup;
    std::unique_ptr<ResourceLocation> previousTextLocation;
    std::shared_ptr<BedrockTextureData const> previousTextTexture;
    float textDensity=1;
    void releasePreviousTextTexture() {
        previousTextTexture.reset();
        if (previousTextLocation) if (auto owner=previousTextGroup.lock()) owner->unloadTexture(*previousTextLocation,false);
        previousTextLocation.reset();
        previousTextGroup.reset();
    }
    void retireTextTexture() {
        releasePreviousTextTexture();
        previousTextLocation=std::move(textLocation);
        previousTextTexture=std::move(textTexture);
        previousTextGroup=std::move(textGroup);
    }
    void clearTextTexture() {
        retireTextTexture();
        releasePreviousTextTexture();
        textKey=0;
    }
    void clearTexture() {
        menuFrame.reset();nativePreview.reset();
        displayedPortraitItems = {};
        displayedPortraitGrips = {};
        texture.reset();if(location)if(auto owner=group.lock())owner->unloadTexture(*location,false);location.reset();group.reset();
    }
    bool uploadPreview(IClientInstance& client, TextureImage const& bitmap) {
        auto textures = client.getTextureGroup();
        if (!textures) return false;
        auto const started = std::chrono::steady_clock::now();
        auto account = [&] {
            ++frameStats.previewUploadCount;
            frameStats.previewUploadBytes += bitmap.rgba.size();
            frameStats.previewUploadUs += static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
        };
        auto makeImage = [&] {
            mce::Image image(bitmap.width, bitmap.height, 1, mce::ImageFormat::RGBA8Unorm, mce::ImageUsage::Data);
            image.resizeImageBytesToFitImageDescription();
            std::memcpy(image.mImageBytes.data(), bitmap.rgba.data(), bitmap.rgba.size());
            image.mAlphaUsage = mce::AlphaUsage::Transparent;
            return cg::ImageBuffer(std::move(image));
        };
        if (group.lock() == textures && location && texture &&
            texture->mTextureDescription->mWidth == bitmap.width && texture->mTextureDescription->mHeight == bitmap.height &&
            textures->updateTextureInPlace(*location, makeImage())) {
            account();
            return true;
        }
        auto key = std::make_unique<ResourceLocation>(Core::PathView("textures/ysm_ui/preview_" + std::to_string(++imageId)));
        auto uploaded = textures->uploadTexture(*key, makeImage()).mBedrockTextureData;
        texture.reset();
        if (location) if (auto owner = group.lock()) owner->unloadTexture(*location, false);
        texture = std::move(uploaded);
        location = std::move(key);
        group = textures;
        account();
        return texture != nullptr;
    }

    static bool liveImage(ImageTexture const& entry, std::shared_ptr<mce::TextureGroup> const& group) {
        return entry.group.lock() == group && entry.location && residentColorTexture(*group, *entry.location, entry.texture);
    }

    static void releaseImage(ImageTexture& entry) {
        if (entry.location) if (auto owner = entry.group.lock()) owner->unloadTexture(*entry.location, false);
        entry = {};
    }

    std::shared_ptr<BedrockTextureData const> resolveImageTexture(std::shared_ptr<TextureImage const> const& image,
        std::shared_ptr<mce::TextureGroup> const& group, int cardSlot = -1) {
        if (!image || !image->width || !image->height ||
            image->rgba.size() != std::size_t(image->width) * image->height * 4) return {};
        auto& entry = cardSlot==atlasSlot ? cardAtlas : cardSlot>=0 ? cardTextures.at(cardSlot) : imageTextures[image.get()];
        auto matches = [&] {
            return liveImage(entry, group) && entry.texture->mTextureDescription->mWidth == image->width &&
                entry.texture->mTextureDescription->mHeight == image->height;
        };
        auto makeImage = [&] {
            mce::Image bitmap(image->width, image->height, 1, mce::ImageFormat::RGBA8Unorm, mce::ImageUsage::SRGB);
            bitmap.mAlphaUsage = mce::AlphaUsage::Transparent;
            bitmap.resizeImageBytesToFitImageDescription();
            std::memcpy(bitmap.mImageBytes.data(), image->rgba.data(), image->rgba.size());
            return cg::ImageBuffer(std::move(bitmap));
        };
        if (matches()) {
            if (entry.owner.lock() == image) return entry.texture;
            if (cardSlot != -1 && group->updateTextureInPlace(*entry.location, makeImage()) && matches()) {
                entry.owner = image;
                ++frameStats.imageUploads;
                return entry.texture;
            }
        }
        releaseImage(entry);
        auto path = cardSlot==atlasSlot ? std::string("textures/ysm_ui/card_atlas") : cardSlot >= 0 ? "textures/ysm_ui/card_slot_" + std::to_string(cardSlot)
                                  : "textures/ysm_ui/image_" + std::to_string(++imageId);
        entry.location = std::make_unique<ResourceLocation>(Core::PathView(path));
        entry.group = group;
        entry.texture = group->uploadTexture(*entry.location, makeImage()).mBedrockTextureData;
        if (!matches()) { releaseImage(entry); return {}; }
        entry.owner = image;
        ++frameStats.imageUploads;
        return entry.texture;
    }

    bool prepareCardAtlas(UiScene const& scene, std::shared_ptr<mce::TextureGroup> const& group, bool changed) {
        auto const& slots = scene.cardFrames;
        if (slots.empty() || slots.size() > atlasSources.size()) return false;
        if (!changed && atlasValid && liveImage(cardAtlas, group)) return true;
        atlasValid = false;
        bool tiles = bool(slots.front().tiles);
        unsigned w = tiles ? 108 : 104, h = tiles ? 164 : 140, cols = tiles ? 2 : 5;
        unsigned width = cols * w, height = 2 * h;
        if (slots.size() > cols * 2) return false;
        for (auto const& slot : slots) {
            auto const& image = scene.paint[slot.paintIndex].image;
            if (!image || image->width != w || image->height != (tiles ? 164 : 180) ||
                image->rgba.size() != size_t(w) * image->height * 4)
                return false;
        }
        if (!atlasPixels || atlasPixels->width != width || atlasPixels->height != height) {
            atlasPixels = std::make_shared<TextureImage>(TextureImage{
                "card_atlas", width, height, {}, std::vector<unsigned char>(size_t(width) * height * 4), "RGBA"});
            atlasSources = {};
        }
        bool dirty = false;
        auto start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < slots.size(); ++i) {
            auto const& image = scene.paint[slots[i].paintIndex].image;
            if (atlasSources[i].lock() == image) continue;
            for (unsigned row = 0; row < h; ++row) {
                auto offset = ((i / cols * h + row) * width + i % cols * w) * 4;
                std::memcpy(atlasPixels->rgba.data() + offset, image->rgba.data() + size_t(row) * w * 4, w * 4);
            }
            atlasSources[i] = image;
            dirty = true;
        }
        if (!dirty && liveImage(cardAtlas, group)) {
            atlasValid = true;
            return true;
        }
        cardAtlas.owner
            .reset(); // Same CPU buffer, new pixels. Force the resident texture to consume the changed tiles.
        if (!resolveImageTexture(atlasPixels, group, atlasSlot)) return false;
        atlasValid = true;
        ++cardAtlasUploads;
        cardAtlasUploadUs += elapsedUs(start);
        return true;
    }

    void pruneImageTextures(bool all = false) {
        for (auto it = imageTextures.begin(); it != imageTextures.end();) {
            if (!all && !it->second.owner.expired()) { ++it; continue; }
            releaseImage(it->second);
            it = imageTextures.erase(it);
        }
    }

    void clearImages() {
        imageResolved.clear();
        imageSlots.clear();
        cardSlotAt.clear();
        imageSlotsGroup.reset();
        releaseImage(cardAtlas); atlasPixels.reset(); atlasSources={};
        for (auto& entry : cardTextures) releaseImage(entry);
        pruneImageTextures(true);
    }
    bool closeUi() {

        if (ui.hudEditing()) ui.mouse(-1,0,-1.f,-1.f);
        mouseCapture.close();
        NativeMenuTouch::close();
        touchWindow = nullptr;
        if (ui.isOpen()) { retireTexture=true; ++previewGeneration; lastRenderer.reset(); previewKeyValid=false; }
        ui.close();pointer.reset();
        clearImages();
        return std::exchange(capture,false);
    }
};
NativeYsmUi::NativeYsmUi():impl(std::make_unique<Impl>()){}
NativeYsmUi::~NativeYsmUi(){impl->clearImages();impl->clearTexture();impl->clearTextTexture();}
std::optional<std::uint64_t> NativeYsmUi::updateHud(bool enabled, bool debugOverlay, Json const& settings,
    std::shared_ptr<ModelPreview const> preview, std::size_t textureIndex, ModelLoadProgress loading, std::string const& locale) {
    std::scoped_lock lock(impl->mutex);
    impl->ui.updateLoading(loading, settings, locale);
    impl->textureIndex = textureIndex;
    if(impl->preview!=preview){impl->retireTexture=true;impl->previewKeyValid=false;impl->opened=std::chrono::steady_clock::now();}
    bool portrait = enabled && settings.value("show_hud_avatar", false) && !settings.value("disable_player_render", false);
    if (portrait != impl->portrait) {
        impl->retireTexture = true;
        if (!portrait) impl->portraitParrots = {};
    }
    bool native = settings.value("native_menu_preview", true);
    if (native != impl->nativeEnabled) {
        impl->failedRenderer.reset(); impl->nativeFailure.clear();
        impl->nativeFailures = 0; impl->retryBackoff = 3; impl->retryCountdown = 0;
        impl->previewKeyValid = false;
    }
    impl->nativeEnabled = native;

    impl->portraitCadence.rate(std::min(settings.value("hud_fps",60), kPortraitFpsCeiling));
    impl->requestedMenuFps = settings.value("preview_fps", 0);
    impl->previewQuality=std::clamp(settings.value("preview_quality",1),0,2);
    impl->menuCadence.rate(menuPreviewFps(impl->requestedMenuFps, impl->displayHz, impl->previewQuality));
    impl->portrait = portrait;
    impl->debugOverlay = debugOverlay;

    impl->uiScale = std::clamp(settings.value("ui_scale", ui::uiScaleDefault), ui::uiScaleMin, ui::uiScaleMax);
    ui::setUiScale(impl->uiScale);
    bool forceRelative = settings.value("relative_menu_pointer", false);
    if (std::exchange(impl->forceRelative, forceRelative) != forceRelative) impl->pointer.reset();
    if (portrait) {
        impl->portraitX = settings.value("hud_x", 12) / 100.0f;
        impl->portraitY = settings.value("hud_y", 82) / 100.0f;
        impl->portraitSize = settings.value("hud_size", 40) / 100.0f;
        impl->portraitYaw = settings.value("hud_yaw", 50) * 3.6f - 180.0f;
    }
    impl->preview = std::move(preview);
    if (impl->ui.isOpen()) return impl->menuSession;
    impl->candidate.reset();

    if (!portrait && impl->candidateFrame && impl->candidateFrame->pixels.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        impl->candidateFrame.reset();
    return std::nullopt;
}
void NativeYsmUi::updateMenu(IClientInstance& client, std::uint64_t session, UiSnapshot snapshot, std::shared_ptr<ModelPreview const> candidate) {
    std::unique_lock lock(impl->mutex);
    if (!impl->ui.isOpen() || session != impl->menuSession) return;
    impl->candidateTexture = snapshot.browsing ? snapshot.browsing->texture : 0;
    impl->candidate = std::move(candidate);
    impl->ui.update(std::move(snapshot));
    impl->menuReady = true;
    for (auto const& event : impl->openingKeys) {
        if (!impl->ui.isOpen()) break;
        impl->ui.key(event.code, true, event.control, {}, event.shift, event.alt);
    }
    impl->openingKeys.clear();
    if (!impl->ui.isOpen()) {
        auto restore = impl->closeUi();
        lock.unlock();
        restoreMouse(&client, restore);
    }
}
void NativeYsmUi::toggle(IClientInstance& client,bool wheel) {
    bool restore=false,opening=false;
    if(!client.getLocalPlayer()||client.getTopScreenName()!="hud_screen")return;
    {std::scoped_lock lock(impl->mutex);
        if(impl->ui.isOpen())restore=impl->closeUi();

        else {impl->capture=client.getMouseGrabbed()||impl->ui.hudEditing();impl->pointer.reset();impl->opened=std::chrono::steady_clock::now();++impl->menuSession;impl->menuReady=false;impl->openingKeys.clear();impl->ui.open(wheel);impl->mouseCapture.open(&client);opening=true;
            impl->promotedTouch = impl->deliveredTouch = false;
            impl->reportedTouchFlags = -1;
            impl->mouseTrace = {};
            impl->refreshDisplay(foregroundClientWindow());

            impl->touchWindow = nullptr;
        }
    }

    if(opening)client.releaseMouse();else restoreMouse(&client,restore);
}
void NativeYsmUi::close(IClientInstance* client){bool restore;{std::scoped_lock lock(impl->mutex);restore=impl->closeUi();}restoreMouse(client,restore);}
void NativeYsmUi::diagnostics(std::filesystem::path const& directory, bool debug) {
    std::scoped_lock lock(impl->mutex);
    impl->diagnostics = debug ? paths::diagnostics(directory)/"ui-input-status.json" : std::filesystem::path{};
    impl->touchDiagnostics = debug ? paths::diagnostics(directory)/"ui-touch-status.json" : std::filesystem::path{};

    impl->frameDiagnostics = debug ? paths::diagnostics(directory)/"ui-frame.json" : std::filesystem::path{};
    impl->frameWrite.reset();impl->frameClock.resetWindow();impl->reportedStats=impl->frameStats;
    impl->reportedPreview = uiframe::previewSnapshot(impl->frameStats, *impl->previewWorkerStats, "none", 0);
    if (debug || std::filesystem::exists(paths::config(directory)/"mouse-diagnostics.enable"))
        impl->mouseDiagnostics = paths::diagnostics(directory)/"ui-mouse-status.json";
    else impl->mouseDiagnostics.clear();
}
bool NativeYsmUi::isOpen()const{std::scoped_lock lock(impl->mutex);return impl->ui.isOpen();}
bool NativeYsmUi::showsModels() const {
    std::scoped_lock lock(impl->mutex);
    return impl->ui.currentPage() == YsmUi::Page::Models;
}
bool NativeYsmUi::showsForms() const {
    std::scoped_lock lock(impl->mutex);
    return impl->ui.showsWheelConfig();
}
bool NativeYsmUi::ownsMenuPointer(IClientInstance const& client) const { return impl->mouseCapture.owns(&client); }
bool NativeYsmUi::suppressMouseCapture(IClientInstance const& client){return impl->mouseCapture.suppress(&client);}
void NativeYsmUi::maintainMouse(IClientInstance& client) {
    NativeMenuTouch::retireIfIdle();

    if(impl->mouseCapture.owns(&client)&&client.getMouseGrabbed()) {
        ++impl->releaseRetries;client.releaseMouse();
    }
}
void NativeYsmUi::retireLibraryPreview() {
    std::unique_ptr<Impl::Worker> worker;
    {
        std::scoped_lock lock(impl->mutex);
        ++impl->previewGeneration;
        impl->candidateFrame.reset();
        impl->candidate.reset();
        impl->previewKeyValid = false;
        worker = std::move(impl->previewWorker);
    }
    worker.reset();
}
void NativeYsmUi::beginFrame(){impl->frames.begin();}
bool NativeYsmUi::key(IClientInstance& client,int code,bool down,bool control) {
    bool restore=false,consumed=false;
    {std::scoped_lock lock(impl->mutex);if(!impl->ui.isOpen() && !impl->ui.hudEditing())return false;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        auto const route = down ? ui::ImeTextCapture::instance().route(code, control) : ui::ime::KeyRoute::None;
        if (route == ui::ime::KeyRoute::Ime) return true;
        if (!impl->menuReady && down && ((code >= '1' && code <= '8') || code == VK_PRIOR || code == VK_NEXT)) {
            if (impl->openingKeys.size() < 16) impl->openingKeys.push_back({code, control, shift, alt});
            return true;
        }
        std::string text;
        if (route == ui::ime::KeyRoute::Clipboard) text = clipboardText();
        if (route == ui::ime::KeyRoute::RawText) text = rawKeyText(code);
        consumed=impl->ui.key(code,down,control,std::move(text),shift,alt);
        if(!impl->ui.isOpen() && !impl->ui.hudEditing())restore=impl->closeUi();
    }restoreMouse(&client,restore);return consumed;
}
bool NativeYsmUi::capturingKey() const {
    std::scoped_lock lock(impl->mutex);
    return impl->ui.capturingKey();
}
bool NativeYsmUi::mouse(IClientInstance& client,int button,int value,float x,float y,float dx,float dy) {
    std::unique_lock lock(impl->mutex);

    bool const hudEditing = impl->ui.hudEditing() && !impl->ui.isOpen();
    bool touch = (impl->ui.isOpen() || hudEditing || NativeMenuTouch::waitingForRelease()) && isTouchMessage();
    if (touch) {
        auto pos = GetMessagePos();
        POINT physical{static_cast<short>(LOWORD(pos)),static_cast<short>(HIWORD(pos))};
        if (NativeMenuTouch::alreadyHandled(physical,DWORD(GetMessageTime()))) return true;
    }
    if(button>0&&button<4) {
        if(!value&&impl->gameButtons[button]) {impl->gameButtons[button]=false;return false;}
        if(!impl->ui.isOpen() && !hudEditing) {
            if(!value&&impl->uiButtons[button]){impl->uiButtons[button]=false;return true;}
            impl->gameButtons[button]=value!=0;return false;
        }
        impl->uiButtons[button]=value!=0;
    }
    if(!impl->ui.isOpen() && !hudEditing)return false;
    if (!touch && !impl->mouseDiagnostics.empty()) {
        auto& trace = impl->mouseTrace;
        if (button == 0) {
            ++trace.moves;
            if (dx || dy) ++trace.deltas;
            trace.observe(trace.game,trace.gameChanges,{x,y});
        } else ++trace.buttons;
    }
    if (!impl->menuReady && !hudEditing) return true;
    auto window = foregroundClientWindow();
    if (!window) return true;
    auto gui=client.getGuiData();auto const& size=*gui->mScreenSizeData;
    auto pw=size.clientScreenSize->x,ph=size.clientScreenSize->y;
    std::optional<UiPoint> native;
    if (touch) { impl->promotedTouch = true; impl->reportTouch(); }
    if(auto position=clientPointer(window,touch)){native=position->position;pw=position->width;ph=position->height;}
    std::optional<UiPoint> point;
    if (hudEditing && !touch && native) {

        point=UiPoint{native->x/pw*impl->width,native->y/ph*impl->height};
    }
    if(!point) point= touch ? impl->pointer.contact(native.value_or(UiPoint{x,y}),pw,ph,impl->width,impl->height)
                            : impl->pointer.feed(button,x,y,native,pw,ph,impl->width,impl->height,{dx,dy},impl->forceRelative);
    if(!point)return true;

    const bool traceClick = button == 1 && value && !impl->diagnostics.empty();
    Json before;
    if (traceClick) before = impl->ui.report();
    bool restore=false;

    bool consumed=impl->ui.mouse(button,value,point->x,point->y);
    if(traceClick) {
        try {std::ofstream(impl->diagnostics)<<Json{{"raw",{x,y}},{"pointer",{point->x,point->y}},{"client_pixels",{pw,ph}},{"gui_size",{impl->width,impl->height}},{"window_cursor",native.has_value()},{"hud_editing",hudEditing},{"before",before},{"after",impl->ui.report()}}.dump(2);}catch(std::exception const&){}
    }
    if(!impl->ui.isOpen()) {
        if (impl->ui.hudEditing()) {

            lock.unlock();
            return true;
        }

        restore=impl->closeUi();
    }
    lock.unlock();restoreMouse(&client,restore);return consumed;
}
std::vector<UiCommand> NativeYsmUi::takeCommands(){std::scoped_lock lock(impl->mutex);return impl->ui.takeCommands();}
void NativeYsmUi::render(MinecraftUIRenderContext& context, AnimationRuntime const& animation) {
    std::unique_lock lock(impl->mutex);
    if(impl->retireTexture){impl->clearTexture();impl->clearTextTexture();impl->lastRenderer.reset();++impl->previewGeneration;impl->previewKeyValid=false;impl->retireTexture=false;}
    bool hudOnly = !impl->ui.isOpen();
    if (!hudOnly && !impl->menuReady) return;
    bool portraitOnly = hudOnly && impl->portrait && impl->preview;

    bool hudEditing = hudOnly && impl->ui.hudEditing();
    if (hudOnly && !portraitOnly && !hudEditing && !impl->debugOverlay && !impl->ui.showsLoading()) return;
    if(!impl->frames.claim()){++impl->skippedViews;return;}

    std::optional<uiframe::FrameTimerScope> frameTimer;
    if(!impl->frameDiagnostics.empty())frameTimer.emplace(impl->frameClock);
    IClientInstance& client=context.mClient;
    if(!client.getLocalPlayer()||client.getTopScreenName()!="hud_screen"){
        if (hudOnly) {
            bool restore=false;

            if (impl->ui.hudEditing()) restore=impl->closeUi();
            if (!impl->lastRenderer.expired() || impl->menuFrame || impl->texture) {
                ++impl->previewGeneration;impl->lastRenderer.reset();impl->clearTexture();impl->clearTextTexture();
                impl->previewKeyValid=false;impl->digestValid=false;impl->previewStatic=false;
            }
            if (restore) { lock.unlock(); restoreMouse(&client,restore); }
            return;
        }
        auto restore=impl->closeUi();lock.unlock();restoreMouse(&client,restore);return;
    }
    auto gui=client.getGuiData();auto const& size=*gui->mScreenSizeData;

    impl->width=size.clientUIScreenSize->x;impl->height=size.clientUIScreenSize->y;
    if(!std::isfinite(impl->width)||!std::isfinite(impl->height)||impl->width<=0||impl->height<=0)return;
    auto rawDensity=std::min(size.clientScreenSize->x/impl->width,size.clientScreenSize->y/impl->height);
    if(std::isfinite(rawDensity)&&rawDensity>0)impl->textDensity=std::clamp(rawDensity,.5f,12.f);

    if (hudEditing && !impl->preview) {
        auto restore=impl->closeUi();
        lock.unlock(); restoreMouse(&client,restore); return;
    }
    if(!hudOnly) {
        auto window = foregroundClientWindow();
        if (window != impl->displayWindow) impl->refreshDisplay(window);
        if (impl->touchWindow && window != impl->touchWindow) {
            impl->pointer.reset();
            impl->ui.cancelPointer();
            NativeMenuTouch::focusLost();
            NativeMenuTouch::close();
            impl->touchWindow = nullptr;
        }
        if (auto position=clientPointer(window)) {

            if (!impl->mouseDiagnostics.empty())
                impl->mouseTrace.observe(impl->mouseTrace.desktop,impl->mouseTrace.desktopChanges,position->position);
            if (!impl->pointer.usesTouch())
                if(auto point=impl->pointer.frame(position->position,position->width,position->height,impl->width,impl->height))
                    impl->ui.mouse(0,0,point->x,point->y);
        }
        if (window && !impl->touchWindow) {
            impl->touchWindow = window;
            NativeMenuTouch::open(window);
        }
        auto& trace = impl->mouseTrace;
        auto now = std::chrono::steady_clock::now();
        if (!impl->mouseDiagnostics.empty() && now >= trace.nextWrite) {
            trace.nextWrite = now + std::chrono::seconds(1);
            std::ofstream(impl->mouseDiagnostics) << Json{{"session",impl->menuSession},{"foreground",window!=nullptr},
                {"game_mouse_grabbed",client.getMouseGrabbed()},{"blocked_recaptures",impl->mouseCapture.blockedCount()},
                {"owns_pointer",impl->mouseCapture.owns(&client)},{"system_cursor_visible",desktopCursorVisible()},{"forced_compatibility",impl->forceRelative},
                {"pointer_source",impl->pointer.source()},{"game_motion_events",trace.moves},{"game_nonzero_deltas",trace.deltas},
                {"game_position_changes",trace.gameChanges},{"desktop_position_changes",trace.desktopChanges},
                {"game_button_events",trace.buttons}}.dump(2);
        }
    }
    UiScene transientScene;
    UiScene const* activeScene=&transientScene;

    if (portraitOnly) {
        auto side = std::min(impl->width, impl->height) * (.08f + .30f * impl->portraitSize);
        UiRect portraitRect{(impl->width - side) * impl->portraitX, (impl->height - side) * impl->portraitY, side, side};

        if (hudEditing) portraitRect = impl->ui.hudRect(impl->width, impl->height);
        transientScene.preview = portraitRect;
        transientScene.previewCamera = PreviewCamera{impl->portraitYaw, 0};
        transientScene.animatePreview = true;
    } else if (!hudOnly) {
        auto const& bar = *gui->mHUDHotbarRectangle;
        impl->ui.setShiftDown((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
        activeScene = &impl->ui.draw(impl->width, impl->height, bar._y0);
        auto touches = NativeMenuTouch::take();
        impl->deliveredTouch |= deliverMenuTouches(touches,impl->ui,impl->pointer,impl->width,impl->height);
        impl->reportTouch();
        if (!impl->ui.isOpen()) {
            auto restore = impl->closeUi();
            lock.unlock(); restoreMouse(&client,restore); return;
        }
        if (!touches.empty()) activeScene = &impl->ui.draw(impl->width,impl->height,bar._y0);
    }
    if (hudEditing) {

        if (auto window=foregroundClientWindow())
            if (auto position=clientPointer(window)) {
                float const guiX=position->position.x/position->width*impl->width;
                float const guiY=position->position.y/position->height*impl->height;
                impl->ui.mouse(0,0,guiX,guiY);
            }

        auto const& hudScene=impl->ui.draw(impl->width,impl->height);
        transientScene.paint.assign(hudScene.paint.begin(), hudScene.paint.begin() + std::min(hudScene.overlayStart, hudScene.paint.size()));

    }
    if (hudOnly && impl->debugOverlay) {
        auto lines = animation.debugLines();
        if (!lines.empty()) {
            float panelWidth = std::min(180.0f, std::max(0.0f, impl->width - 12));
            transientScene.paint.push_back({{6,6,panelWidth,6 + 12.0f * lines.size()},0xdf15352d,{},1,false,4});
            for (std::size_t row = 0; row < lines.size(); ++row)
                transientScene.paint.push_back({{12,10 + 12.0f * row,panelWidth - 10,12},0xffe6f5eb,std::move(lines[row]),.88f});
        }
    }

    transientScene.overlayStart=transientScene.paint.size();
    if (hudOnly) impl->ui.drawLoadingOverlay(transientScene, impl->width, impl->height);
    auto const& scene=*activeScene;

    bool sceneChanged=impl->sceneGate.changed(scene.revision,hudOnly);
    if(sceneChanged)++impl->frameStats.sceneChanges;
    auto split=std::min(scene.overlayStart,scene.paint.size());
    auto mainPaint = std::span<UiPaint const>(scene.paint).first(split);
    auto shapeKey = sceneChanged ? uiShapeKey(mainPaint) : impl->shapeKey;
    if(sceneChanged){++impl->frameStats.paintScans;impl->frameStats.paintItemsScanned+=mainPaint.size();}
    if (shapeKey != impl->shapeKey) {
        impl->cachedMainMesh = buildUiMesh(mainPaint);
        impl->shapeKey = shapeKey;
        ++impl->frameStats.meshBuilds;
    } else ++impl->frameStats.meshCacheHits;
    auto const& mainMesh=impl->cachedMainMesh;

    impl->cursorMesh.clear();
    bool const showCursor = !hudOnly && foregroundClientWindow() && impl->pointer.needsSoftwareCursor(desktopCursorVisible());
    if (showCursor) {
        appendUiMesh(scene.cursor,impl->cursorMesh);
        ++impl->frameStats.cursorBuilds;
    }

    context.saveCurrentClippingRectangle();context.setFullClippingRectangle();
    struct RestoreClip {MinecraftUIRenderContext& context;~RestoreClip(){context.restoreSavedClippingRectangle();}} restoreClip{context};
    ScreenContext& screen=context.mScreenContext;
    auto nativeDraws=drawMesh(screen,mainMesh,impl->frameStats);

    if (!hudOnly) {
        auto group = client.getTextureGroup();
        if (!group) {
            if (!impl->imageSlots.empty()) {
                impl->imageSlots.clear();impl->imageResolved.clear();impl->imageSlotsGroup.reset();
            }
        } else {
            bool const rebuildSlots = sceneChanged || impl->imageSlotsGroup.lock() != group;
            if (rebuildSlots) {
                impl->pruneImageTextures();
                uiframe::collectImageSlots(scene.paint, impl->imageSlots);
                impl->imageResolved.assign(impl->imageSlots.size(), {});
                impl->cardSlotAt.assign(scene.paint.size(), -1);
                for (std::size_t i = 0; i < scene.cardFrames.size(); ++i)
                    impl->cardSlotAt.at(scene.cardFrames[i].paintIndex) = static_cast<int>(i);
                impl->imageSlotsGroup = group;
                ++impl->frameStats.paintScans;impl->frameStats.paintItemsScanned+=scene.paint.size();
            }
            bool useCardAtlas=false;
            try { useCardAtlas=impl->prepareCardAtlas(scene,group,rebuildSlots || scene.cardFrameRevision!=impl->drawnCardRevision); }
            catch (std::exception const&) { Impl::releaseImage(impl->cardAtlas); }
            auto const catalogPage = impl->ui.currentPage() == YsmUi::Page::Models;
            auto const sampleCatalog = catalogPage && !impl->frameDiagnostics.empty() &&
                impl->catalogImageReport.due(std::chrono::steady_clock::now());
            Json catalogImages = sampleCatalog ? Json::array() : Json{};
            BedrockTextureData const* pendingTexture = nullptr;
            HashedString const material("ui_textured_and_glcolor");

            auto flushBatch = [&] {
                if (!pendingTexture) return;
                context.flushImages(mce::Color(255, 255, 255), 1.f, material);
                ++impl->frameStats.imageFlushes;
                pendingTexture = nullptr;
            };
            for (std::size_t slot = 0; slot < impl->imageSlots.size(); ++slot) {
                std::size_t const index = impl->imageSlots[slot].paint;

                if (index >= scene.paint.size()) continue;
                auto const& paint = scene.paint[index];
                if (!paint.isImage()) continue;
                auto& resolved = impl->imageResolved[slot];

                // Bedrock binds one texture per flush; uploading a new image can also change that binding.
                int cardSlot = impl->cardSlotAt[index];
                if (cardSlot >= 0 && useCardAtlas) {
                    bool tile = bool(scene.cardFrames[cardSlot].tiles);
                    unsigned cols = tile ? 2 : 5;
                    auto const& uv = paint.uv;
                    float yScale = tile ? 1.f : 180.f / 140.f;
                    auto const& texture = impl->cardAtlas.texture;
                    if (pendingTexture != texture.get()) flushBatch();
                    context.drawImage(*texture->mClientTexture, {paint.rect.x, paint.rect.y},
                                      {paint.rect.w, paint.rect.h},
                                      {(cardSlot % cols + uv[0]) / cols, (cardSlot / cols + uv[1] * yScale) / 2},
                                      {(uv[2] - uv[0]) / cols, (uv[3] - uv[1]) * yScale / 2}, false);
                    ++impl->frameStats.imageDraws;
                    pendingTexture = texture.get();
                    if (sampleCatalog)
                        catalogImages.push_back({{"path", paint.image->path},
                                                 {"size", {paint.image->width, paint.image->height}},
                                                 {"rect", {paint.rect.x, paint.rect.y, paint.rect.w, paint.rect.h}},
                                                 {"submitted", true}});
                    continue;
                }
                bool frameChanged = cardSlot < 0 || rebuildSlots || scene.cardFrameRevision != impl->drawnCardRevision;
                auto const& entry = cardSlot >= 0 ? impl->cardTextures.at(cardSlot) : impl->imageTextures[paint.image.get()];
                if (!resolved.texture || resolved.texture != entry.texture || (frameChanged && resolved.image != paint.image) || !Impl::liveImage(entry, group)) {
                    flushBatch();
                    resolved = {paint.image, impl->resolveImageTexture(paint.image, group, cardSlot)};
                } else ++impl->frameStats.imageCacheHits;
                auto const ready = resolved.texture &&
                    resolved.texture->mTextureDescription->mWidth == paint.image->width &&
                    resolved.texture->mTextureDescription->mHeight == paint.image->height;
                if (sampleCatalog)
                    catalogImages.push_back({{"path", paint.image->path}, {"size", {paint.image->width, paint.image->height}},
                        {"rect", {paint.rect.x, paint.rect.y, paint.rect.w, paint.rect.h}}, {"submitted", ready}});
                if (!ready) {
                    if (pendingTexture == resolved.texture.get()) flushBatch();
                    resolved.texture.reset();
                    continue;
                }
                if (pendingTexture != resolved.texture.get()) flushBatch();

                auto const& uv = paint.uv;
                context.drawImage(*resolved.texture->mClientTexture, {paint.rect.x, paint.rect.y},
                    {paint.rect.w, paint.rect.h}, {uv[0], uv[1]}, {uv[2] - uv[0], uv[3] - uv[1]}, false);
                ++impl->frameStats.imageDraws;
                pendingTexture = resolved.texture.get();
            }
            flushBatch();
            impl->drawnCardRevision = scene.cardFrameRevision;
            if (sampleCatalog) {
                auto const file = impl->frameDiagnostics.parent_path() / "ui-catalog-images.json";
                std::ofstream(file) << Json{{"session", impl->menuSession}, {"scene_revision", scene.revision},
                    {"images", std::move(catalogImages)}}.dump(2);
            }
        }
    }

    bool const modelsPage = !hudOnly && impl->ui.currentPage() == YsmUi::Page::Models;
    if (modelsPage || (!hudOnly && impl->ui.currentPage() == YsmUi::Page::Textures))
        UiCardAnimator::instance().notifyFrame();
    auto const renderer = scene.libraryPreview ? impl->candidate : impl->preview;
    auto textureIndex = scene.previewTexture.value_or(scene.libraryPreview ? impl->candidateTexture : impl->textureIndex);
    std::string_view previewBackend = "none";
    bool previewDrewThisFrame = false;

    impl->cardPreviewSlotsLast = 0;
    if (scene.preview && renderer && std::isfinite(scene.preview->x) && std::isfinite(scene.preview->y) &&
        scene.preview->w > 1.f && scene.preview->h > 1.f) {
        auto const now = std::chrono::steady_clock::now();

        bool degraded = impl->failedRenderer.lock() == renderer && impl->failedTexture == textureIndex;
        bool nativeAvailable = !hudOnly && impl->nativeEnabled && !degraded;
        bool liveMode = portraitOnly || scene.livePlayerPreview;
        auto& cadence = portraitOnly ? impl->portraitCadence : impl->menuCadence;

        float frameWidth = std::max(scene.preview->w, 1.f);
        float frameHeight = std::max(scene.preview->h, 1.f);
        float frameAspect = frameWidth / frameHeight;
        auto longPixels = static_cast<unsigned>(std::clamp(
            std::ceil(std::max(frameWidth, frameHeight) * impl->textDensity / 32.f) * 32.f,
            224.f, static_cast<float>(previewLimit(impl->previewQuality))));
        auto alignShort = [](float pixels) {
            return static_cast<unsigned>(std::clamp<long>(std::lround(pixels / 8.f) * 8, 64, 1024));
        };
        unsigned nativeWidth = frameWidth >= frameHeight ? longPixels : alignShort(longPixels * frameAspect);
        auto nativePixels = frameWidth >= frameHeight ? alignShort(longPixels / frameAspect) : longPixels;
        if (modelsPage) {

            unsigned const boxHeight = static_cast<unsigned>(ui::javaPreviewBoxHeight);
            unsigned const rasterScale = std::max(1u, (longPixels + boxHeight / 2) / boxHeight);
            nativeWidth = static_cast<unsigned>(ui::javaPreviewBoxWidth) * rasterScale;
            nativePixels = boxHeight * rasterScale;
        }
        bool frameRasterChanged = impl->previewTargetWidth && (impl->previewTargetWidth != nativeWidth || impl->previewTargetHeight != nativePixels);
        impl->previewTargetWidth = nativeWidth;
        impl->previewTargetHeight = nativePixels;
        auto pixels = nativeAvailable ? nativePixels : 0u;

        impl->previewPixels = nativeAvailable ? nativePixels : static_cast<unsigned>(ModelPreview::BodyFramePixels);
        if (degraded && impl->retryCountdown > 0) --impl->retryCountdown;

        bool textureGroupMismatch = !nativeAvailable && impl->texture && impl->group.lock() != client.getTextureGroup();
        uiframe::PreviewKey key{renderer.get(), scene.previewClip, textureIndex, scene.previewCamera,
            pixels, nativeAvailable, liveMode, scene.libraryPreview, scene.animatePreview, textureGroupMismatch};
        bool identityChanged = !impl->previewKeyValid || !impl->previewKey.sameIdentity(key);

        bool viewChanged = !impl->previewKeyValid || !impl->previewKey.sameView(key) || frameRasterChanged;
        impl->previewKey = key;
        impl->previewKeyValid = true;
        if (identityChanged) {
            ++impl->previewGeneration;
            impl->clearTexture();
            impl->primeCandidate = true;
            impl->previewStarted = now;
            cadence.reset();
            impl->lastRenderer = renderer;
            impl->failedBitmapRenderer.reset();
            impl->digestValid = false;
            impl->digestStableFrames = 0;
            impl->previewStatic = false;
            impl->staticProbeIssued = false;
            impl->staticFallbackFailed = false;
            impl->thumbnailTried = false;
            impl->staticFromThumbnail = false;
            impl->firstFrameArmed = true;
            impl->previewRequestedAt = now;

            impl->previewModelPixels = 0;
            impl->previewModelBBox = {};
            impl->previewRtWidth = 0;
            impl->previewRtHeight = 0;
            ++impl->frameStats.previewKeyChanges;
            if (!degraded) { impl->nativeFailures = 0; impl->retryBackoff = 3; impl->retryCountdown = 0; }
        }
        auto fail = [&](std::exception const& error, bool wasNative) {
            impl->nativeFailure = error.what();
            ++impl->previewGeneration;
            if (!wasNative) {

                impl->failedBitmapRenderer = renderer;
                impl->staticFallbackFailed = true;
                return;
            }

            bool firstFailure = !degraded;
            impl->failedRenderer = renderer;
            impl->failedTexture = textureIndex;
            impl->nativeFailures = std::min(impl->nativeFailures + 1, 8u);
            impl->retryBackoff = std::min(3u << (impl->nativeFailures - 1), kPreviewRetryCapFrames);
            impl->retryCountdown = impl->retryBackoff;
            impl->digestValid = false;
            impl->digestStableFrames = 0;
            impl->previewStatic = false;
            if (firstFailure) {
                if (impl->menuFrame && impl->menuFrame->native) impl->menuFrame.reset();
                impl->previewKeyValid = false;
                impl->staticProbeIssued = false;
                impl->staticFallbackFailed = false;
                impl->thumbnailTried = false;
                impl->staticFromThumbnail = false;
            }
        };

        if (impl->candidateFrame && impl->candidateFrame->pixels.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto completed = std::move(*impl->candidateFrame);
            impl->candidateFrame.reset();
            if (completed.generation == impl->previewGeneration) {
                try {
                    auto frame = completed.pixels.get();
                    ++impl->frameStats.previewCompleted;
                    impl->nativeFailure.clear();
                    bool recovered = completed.retry && frame.native;
                    if (recovered) {
                        impl->failedRenderer.reset();
                        impl->failedTexture = 0;
                        impl->nativeFailures = 0;
                        impl->retryBackoff = 3;
                        impl->retryCountdown = 0;
                        impl->staticFallbackFailed = false;
                        impl->thumbnailTried = false;
                        impl->staticFromThumbnail = false;

                        impl->previewKey.native = true;
                        impl->previewKey.pixels = nativePixels;
                        impl->previewKey.textureGroupMismatch = false;
                        ++impl->frameStats.previewRecoveries;
                    }
                    bool keyStillCurrent = completed.key == impl->displayedKey;
                    bool sameDigest = !recovered && frame.native && impl->digestValid && frame.poseDigest != 0 &&
                        frame.poseDigest == impl->displayedDigest && keyStillCurrent;
                    if (sameDigest) {

                        ++impl->frameStats.previewDigestSkips;
                        impl->digestStableFrames = std::min(impl->digestStableFrames + 1, 1000u);
                        if (impl->digestStableFrames >= kPreviewStaticConfirmFrames && !scene.animatePreview)
                            impl->previewStatic = true;
                    } else {
                        bool digestChanged = !impl->digestValid || frame.poseDigest != impl->displayedDigest;
                        // 身体位图、握点、持物快照必须整帧一起换入：位图上传失败时保持上一帧的
                        // 完整配对，否则会拿旧位图配新握点，朝向/位置都来自不同帧。
                        bool bodyReady = frame.native;
                        if (!frame.native) {
                            bodyReady = impl->uploadPreview(client, frame.bitmap);
                            if (bodyReady) impl->staticFromThumbnail = false;
                            else impl->primeCandidate = true;
                        }
                        if (bodyReady) {
                            impl->displayedPortraitItems = std::move(completed.portraitItems);
                            impl->displayedPortraitGrips = std::move(frame.portraitGrips);
                            impl->menuFrame = std::move(frame);

                            impl->previewRtWidth = impl->menuFrame->rtWidth;
                            impl->previewRtHeight = impl->menuFrame->rtHeight;
                            impl->previewModelPixels = impl->menuFrame->modelPixels;
                            impl->previewModelBBox = impl->menuFrame->modelBBox;
                            ++impl->meshRevision;
                            impl->displayedKey = completed.key;
                            if (impl->menuFrame->poseDigest) {
                                impl->displayedDigest = impl->menuFrame->poseDigest;
                                impl->digestValid = true;
                            }
                            impl->digestStableFrames = 0;
                            if (digestChanged) ++impl->frameStats.previewPoseChanges;
                        }
                    }
                } catch (std::exception const& error) { fail(error, completed.native); }
            }
        }

        bool animateDrive = scene.animatePreview && !degraded;
        bool needsFrame = impl->primeCandidate || identityChanged || viewChanged || animateDrive;
        if (degraded) needsFrame = impl->primeCandidate || identityChanged || viewChanged;

        if (!scene.animatePreview && !degraded && impl->digestValid && !impl->previewStatic && !impl->staticProbeIssued)
            needsFrame = true;
        bool allowed = degraded ? !impl->staticFallbackFailed
            : nativeAvailable ? true : impl->failedBitmapRenderer.lock() != renderer;
        bool const retryDue = degraded && impl->nativeEnabled && !impl->staticFallbackFailed && impl->retryCountdown == 0;
        auto submitJob = [&](bool jobNative, bool retry) {
            auto pose = liveMode ? animation.previewPose() : nullptr;
            if (liveMode && !pose) return false;
            NativePortraitParrots::Snapshot shoulders;
            PortraitHeldItems portraitItems;
            if (portraitOnly) {
                auto* player = client.getLocalPlayer();
                if (!player) return false;
                shoulders = impl->portraitParrots.get(client, shoulderParrotVariants(*player));
                // 掩码与握点都取自同一份姿态快照：身体位图也用这份姿态渲染。
                portraitItems = capturePortraitHeldItems(*player, animation, pose->bones);
            }
            bool const captureGrips = portraitItems.stacks[0] || portraitItems.stacks[1];
            double const elapsed = std::chrono::duration<double>(now - impl->previewStarted).count();

            auto time = modelsPage ? (impl->firstFrameArmed ? 0.0 : elapsed)
                : scene.animatePreview && !degraded ? .12 + elapsed : .12;
            auto jobWidth = jobNative || modelsPage ? nativeWidth : 0u;
            auto jobHeight = jobNative || modelsPage ? nativePixels : 0u;
            auto jobAspect = frameAspect;
            if (!impl->previewWorker) impl->previewWorker = std::make_unique<Impl::Worker>();
            auto workerStats = impl->previewWorkerStats;
            auto work = impl->previewWorker->submit([renderer, clip=scene.previewClip, camera=scene.previewCamera,
                textureIndex, time, jobNative, pose=std::move(pose), shoulders=std::move(shoulders), jobWidth, jobHeight, jobAspect,
                scanBounds=!impl->frameDiagnostics.empty() || !impl->diagnostics.empty(), prime=impl->primeCandidate, workerStats, menuPreview=!liveMode, modelsPage, captureGrips](std::unique_ptr<PreviewDepthRenderer>& gpu) -> Impl::PreviewWorkerFrame {
                auto const jobStart = std::chrono::steady_clock::now();
                Impl::PreviewWorkerFrame frame;
                frame.native = jobNative;
                if (jobNative) {
                    if (!modelsPage && prime && !pose) renderer->samplePose(clip, 0, textureIndex);
                    if (!gpu) gpu = std::make_unique<PreviewDepthRenderer>();
                    auto const meshStart = std::chrono::steady_clock::now();
                    PreviewRigDraw draw;
                    PreviewMesh mesh;
                    if (!pose) {
                        draw = modelsPage ? renderer->libraryRigDraw(clip, time, camera, textureIndex)
                                          : renderer->frameRigDraw(clip, time, camera, textureIndex, jobAspect,
                                                                   menuPreview);
                        frame.vertices = draw.geometry->vertices.size();
                    } else {
                        mesh = renderer->meshInFrame(clip, time, camera, textureIndex, jobAspect, pose.get());
                        if (menuPreview) ui::applyJavaPreviewFraming(mesh, camera.zoom);
                        frame.vertices = mesh.vertices.size();
                    }
                    workerStats->mesh(elapsedUs(meshStart));
                    frame.poseDigest = pose ? ModelPreview::poseDigest(pose->bones, pose->visuals) : renderer->sampledPoseDigest();
                    auto const offscreenStart = std::chrono::steady_clock::now();
                    frame.bitmap = pose ? gpu->render(mesh,jobWidth,jobHeight) : gpu->renderRigged(draw,jobWidth,jobHeight);
                    workerStats->offscreen(elapsedUs(offscreenStart));
                } else {
                    auto const rasterStart = std::chrono::steady_clock::now();

                    frame.bitmap = modelsPage ? renderer->renderInLibrary(clip, time, camera, textureIndex, jobWidth, jobHeight)
                        : renderer->render(clip, time, camera, textureIndex, false, pose.get(), shoulders.view(),
                            captureGrips ? &frame.portraitGrips : nullptr);
                    workerStats->software(elapsedUs(rasterStart));

                }

                frame.rtWidth = static_cast<unsigned>(frame.bitmap.width);
                frame.rtHeight = static_cast<unsigned>(frame.bitmap.height);
                int minX = static_cast<int>(frame.bitmap.width), minY = static_cast<int>(frame.bitmap.height), maxX = -1, maxY = -1;
                if (scanBounds) for (std::size_t y = 0; y < frame.bitmap.height; ++y) {
                    for (std::size_t x = 0; x < frame.bitmap.width; ++x) {
                        if (!frame.bitmap.rgba[(y * frame.bitmap.width + x) * 4 + 3]) continue;
                        ++frame.modelPixels;
                        minX = std::min(minX, static_cast<int>(x));
                        maxX = std::max(maxX, static_cast<int>(x));
                        minY = std::min(minY, static_cast<int>(y));
                        maxY = std::max(maxY, static_cast<int>(y));
                    }
                }
                if (!scanBounds && captureGrips) {
                    for (size_t a=3;a<frame.bitmap.rgba.size();a+=4)
                        if (frame.bitmap.rgba[a]) { frame.modelPixels=1; break; }
                }
                if (maxX >= 0) frame.modelBBox = {minX, minY, maxX + 1, maxY + 1};
                workerStats->busy(elapsedUs(jobStart));
                return frame;
            });
            impl->candidateFrame.emplace(Impl::CandidateFrame{
                impl->previewGeneration, jobNative, retry, key, std::move(work), std::move(portraitItems)});
            cadence.submitted(now);
            return true;
        };
        if (!impl->candidateFrame) {
            if (retryDue) {
                if (submitJob(true, true)) {
                    ++impl->frameStats.previewNativeRetries;
                    impl->retryCountdown = impl->retryBackoff;
                }
            } else if (allowed && needsFrame && (impl->primeCandidate || (!portraitOnly && cadence.rate() >= impl->displayHz) || cadence.due(now))) {
                bool const probe = !identityChanged && !viewChanged && !impl->primeCandidate && !animateDrive &&
                    !scene.animatePreview && impl->digestValid && !impl->previewStatic && !impl->staticProbeIssued;
                if (submitJob(nativeAvailable, false)) {
                    ++impl->frameStats.previewSubmits;
                    impl->primeCandidate = false;
                    if (probe) impl->staticProbeIssued = true;
                }
            } else if (allowed && needsFrame) {
                ++impl->frameStats.previewCadenceSkips;
            } else if (allowed && impl->previewStatic) {
                ++impl->frameStats.previewStaticSkips;
            }
        }

        if (!modelsPage && degraded && impl->staticFallbackFailed && !impl->texture && !impl->thumbnailTried) {
            impl->thumbnailTried = true;
            if (auto thumbnail = renderer->thumbnail(); thumbnail && !thumbnail->rgba.empty())
                impl->staticFromThumbnail = impl->uploadPreview(client, *thumbnail);
        }

        struct FullClip {
            MinecraftUIRenderContext& context;
            ~FullClip() { context.setFullClippingRectangle(); }
        };
        auto drawStaticPreview = [&](UiRect const& r) {
            auto textureWidth = static_cast<float>(impl->texture->mTextureDescription->mWidth);
            auto textureHeight = static_cast<float>(impl->texture->mTextureDescription->mHeight);
            if (!(textureWidth > 0 && textureHeight > 0)) return false;
            auto fit = std::min(r.w / textureWidth, r.h / textureHeight);
            auto drawWidth = textureWidth * fit, drawHeight = textureHeight * fit;
            UiRect const bitmapRect{r.x + (r.w - drawWidth) / 2, r.y + (r.h - drawHeight) / 2, drawWidth, drawHeight};
            context.drawImage(*impl->texture->mClientTexture, {bitmapRect.x, bitmapRect.y}, {bitmapRect.w, bitmapRect.h},
                {0, 0}, {1, 1}, false);
            context.flushImages(mce::Color(255,255,255),1.f,HashedString("ui_textured_and_glcolor"));
            if (portraitOnly && impl->menuFrame && !impl->staticFromThumbnail && impl->menuFrame->modelPixels) {
                try {
                    impl->frameStats.previewDraws += drawPortraitHeldItems(context, bitmapRect,
                        impl->displayedPortraitGrips, impl->displayedPortraitItems);
                } catch (std::exception const& error) {

                    impl->nativeFailure = error.what();
                }
            }
            return true;
        };
        if (nativeAvailable && impl->menuFrame) {
            try {
                context.setClippingRectangle(clipArea(*scene.preview));
                FullClip clipped{context};
                auto stats = impl->nativePreview.draw(context, *scene.preview, *impl->menuFrame, impl->meshRevision);
                previewBackend = "native_depth_preview";
                impl->frameStats.previewDraws += stats.draws;
                impl->frameStats.previewFlushes += stats.flushes;
                impl->frameStats.imageFlushes += stats.flushes;
                impl->frameStats.previewUploadCount += stats.uploads;
                impl->frameStats.previewUploadBytes += stats.uploadBytes;
                impl->frameStats.previewUploadUs += stats.uploadUs;
                previewDrewThisFrame = stats.drew;
            } catch (std::exception const& error) { fail(error, true); }
        } else if (!nativeAvailable && impl->texture) {
            previewBackend = degraded ? (impl->staticFromThumbnail ? "thumbnail" : "static") : "bitmap";

            context.setClippingRectangle(clipArea(*scene.preview));
            FullClip clipped{context};
            if (drawStaticPreview(*scene.preview)) {
                ++impl->frameStats.previewDraws;
                ++impl->frameStats.previewFlushes;
                ++impl->frameStats.imageFlushes;
                previewDrewThisFrame = true;
            }
        }

        if (previewDrewThisFrame && impl->firstFrameArmed) {
            impl->firstFrameArmed = false;
            auto const us = elapsedUs(impl->previewRequestedAt);
            impl->frameStats.previewFirstFrameUs += us;
            ++impl->frameStats.previewFirstFrameSamples;
            if (us > impl->frameStats.previewFirstFrameMaxUs) impl->frameStats.previewFirstFrameMaxUs = us;
        } else if (!previewDrewThisFrame && impl->firstFrameArmed) {
            ++impl->frameStats.previewSwitchBlankFrames;
        }
    } else if (!impl->lastRenderer.expired() || impl->menuFrame || impl->texture) {
        ++impl->previewGeneration;
        impl->lastRenderer.reset();
        impl->clearTexture();
        impl->previewKeyValid = false;
        impl->digestValid = false;
        impl->previewStatic = false;
        impl->firstFrameArmed = false;
        impl->previewPixels = 0;

        impl->previewRtWidth = 0;
        impl->previewRtHeight = 0;
        impl->previewModelPixels = 0;
        impl->previewModelBBox = {};
    }
    auto drawUiImage = [&](std::shared_ptr<TextureImage const> const& image, UiRect const& rect) {
        auto group = client.getTextureGroup();
        if (!image || !group) return;
        auto texture = impl->resolveImageTexture(image, group);
        if (!texture || texture->mTextureDescription->mWidth != image->width ||
            texture->mTextureDescription->mHeight != image->height) return;
        context.drawImage(*texture->mClientTexture, {rect.x, rect.y}, {rect.w, rect.h}, {0, 0}, {1, 1}, false);
        context.flushImages(mce::Color(255,255,255), 1.f, HashedString("ui_textured_and_glcolor"));
        ++impl->frameStats.imageFlushes;
    };
    if (scene.previewForeground && scene.preview) drawUiImage(scene.previewForeground, *scene.preview);
    auto textPaint=std::span<UiPaint const>(scene.paint);
    auto textKey=(sceneChanged || impl->lastTextDensity!=impl->textDensity || !impl->textTexture) ? uiTextKey(textPaint,impl->textDensity) : impl->textKey;
    impl->lastTextDensity=impl->textDensity;

    if(sceneChanged){impl->textPresent=uiframe::hasTextItems(textPaint);++impl->frameStats.paintScans;impl->frameStats.paintItemsScanned+=textPaint.size();}
    bool hasText = impl->textPresent;
    bool atlasRebuilt=false;
    if(hasText && (textKey!=impl->textKey||!impl->textTexture||impl->textGroup.lock()!=client.getTextureGroup())) {
        auto atlas=rasterizeUiText(textPaint,impl->textDensity,&impl->textMasks);auto group=client.getTextureGroup();
        if(group) {
            auto makeImage = [&] {
                mce::Image image(atlas.image.width,atlas.image.height,1,mce::ImageFormat::RGBA8Unorm,mce::ImageUsage::Data);
                image.resizeImageBytesToFitImageDescription();std::memcpy(image.mImageBytes.data(),atlas.image.rgba.data(),atlas.image.rgba.size());image.mAlphaUsage=mce::AlphaUsage::Transparent;
                return cg::ImageBuffer(std::move(image));
            };

            auto location=std::make_unique<ResourceLocation>(Core::PathView("textures/ysm_ui/type_"+std::to_string(++impl->imageId)));
            auto texture=group->uploadTexture(*location,makeImage()).mBedrockTextureData;
            if (texture && texture->mIsMissingTexture==IsMissingTexture::No) {
                impl->retireTextTexture();
                impl->textTexture=std::move(texture);impl->textLocation=std::move(location);impl->textGroup=group;
                std::vector<unsigned char>().swap(atlas.image.rgba);
                impl->textAtlas=std::move(atlas);impl->textKey=textKey;
                ++impl->frameStats.atlasBuilds;++impl->frameStats.atlasUploads;atlasRebuilt=true;
            } else {
                group->unloadTexture(*location,false);

                impl->sceneGate.invalidate();
            }
        }
    }
    if(hasText && impl->textTexture && impl->textKey==textKey && impl->textGroup.lock()==client.getTextureGroup()) {
        auto drawTextLayer = [&](bool overlay) {
        for(auto const& q:impl->textAtlas.quads) if(q.overlay == overlay) context.drawImage(*impl->textTexture->mClientTexture,{q.rect.x,q.rect.y},{q.rect.w,q.rect.h},{q.uv[0],q.uv[1]},{q.uv[2],q.uv[3]},false);
        context.flushImages(mce::Color(255,255,255),1.f,HashedString("ui_textured_and_glcolor"));
        ++impl->frameStats.imageFlushes;
        };
        drawTextLayer(false);
        if (split < scene.paint.size()) {
            auto mesh = buildUiMesh(textPaint.subspan(split));
            nativeDraws += drawMesh(screen, mesh, impl->frameStats);
            drawTextLayer(true);
        }
        impl->frameStats.textQuads+=impl->textAtlas.quads.size();
        if(!atlasRebuilt)++impl->frameStats.atlasCacheHits;
    }
    if (showCursor && !scene.cursor.empty()) drawUiImage(scene.cursor.front().image, scene.cursor.front().rect);
    nativeDraws+=drawMesh(screen,impl->cursorMesh,impl->frameStats);++impl->renderedFrames;++impl->frameStats.frames;

    frameTimer.reset();
    auto now=std::chrono::steady_clock::now();
    if(now-impl->reportAt>std::chrono::seconds(1)&&!impl->diagnostics.empty()) {
        try {auto path=impl->diagnostics.parent_path()/"ui-render-status.json";
            std::ofstream(path)<<Json{{"frames",impl->renderedFrames},{"duplicate_views_skipped",impl->skippedViews},{"shape_draw_calls",nativeDraws},
                {"live_player_preview",scene.livePlayerPreview || portraitOnly},{"portrait_target_fps",impl->portraitCadence.rate()},{"menu_target_fps",impl->menuCadence.rate()},{"preview_job_pending",impl->candidateFrame.has_value()},{"preview_frames_completed",impl->meshRevision},{"preview_backend",previewBackend},{"preview_vertices",impl->menuFrame ? impl->menuFrame->vertices : 0},
                {"preview_rt",{impl->previewRtWidth,impl->previewRtHeight}},{"preview_model_pixels",impl->previewModelPixels},{"preview_model_bbox",{impl->previewModelBBox[0],impl->previewModelBBox[1],impl->previewModelBBox[2],impl->previewModelBBox[3]}},
                {"native_preview_error",impl->nativeFailure},{"portrait_shoulders", impl->portraitParrots.report()}, {"mouse_grabbed",client.getMouseGrabbed()},{"menu_owns_mouse",impl->mouseCapture.owns(&client)},
                {"game_capture_requests_blocked",impl->mouseCapture.blockedCount()},{"release_retries",impl->releaseRetries.load()},
                {"menu_pointer_source",impl->pointer.source()},
                {"text_pixel_density",impl->textDensity},{"text_atlas_pixels",{impl->textAtlas.image.width,impl->textAtlas.image.height}},
                {"card_preview_draws",impl->cardPreviewDraws},{"card_preview_slots",impl->cardPreviewSlotsLast},
                {"vertices",mainMesh.size()+impl->cursorMesh.size()},{"legacy_rectangle_calls",0},{"gui_size",{impl->width,impl->height}},{"ui",impl->ui.report()}}.dump(2);
        }catch(std::exception const&){}impl->reportAt=now;
    }

    if(!impl->frameDiagnostics.empty()&&impl->frameWrite.due(now)) {
        auto const window=impl->frameStats.minus(impl->reportedStats);
        try {
            Json report{{"session",impl->menuSession}, {"card_animator", UiCardAnimator::instance().diagnostics()},
                {"card_atlas_uploads",impl->cardAtlasUploads},{"card_atlas_upload_us",impl->cardAtlasUploadUs},
                {"totals",{{"frames",impl->frameStats.frames},{"scene_changes",impl->frameStats.sceneChanges},
                    {"mesh_rebuilds",impl->frameStats.meshBuilds},{"mesh_cache_hits",impl->frameStats.meshCacheHits},
                    {"atlas_rebuilds",impl->frameStats.atlasBuilds},{"atlas_uploads",impl->frameStats.atlasUploads},
                    {"atlas_cache_hits",impl->frameStats.atlasCacheHits},
                    {"image_uploads",impl->frameStats.imageUploads},{"image_cache_hits",impl->frameStats.imageCacheHits},
                    {"image_draws",impl->frameStats.imageDraws},{"text_quads",impl->frameStats.textQuads},
                    {"mesh_vertex_calls",impl->frameStats.meshVertexCalls},{"mesh_color_calls",impl->frameStats.meshColorCalls},
                    {"paint_scans",impl->frameStats.paintScans},{"paint_items_scanned",impl->frameStats.paintItemsScanned},
                    {"cursor_rebuilds",impl->frameStats.cursorBuilds}}},
                {"window",{{"frames",window.frames},{"scene_changes",window.sceneChanges},
                    {"mesh_rebuilds",window.meshBuilds},{"mesh_cache_hits",window.meshCacheHits},
                    {"atlas_rebuilds",window.atlasBuilds},{"atlas_uploads",window.atlasUploads},
                    {"atlas_cache_hits",window.atlasCacheHits},
                    {"image_uploads",window.imageUploads},{"image_cache_hits",window.imageCacheHits},
                    {"image_draws",window.imageDraws},{"text_quads",window.textQuads},
                    {"mesh_vertex_calls",window.meshVertexCalls},{"mesh_color_calls",window.meshColorCalls},
                    {"paint_scans",window.paintScans},{"paint_items_scanned",window.paintItemsScanned},
                    {"cursor_rebuilds",window.cursorBuilds}}},
                {"frame_us",{{"last",impl->frameClock.lastUs()},{"avg",impl->frameClock.windowAverageUs()},
                    {"max",impl->frameClock.windowMaxUs()},{"samples",impl->frameClock.windowFrames()}}},
                {"scene_revision",scene.revision},{"hud_only",hudOnly},{"text_present",hasText},
                {"image_slots",impl->imageSlots.size()},{"mesh_vertices",mainMesh.size()+impl->cursorMesh.size()},
                {"text_atlas_pixels",{impl->textAtlas.image.width,impl->textAtlas.image.height}},
                {"write_interval_seconds",1}};

            auto const previewTotals = uiframe::previewSnapshot(impl->frameStats, *impl->previewWorkerStats,
                std::string(previewBackend), impl->previewPixels);
            auto const previewDelta = uiframe::previewWindow(previewTotals, impl->reportedPreview);
            for (auto& [name, value] : uiframe::previewJson(previewTotals).items()) report[name] = std::move(value);
            report["preview_window"] = uiframe::previewWindowJson(previewDelta);

            report["preview_rt_w"] = impl->previewRtWidth;
            report["preview_rt_h"] = impl->previewRtHeight;
            report["preview_model_pixels"] = impl->previewModelPixels;
            report["preview_model_bbox"] = {impl->previewModelBBox[0], impl->previewModelBBox[1],
                impl->previewModelBBox[2], impl->previewModelBBox[3]};

            report["card_preview"] = Json{{"slots", impl->cardPreviewSlotsLast},
                {"draws", impl->cardPreviewDraws}, {"flushes", impl->cardPreviewFlushes},
                {"skipped", impl->cardPreviewSkipped}, {"offscreen_jobs", 0}, {"texture_uploads", 0}};
            std::ofstream(impl->frameDiagnostics) << report.dump(2);
            impl->reportedPreview = previewTotals;
        }catch(std::exception const&){}
        impl->frameClock.resetWindow();
        impl->reportedStats=impl->frameStats;
    }
}
}
