#pragma once
#include "ModelPack.h"
#include "ModelLoadProgress.h"
#include "ModelPreview.h"
#include "Molang.h"
#include "UiIcons.h"
#include "WheelGeometry.h"
#include "ui/UiMetrics.h"
#include "ui/UiRouter.h"
#include "ui/UiScene.h"
#include "ui/UiText.h"
#include "ui/UiWheel.h"
#include <cmath>
#include <cstdint>
#include <deque>

namespace ysm {
namespace ui { struct Context; }

namespace roulette {
inline constexpr float centerX = ui::designWidth / 2.f - 70.f;
inline constexpr float centerY = ui::designHeight / 2.f - 8.f;
inline constexpr float outerMin = 50.f, outerMax = 100.f;
inline constexpr float innerMin = 20.f, innerMax = 50.f;
inline constexpr float configStep = 50.f;
inline constexpr float configWheelStep = 20.f;

inline int slotAt(float dx, float dy) {
    if (dx == 0 && dy == 0) return -1;
    float angle = std::atan2(dy, dx);
    if (angle < 0) angle += 2 * wheelPi;
    float const cell = std::floor(angle / wheelSectorSpan);
    float const local = angle - cell * wheelSectorSpan;
    return local > wheelSectorGap && local < wheelSectorSpan - wheelSectorGap
               ? static_cast<int>(cell) % wheelSectorCount
               : -1;
}
}

class ModelUiBindings {
    struct Form {
        std::string type;
        MolangProgram read, write;
        std::vector<MolangProgram> labels;
        double min = 0, max = 100, step = 1;
    };
    std::map<std::string, Form> forms;
    std::set<std::string> formVariables;
public:
    explicit ModelUiBindings(Json const& descriptor = Json::object());

    std::map<std::string,float> snapshotScalars(MolangContext const&) const;
    bool applyScalars(MolangContext&, std::map<std::string,float> const& previous, std::map<std::string,float> const& next) const;
    Json observe(MolangContext const& context) const;
    bool act(MolangContext& context, std::string const& route, double value, int label = -1) const;
    std::set<std::string> roamingFields() const;

    Json describeForms() const;
};

class YsmUi {
public:

    using Page = ui::PageId;
private:
    struct PreviewDrag { int button; float x, y, side, startX, startY; };
    UiSnapshot data;
    ModelLoadProgress loadingState;
    int loadingPosition = 0;
    std::string loadingLocale;
    Page page = Page::Closed;
    std::vector<ui::Hit> hits;
    std::vector<ui::Range> ranges;
    std::optional<ui::Range> dragging;
    std::optional<UiRect> previewArea;
    std::optional<PreviewDrag> previewDrag;

    bool previewHovered = false;

    struct HudEdit {
        bool active = false;
        int drag = 0, button = 0;
        float grabX = 0, grabY = 0;
        float startX = 0, startY = 0, startSize = 0;
        float viewW = 0, viewH = 0;
        float mouseX = -1, mouseY = -1;
    } hud;
    std::string focusId;
    std::deque<UiCommand> commands;
    std::vector<std::pair<std::string, std::size_t>> categories{{"", 0}};
    std::string formButton, formAction, search, previewClip;

    std::string currentPack;

    std::string bindingRoute;
    bool searchFocused = false, favoritesOnly = false;

    std::string clickedModelSource;
    LibraryPreview const* clickedModelCandidate() const;

    std::size_t catalogSort = 1;
    std::size_t listPage = 0, texturePage = 0, textureCardPage = 0, lastTextureCardPage = 0, formPage = 0, infoPage = 0, previewPage = 0, radioPage = 0;
    std::size_t lastListPage = 0, lastTexturePage = 0;
    static constexpr std::size_t wheelSlots = ui::wheelSlots, maxWheelDepth = ui::maxWheelDepth;
    std::size_t playerPage = 0;
    bool observersOpen = false;
    float mouseX = -1, mouseY = -1;
    std::optional<std::size_t> candidateTexture;
    bool previewGround = true;
    PreviewCamera previewCamera;
    UiRect wheelBounds;
    int wheelHovered = -1;

    std::string wheelConfig;
    float wheelConfigScroll = 0, wheelConfigMaxScroll = 0;
    int wheelConfigHovered = -1;
    bool sceneDirty = true;
    std::uint64_t sceneRevision = 0;
    float cursorX = -2, cursorY = -2;
    float cachedWidth = 0, cachedHeight = 0, cachedHotbar = 0;
    UiScene cachedScene;
    UiScene buildScene(float width, float height, float hotbarTop);

    UiScene hudScene(float width, float height);

    void buildModelsPage(ui::Context& ctx);
    void buildTexturesPage(ui::Context& ctx);
    void buildSettingsPage(ui::Context& ctx);
    void buildOtherSettingsPage(ui::Context& ctx);
    void buildDownloadPage(ui::Context& ctx);
    void buildExtraPlayerConfigPage(ui::Context& ctx);
    void buildOpenModelFolderPage(ui::Context& ctx);
    void buildInfoPage(ui::Context& ctx);
    void buildWheelPage(ui::Context& ctx);

    void buildFormsPage(ui::Context& ctx);
    std::vector<ui::WheelEntry> wheelEntries() const;
    std::string local(std::string const& key, std::string fallback) const;
    void command(std::string kind, std::string key = {}, double value = 0, int label = -1, std::string texture = {});
    void activate(std::string const& id);
    void editWheel(std::size_t slot);
    void chooseWheel(std::size_t slot);
    void back();
    void setRange(ui::Range const& range, double value);

    void restorePreviewCamera();
    void persistPreviewCamera();
public:
    void update(UiSnapshot value);
    void updateLoading(ModelLoadProgress progress, Json const& settings, std::string const& locale);
    bool showsLoading() const { return loadingState.phase != ModelLoadProgress::Idle; }
    void drawLoadingOverlay(UiScene& scene, float width, float height) const;
    void open(bool wheel = false);
    void close();
    bool showsWheelConfig() const { return page == Page::Forms || (page == Page::Roulette && !wheelConfig.empty()); }
    bool isOpen() const { return page != Page::Closed; }
    bool isWheel() const { return page == Page::Roulette || page == Page::Forms; }
    bool blocksMovement() const;

    bool capturingKey() const { return !bindingRoute.empty(); }
    Page currentPage() const { return page; }
    bool key(int virtualKey, bool down, bool control = false, std::string text = {}, bool shift = false,
        bool alt = false);
    bool mouse(int button, int value, float x, float y);

    bool hudEditing() const { return hud.active; }
    UiRect hudRect(float width, float height) const;
    bool hudPointer(int button, int value, float x, float y);
    void cancelPointer();
    UiScene const& draw(float width, float height, float hotbarTop = -1.f);
    std::vector<UiCommand> takeCommands();
    Json report() const;
    static Json defaultSettings();
};
}
