
#include "YsmUi.h"
#include "KeyBindings.h"
#include "ModelLocalization.h"
#include "mod/ModSettings.h"
#include "ui/UiJson.h"
#include "ui/UiImeInput.h"
#include "ui/UiRuntime.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace ysm {
using namespace ui::actions;

std::vector<ui::WheelEntry> YsmUi::wheelEntries() const {
    return ui::wheelEntries(data, categories.back().first);
}
void YsmUi::editWheel(std::size_t slot) {
    auto entries = wheelEntries();
    auto index = categories.back().second * wheelSlots + slot;
    if (index >= entries.size() || entries[index].form.empty()) return;
    auto const& entry = entries[index];
    wheelConfig = entry.form;
    wheelConfigScroll = wheelConfigMaxScroll = 0;
    sceneDirty = true;
}
void YsmUi::chooseWheel(std::size_t slot) {

    wheelConfig.clear(); wheelConfigScroll=wheelConfigMaxScroll=0; wheelConfigHovered=-1;
    auto entries=wheelEntries();auto index=categories.back().second*wheelSlots+slot;if(index>=entries.size())return;
    auto const& e=entries[index];
    if(e.key=="#return"){page=Page::Roulette;formButton.clear();back();return;}
    if(e.key.starts_with('#')) {
        if (categories.size() > maxWheelDepth) return;
        auto id=e.key.substr(1);for(auto const& c:properties(data.descriptor).value("extra_animation_classify",Json::array()))
            if(str(c,"id")==id){categories.emplace_back(id,0);page=Page::Roulette;formButton.clear();hits.clear();focusId.clear();return;}
        return;
    }
    if (!e.form.empty() && std::find(data.clips.begin(),data.clips.end(),e.key)==data.clips.end()) {
        wheelConfig = e.form; sceneDirty = true; return;
    }
    command("extra",e.key);close();
}
void YsmUi::back() {
    if (!pendingLink.empty()) { pendingLink.clear(); focusId.clear(); sceneDirty = true; return; }
    ui::ImeTextCapture::instance().setActive(false);
    searchFocused=false;hits.clear(); ranges.clear(); dragging.reset(); focusId.clear();
    previewArea.reset(); previewDrag.reset(); bindingRoute.clear();
    if(isWheel()) { wheelConfig.clear(); wheelConfigScroll=wheelConfigMaxScroll=0; wheelConfigHovered=-1; }
    if(page==Page::Models && !currentPack.empty()) {
        activate("pack_up"); return;
    }
    if (page == Page::OtherSettings || page == Page::ExtraPlayerConfig) { page = Page::Settings; sceneDirty = true; return; }
    if(page==Page::Forms){page=Page::Roulette;return;}
    if(page==Page::Roulette && categories.size()>1){categories.pop_back();return;}
    if(page==Page::Textures) previewClip.clear();
    if(page!=Page::Models && page!=Page::Roulette){page=Page::Models;return;}
    close();
}
void YsmUi::activate(std::string const& id) {
    dragging.reset();
    previewArea.reset(); previewDrag.reset();
    searchFocused = id == "search";
    auto& ime = ui::ImeTextCapture::instance();
    ime.setActive(searchFocused && page == Page::Models);
    if (searchFocused) {
        ime.open();
        return;
    }
    if (id == "wheel_config_up" || id == "wheel_config_down") {

        float const delta = id == "wheel_config_up" ? -roulette::configStep : roulette::configStep;
        wheelConfigScroll = std::clamp(wheelConfigScroll + delta, 0.f, std::max(0.f, wheelConfigMaxScroll));
        sceneDirty = true;
        return;
    }
    if(id=="close"){close();return;}if(id=="back"){back();return;}
    if(id=="models"){page=Page::Models;currentPack.clear();return;}

    if(id=="library"){page=Page::Models;return;}
    if(id.starts_with("pack:")){
        parentPages[currentPack] = listPage;
        currentPack=id.substr(5); search.clear(); listPage=0; focusId.clear(); sceneDirty=true; return;
    }
    if(id=="pack_up"){
        auto separator=currentPack.find_last_of('/');
        currentPack=separator==std::string::npos?std::string{}:currentPack.substr(0,separator);
        auto saved = parentPages.find(currentPack);
        listPage = saved == parentPages.end() ? 0 : saved->second;
        if (saved != parentPages.end()) parentPages.erase(saved);
        focusId.clear();sceneDirty=true;return;
    }if (id == "textures") {
        textureCardPage = texturePage = 0;
        previewClip = "idle";
        page = Page::Textures;
        return;
    }
    if(id=="info"){page=Page::Info;return;}if(id=="settings"){page=Page::Settings;return;}
    if (id == "other_settings" && page == Page::Settings) {

        hits.clear(); ranges.clear(); focusId.clear(); bindingRoute.clear();
        page = Page::OtherSettings;
        sceneDirty = true;
        return;
    }
    if(id=="cycle:preview_quality"){
        auto value=(std::clamp(static_cast<int>(data.settings.value("preview_quality",1)),0,2)+1)%3;
        data.settings["preview_quality"]=value;command("setting","preview_quality",value);sceneDirty=true;return;
    }
    if(id=="cycle:menu_theme"){
        auto value=(std::clamp(static_cast<int>(data.settings.value("menu_theme",0)),0,3)+1)%4;
        data.settings["menu_theme"]=value;command("setting","menu_theme",value);sceneDirty=true;return;
    }
    if(id=="import_file" || id=="import_folder"){command(id);return;}
    if (id == "hud_edit" && data.enabled && data.settings.value("show_hud_avatar", false)
        && !data.settings.value("disable_player_render", false)) {

        close();
        hud = {};
        hud.active = true;
        return;
    }
    if(id.starts_with("bind:")){bindingRoute=id.substr(5);focusId.clear();sceneDirty=true;return;}
    if(id.starts_with("bindreset:")){
        auto route=id.substr(10);
        auto action=route=="key_roulette"?KeyAction::Roulette:KeyAction::ModelMenu;
        auto chord=KeyBindings::defaultChord(action);
        data.settings[route]=chord.text();
        bindingRoute.clear();
        sceneDirty=true;
        command("binding",route,chord.key,static_cast<int>(chord.modifiers()));
        return;
    }
    if(id.starts_with("theme:") || id.starts_with("quality:")) {
        bool theme=id.starts_with("theme:"); auto key=theme?"menu_theme":"preview_quality";
        auto value=std::clamp(std::stoi(id.substr(theme?6:8)),0,theme?3:2);
        data.settings[key]=value;command("setting",key,value);return;
    }
    if(id=="roulette"){page=Page::Roulette;return;}
    if (id == "favorite_filter" || id == "authorized_filter" || id == "all_filter") {
        favoritesOnly = id == "favorite_filter";
        authorizedOnly = id == "authorized_filter";
        currentPack.clear(); parentPages.clear(); listPage = 0; focusId.clear(); sceneDirty = true;
        return;
    }

    if(id=="cycle:catalog_sort"){
        int const value=static_cast<int>((catalogSort+1)%3);
        catalogSort=static_cast<std::size_t>(value);
        data.settings["catalog_sort"]=value;
        data.settings["hud_catalog_sort"]=value;
        command("setting","hud_catalog_sort",value);
        command("setting","catalog_sort",value);
        listPage=0;focusId.clear();sceneDirty=true;return;
    }

    if (id == "download") {
        page = Page::Download;
        playerPage = 0;
        observersOpen = false;
        return;
    }
    if (id == "extra_player_config") { page = Page::ExtraPlayerConfig; return; }
    if (id == "reload") { command("reload",data.source); return; }

    if(id=="sort:name"||id=="sort:source"||id=="sort:author"){
        int const value=id=="sort:name"?0:id=="sort:source"?1:2;
        catalogSort=static_cast<std::size_t>(value);
        data.settings["catalog_sort"]=value;
        data.settings["hud_catalog_sort"]=value;

        command("setting","hud_catalog_sort",value);
        command("setting","catalog_sort",value);
        listPage=0;focusId.clear();sceneDirty=true;return;
    }

    if(id.starts_with("page:")){
        auto const delta=std::stoi(id.substr(5));
        auto const target=std::clamp<long>(static_cast<long>(listPage)+delta,0,static_cast<long>(lastListPage));
        if(static_cast<std::size_t>(target)!=listPage){
            listPage=static_cast<std::size_t>(target);focusId.clear();sceneDirty=true;
        }
        return;
    }

    if(id.starts_with("texture_page:")){
        auto const delta=std::stoi(id.substr(13));
        auto const target=std::clamp<long>(static_cast<long>(texturePage)+delta,0,static_cast<long>(lastTexturePage));
        if(static_cast<std::size_t>(target)!=texturePage){
            texturePage=static_cast<std::size_t>(target);focusId.clear();sceneDirty=true;
        }
        return;
    }
    if (id == "texture_cards_prev" || id == "texture_cards_next") {
        if (id == "texture_cards_next") textureCardPage = std::min(textureCardPage + 1, lastTextureCardPage);
        else if (textureCardPage) --textureCardPage;
        return;
    }
    if(id=="toggle"){command("toggle");return;}
    if(id=="stop"){if (page == Page::Textures) previewClip = "idle"; else command("stop");return;}
    if (id == "preview_ground") { previewGround = !previewGround; return; }
    if(id=="automatic"){previewClip.clear();return;}
    if(id=="reset_preview"){previewCamera=PreviewCamera{};persistPreviewCamera();return;}
    if(id=="rotate_left"){previewCamera.yaw-=15;persistPreviewCamera();return;}if(id=="rotate_right"){previewCamera.yaw+=15;persistPreviewCamera();return;}
    if(id=="zoom_in"){previewCamera.zoom=std::min(kPreviewZoomMax,previewCamera.zoom+.1f);persistPreviewCamera();return;}if(id=="zoom_out"){previewCamera.zoom=std::max(kPreviewZoomMin,previewCamera.zoom-.1f);persistPreviewCamera();return;}
    if (id=="wheel_prev" || id=="wheel_next" || (page==Page::Roulette && (id=="prev" || id=="next"))) {
        auto& index=categories.back().second;
        auto count = wheelEntries().size();
        auto last = count == 0 ? 0 : (count - 1) / wheelSlots;
        auto next = id=="wheel_next" || id=="next" ? std::min(index + 1, last) : index ? index-1 : 0;
        if (index==next) return;
        index=next;
        focusId.clear();hits.clear();
        return;
    }
    if(id=="prev"||id=="next") {
        if (page == Page::Models || page == Page::Textures) {
            auto& current = page == Page::Models ? listPage : texturePage;
            auto last = page == Page::Models ? lastListPage : lastTexturePage;
            if (id == "next") current = std::min(current + 1, last);
            else if (current) --current;
            return;
        }
        if (page == Page::Download) {
            if (id == "next") ++playerPage;
            else if (playerPage) --playerPage;
            return;
        }
        if(page==Page::Forms)radioPage=0;
        auto* p=page==Page::Forms?&formPage:page==Page::Info?&infoPage:&listPage;
        if(id=="next")++*p;else if(*p)--*p;return;
    }
    if (id.starts_with("select:")) {
        if (page != Page::Models) return;
        auto source = id.substr(7);
        if (source.empty()) return;
        if (source == clickedModelSource && (clickedModelCandidate() || data.browseLoading == source)) return;
        candidateTexture.reset();
        clickedModelSource = std::move(source);
        sceneDirty = true;

        command("browse", clickedModelSource);
        return;
    }

    if (id == "import") { page = Page::OpenModelFolder; return; }
    if(id=="open_models_folder"){command(id);return;}
    if (id == "wear") {
        if (page == Page::Models) {
            auto const* candidate = clickedModelCandidate();
            if (candidate && (!data.enabled || candidate->source != data.source)) {
                std::string skin;
                if (candidateTexture && *candidateTexture < candidate->textures.size()) skin = candidate->textures[*candidateTexture];
                command("wear", candidate->source, 0, -1, std::move(skin));
            }
        } else if (data.browsing && data.browseLoading.empty()) {
            command("wear", data.browsing->source);
        }
        return;
    }
    if(id.starts_with("texture:")){

        auto name=id.substr(8);
        if (auto candidate = clickedModelCandidate(); candidate && candidate->source != data.source) {
            auto const& names = candidate->textures;
            auto found = std::find(names.begin(), names.end(), name);
            if (found != names.end()) candidateTexture = static_cast<std::size_t>(found - names.begin());
            return;
        }
        if(data.texture!=name){data.texture=name;sceneDirty=true;}
        command("texture",name);return;
    }
    if(id.starts_with("favorite:")) {

        auto source=id.substr(9);
        if(source.empty()||source.size()>settings::details::MaxFavoriteBytes)return;
        auto& favorites=data.settings["favorites"];
        if(!favorites.is_array())favorites=Json::array();
        auto it=std::find(favorites.begin(),favorites.end(),source);
        if(it!=favorites.end())favorites.erase(it);
        else if(favorites.size()<settings::details::MaxFavorites)favorites.push_back(source);
        command("favorite",source);
        sceneDirty=true;
        return;
    }
    if(id=="room_observers"){observersOpen=!observersOpen;playerPage=0;return;}
    if(id.starts_with("room:")){command("room",id.substr(5));return;}
    if(id.starts_with("peer:")){command("peer_visibility",id.substr(5));return;}
    if(id.starts_with("clip:")){previewClip=id.substr(5);return;}
    if (id.starts_with("edit_wheel:")) { editWheel(std::stoul(id.substr(11))); return; }
    if (id == "play_form" && page == Page::Forms && !formAction.empty()) {
        command("extra", formAction);
        close();
        return;
    }
    if(id.starts_with("form:")){formAction.clear();formButton=id.substr(5);formPage=radioPage=0;page=Page::Forms;focusId.clear();hits.clear();ranges.clear();return;}
    if(id.starts_with("wheel:")){chooseWheel(std::stoul(id.substr(6)));return;}
    if(id.starts_with("setting:")) {
        auto key=id.substr(8);

        bool const alias=key=="disable_other_model";
        bool const current=alias?data.settings.value(key,data.settings.value("disable_other_models",false))
                                 :data.settings.value(key,key=="print_animation_roulette_msg");
        bool const value=!current;
        data.settings[key]=value;command("setting",key,value);
        if(alias){data.settings["disable_other_models"]=value;command("setting","disable_other_models",value);}
        return;
    }
    if(id=="cycle:loading_state_position") {

        constexpr int total=6;
        int const index=std::clamp(static_cast<int>(data.settings.value(
            "hud_loading_state_position",data.settings.value("loading_state_position",0))),0,total-1);
        int const next=(index+1)%total;
        data.settings["loading_state_position"]=next;
        data.settings["hud_loading_state_position"]=next;

        command("setting","hud_loading_state_position",next);
        command("setting","loading_state_position",next);
        return;
    }
    if(id=="radio_prev"||id=="radio_next"){if(id=="radio_next")++radioPage;else if(radioPage)--radioPage;return;}
    if(id=="volume_down"||id=="volume_up"){command("setting","sound_volume",std::clamp(data.settings.value("sound_volume",100)+(id=="volume_up"?10:-10),0,100));return;}
    if (id.starts_with("link:") && page == Page::Info) {
        pendingLink = id.substr(5); focusId.clear(); hits.clear(); sceneDirty = true; return;
    }
    if (id == "confirm_link" || id == "cancel_link") {
        if (id == "confirm_link" && !pendingLink.empty()) command("link", pendingLink);
        pendingLink.clear(); focusId.clear(); hits.clear(); sceneDirty = true; return;
    }
    if(id.starts_with("value:")) {
        auto spec=id.substr(6);auto sep=spec.rfind(':');auto route=spec.substr(0,sep);auto direction=spec.substr(sep+1);
        auto const& defs=buttons(data.descriptor);auto slash=route.rfind('/');
        for(auto const& b:defs)if(str(b,"id")==route.substr(0,slash)) {
            auto const& f=b.at("config_forms").at(std::stoul(route.substr(slash+1)));auto value=data.values.value(route,0.0);
            if (direction == "toggle") {
                data.values[route] = value == 0 ? 1 : 0;
                command("form", route, data.values.at(route).get<double>());
            }
            else if(direction.starts_with("label"))command("form",route,0,std::stoi(direction.substr(5)));
            else {auto step=f.value("step",1.0);if(step==0)step=(f.value("max",100.0)-f.value("min",0.0))/100;command("form",route,value+(direction=="up"?1:-1)*step);}
        }return;
    }
}
}
