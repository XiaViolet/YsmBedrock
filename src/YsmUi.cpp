#include "YsmUi.h"
#include "KeyBindings.h"
#include "ModelLocalization.h"
#include "mod/ModSettings.h"
#include "ui/UiCatalogWorker.h"
#include "ui/UiImeInput.h"
#include "ui/UiRuntime.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace ysm {
using namespace ui::actions;

Json YsmUi::defaultSettings() { return {{"sound_volume",100},{"disable_self_model",false},{"disable_self_hands",false},
    {"disable_projectile_model",false},{"disable_vehicle_model",false},{"print_animation_roulette_msg",true},

    {"disable_other_model",false},{"disable_other_models",false},
    {"disable_player_render",false},{"disable_external_first_person_anim",false},
    {"disable_loading_state_screen",false},{"use_compatibility_renderer",false},

    {"loading_state_position",0},{"hud_loading_state_position",0},

    {"catalog_sort",1},{"hud_catalog_sort",1},

    {"ui_scale",ui::uiScaleDefault},{"debug_overlay",false},
    {"movement_lock",false},{"show_hud_avatar",false},{"arke_extra_emissive_layer",false},{"native_menu_preview",true},{"relative_menu_pointer",false},
    {"menu_theme",0},{"preview_quality",1},{"preview_fps",0},{"preview_fps_v2",true},{"hud_fps",60},{"hud_x",12},{"hud_y",82},{"hud_size",40},{"hud_yaw",50},

    {"hud_preview_yaw",50},{"hud_preview_pitch",46},{"hud_preview_zoom",50},{"hud_preview_pan_x",50},{"hud_preview_pan_y",50},{"favorites",Json::array()},
    {"hidden_players",Json::array()},{"show_model_id_first",false},
    {"key_model_menu",KeyBindings::defaultChord(KeyAction::ModelMenu).text()},
    {"key_roulette",KeyBindings::defaultChord(KeyAction::Roulette).text()},
    {"tacz_compat",true},{"tacz_clips",true},{"tacz_arm_pose",true}}; }
void YsmUi::update(UiSnapshot value) {

    ui::setUiScale(value.settings.value("ui_scale", ui::uiScaleDefault));

    value.cardArtGeneration = uiCatalogWorker().version();
    if (value.cardArtGeneration != data.cardArtGeneration) sceneDirty = true;

    {
        bool const active = isOpen() && page == Page::Models && searchFocused;
        auto& ime = ui::ImeTextCapture::instance();
        ime.setActive(active);
        if (active) {
            ime.open();
            auto text = ime.take();
            if (!text.empty() && search.size() + text.size() <= ui::ime::searchBytes) {
                search += text;
                listPage = 0;
                sceneDirty = true;
            }
        }
    }
    if (value == data) return;
    if (!sceneDirty && page!=Page::Download && page!=Page::Forms && page!=Page::Roulette &&
        value.generation==data.generation && value.source==data.source && value.texture==data.texture &&
        value.message==data.message && value.locale==data.locale && value.descriptor==data.descriptor &&
        value.language==data.language && value.catalog==data.catalog && value.settings==data.settings &&
        value.renderer==data.renderer && value.authorAvatars==data.authorAvatars && value.textures==data.textures && value.clips==data.clips && value.browsing==data.browsing &&
        value.browseLoading==data.browseLoading && value.modelsFolder==data.modelsFolder && value.enabled==data.enabled && value.loading==data.loading &&
        value.debugOverlay==data.debugOverlay && value.tacz==data.tacz && value.taczState==data.taczState) {
        data.players=std::move(value.players);data.room=std::move(value.room);data.values=std::move(value.values);return;
    }
    sceneDirty = true;
    if(value.generation!=data.generation || value.source!=data.source) {
        categories={{"",0}};formButton.clear();formPage=textureCardPage=texturePage=previewPage=infoPage=0;candidateTexture.reset();previewClip.clear();
        restorePreviewCamera(); previewArea.reset(); previewDrag.reset();
        wheelConfig.clear(); wheelConfigScroll=wheelConfigMaxScroll=0; wheelConfigHovered=-1;
        if(page==Page::Forms)page=Page::Roulette;

        commands.clear(); hits.clear(); ranges.clear(); dragging.reset(); focusId.clear();
        bindingRoute.clear();
    }
    if (data.browsing != value.browsing || data.browseLoading != value.browseLoading) {
        candidateTexture.reset(); textureCardPage = texturePage = 0; previewClip.clear(); previewPage = 0; restorePreviewCamera(); previewDrag.reset(); hits.clear();
    }
    data=std::move(value);
}
LibraryPreview const* YsmUi::clickedModelCandidate() const {
    if (clickedModelSource.empty() || !data.browseLoading.empty() || !data.browsing ||
        data.browsing->source != clickedModelSource) return nullptr;
    return data.browsing.get();
}
void YsmUi::restorePreviewCamera() { previewCamera = previewCameraFromSettings(data.settings); }
void YsmUi::persistPreviewCamera() {

    auto store = [&](char const* key, int value) {
        auto it = data.settings.find(key);
        if (it != data.settings.end() && it->is_number_integer() && it->get<int>() == value) return;
        data.settings[key] = value;
        command("setting", key, value);
    };
    store("hud_preview_yaw", previewYawSetting(previewCamera.yaw));
    store("hud_preview_pitch", previewPitchSetting(previewCamera.pitch));
    store("hud_preview_zoom", previewZoomSetting(previewCamera.zoom));
    store("hud_preview_pan_x", previewPanSetting(previewCamera.panX));
    store("hud_preview_pan_y", previewPanSetting(previewCamera.panY));
}
void YsmUi::open(bool wheel) {
    hud.active = false; pendingLink.clear();
    sceneDirty = true;
    clickedModelSource.clear();
    candidateTexture.reset();

    ui::ImeTextCapture::instance().open();
    if(!wheel) { currentPack.clear(); parentPages.clear(); } page=wheel?Page::Roulette:Page::Models;wheelHovered=-1;wheelConfigHovered=-1;wheelConfig.clear();wheelConfigScroll=wheelConfigMaxScroll=0;previewClip.clear();restorePreviewCamera();searchFocused=false;hits.clear(); ranges.clear(); dragging.reset(); previewArea.reset(); previewDrag.reset(); previewHovered=false; focusId.clear(); }
void YsmUi::close() {
    UiCardAnimator::instance().show({}, 1);
    pendingLink.clear();
    ui::ImeTextCapture::instance().close();sceneDirty=true;clickedModelSource.clear();page=Page::Closed;searchFocused=false;hits.clear(); ranges.clear(); dragging.reset(); previewArea.reset(); previewDrag.reset(); focusId.clear();bindingRoute.clear();wheelConfig.clear();wheelConfigScroll=wheelConfigMaxScroll=0;wheelConfigHovered=-1;}
bool YsmUi::blocksMovement() const { return isOpen() && !isWheel(); }
std::string YsmUi::local(std::string const& key,std::string fallback) const {return localizedModelText(data.language,data.locale,key,std::move(fallback));}
void YsmUi::command(std::string kind,std::string key,double value,int label,std::string texture) {
    if(!commands.empty() && label<0 && (kind=="form"||kind=="setting") && commands.back().kind==kind && commands.back().key==key && commands.back().label<0)
        commands.back().value=value;
    else if(commands.size()<256)commands.push_back({std::move(kind),std::move(key),value,label,data.generation,std::move(texture)});
}

std::vector<UiCommand> YsmUi::takeCommands() {std::vector<UiCommand> out(commands.begin(),commands.end());commands.clear();return out;}
Json YsmUi::report() const {

    Json hudReport{{"editing",hud.active},{"x",data.settings.value("hud_x",12)},{"y",data.settings.value("hud_y",82)},
        {"size",data.settings.value("hud_size",40)}};
    if(hud.active && hud.viewW>0 && hud.viewH>0) {
        auto const r=hudRect(hud.viewW,hud.viewH);
        hudReport["rect"]={r.x,r.y,r.w,r.h};
    }
    return {{"open",isOpen()},{"page",static_cast<int>(page)},{"source",data.source},{"generation",data.generation},{"category",categories.back().first},{"wheel_page",categories.back().second},{"search",search},{"texture_card_page",textureCardPage},{"animation_page",texturePage},{"form_button",formButton},{"blocks_movement",blocksMovement()},

        {"ui_scale",ui::uiScale()},{"debug_overlay",data.settings.value("debug_overlay",false)},
        {"favorites",data.settings.value("favorites",Json::array())},{"favorites_only",favoritesOnly},

        {"wheel_config",wheelConfig},{"wheel_config_scroll",wheelConfigScroll},
        {"preview_camera",{previewCamera.yaw,previewCamera.pitch,previewCamera.zoom,previewCamera.panX,previewCamera.panY}},
        {"clicked_model_source",clickedModelSource},

        {"card_art",{{"entries",uiCatalogWorker().stats().entries},{"pending",uiCatalogWorker().stats().pending},
                     {"version",uiCatalogWorker().version()}}},
        {"hud",hudReport}};
}

}
