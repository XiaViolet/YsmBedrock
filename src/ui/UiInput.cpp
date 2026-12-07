
#include "KeyBindings.h"
#include "ModelLocalization.h"
#include "YsmUi.h"
#include "ui/UiJson.h"
#include "ui/UiImeInput.h"
#include "ui/UiRuntime.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace ysm {
using namespace ui::actions;

bool YsmUi::key(int key,bool down,bool control,std::string text,bool shift,bool alt) {
    setShiftDown(key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT ? down : shift);
    sceneDirty = true;
    if (hud.active && down) {
        if (key == VK_ESCAPE) { hud.active = false; hud.drag = 0; return true; }
        if (alt && key == 'R') {
            hud.drag = 0;
            // Persist in Bedrock's percentage coordinates; Java resets the origin to (10, 10) and yaw to 5 degrees.
            auto reset = [&](char const* name, int value) { data.settings[name] = value; command("setting", name, value); };
            float shortSide = std::max(1.f, std::min(hud.viewW, hud.viewH));
            reset("hud_size", std::clamp(static_cast<int>(std::lround((80.f / shortSide - .08f) / .30f * 100)), 10, 100));
            auto rect = hudRect(hud.viewW, hud.viewH);
            reset("hud_x", std::clamp(static_cast<int>(std::lround(1000.f / std::max(1.f, hud.viewW - rect.w))), 0, 100));
            reset("hud_y", std::clamp(static_cast<int>(std::lround(1000.f / std::max(1.f, hud.viewH - rect.h))), 0, 100));
            reset("hud_yaw", 51);
            return true;
        }
    }
    if(!isOpen())return false;
    if (!down) return false;

    if(!bindingRoute.empty()) {
        if(key==27){bindingRoute.clear();return true;}
        if(KeyChord::modifierKey(key))return true;
        auto chord=KeyChord::captured(key,(alt?4u:0u)|(control?2u:0u)|(shift?1u:0u));
        auto label=chord.text();
        if(label.empty())return true;
        data.settings[bindingRoute]=label;
        command("binding",bindingRoute,chord.key,static_cast<int>(chord.modifiers()));
        bindingRoute.clear();
        return true;
    }
    if (searchFocused) {
        auto& ime = ui::ImeTextCapture::instance();
        if (ime.route(key, control) == ui::ime::KeyRoute::Ime) return true;

        auto committed = ime.take();
        if (!committed.empty() && search.size() + committed.size() <= ui::ime::searchBytes) {
            search += committed;
            listPage = 0;
        }
        if (key == VK_RETURN || key == VK_TAB) {
            searchFocused = false;
            ime.setActive(false);
            if (key == VK_RETURN) return true;
        } else if (key != VK_ESCAPE) {
            if (key == VK_BACK) { eraseUtf8(search); listPage = 0; return true; }
            if (control && key == 'A') { search.clear(); listPage = 0; return true; }
            if (!text.empty() && search.size() + text.size() <= ui::ime::searchBytes) {
                search += text;
                listPage = 0;
            }
            return true;
        }
    }
    if (key == VK_F5 && page == Page::Models) { activate("reload"); return true; }
    if (key == VK_ESCAPE) {
        if (isWheel()) close();
        else back();
        return true;
    }
    if (isWheel()) {
        auto saved = data.settings.find("key_roulette");
        auto const fallback = KeyBindings::defaultChord(KeyAction::Roulette);
        auto const chord = saved != data.settings.end() && saved->is_string()
            ? KeyChord::parse(saved->get_ref<std::string const&>()) : std::optional{fallback};
        if (chord && chord->matches(key, alt, control, shift)) { close(); return true; }
    }
    if(key==9 || key==38 || key==40) {
        if(hits.empty())return true;
        auto p=std::find_if(hits.begin(),hits.end(),[&](auto const& h){return h.id==focusId;});
        auto delta=key==38||(key==9&&shift)?-1:1;
        auto n=p==hits.end()?(delta<0?0:-1):static_cast<int>(p-hits.begin());
        n=(n+delta+static_cast<int>(hits.size()))%static_cast<int>(hits.size());
        focusId=hits[n].id;searchFocused=false;return true;
    }
    if((key==37||key==39)&&!focusId.empty())for(auto const& range:ranges)if(range.id==focusId) {
        auto value=range.setting?data.settings.value(range.route,0.0):data.values.value(range.route,0.0);
        setRange(range,value+(key==39?1:-1)*(range.step>0?range.step:(range.max-range.min)/100));return true;
    }
    if((key==13||key==32)&&!focusId.empty()) {activate(focusId);return true;}
    if(key>=49&&key<=56&&isWheel()){chooseWheel(key-49);return true;}
    if (page == Page::OtherSettings) return true;
    if(key==33){activate("prev");return true;}if(key==34){activate("next");return true;}
    if(key==13&&isWheel()&&wheelHovered>=0){chooseWheel(wheelHovered);return true;}
    if(isWheel()&&!blocksMovement()&&(key==87||key==65||key==83||key==68||key==32||key==16||key==17))return false;
    return true;
}
void YsmUi::cancelPointer() {
    sceneDirty = true;
    mouseX = mouseY = -1;
    wheelHovered = -1;
    previewDrag.reset();
    previewHovered = false;
    dragging.reset();
}
bool YsmUi::mouse(int button,int value,float x,float y) {
    if(!isOpen()) {

        if(!hud.active)return false;
        return hudPointer(button,value,x,y);
    }

    hud.active = false;

    auto refreshWheelHover = [&](float px, float py) {
        auto const metrics = ui::measure(cachedWidth, cachedHeight, -1.f, px, py);
        if (!metrics.valid) return;
        float const dx = metrics.mouseX - roulette::centerX, dy = metrics.mouseY - roulette::centerY;
        float const distance = std::hypot(dx, dy);
        int const slot = distance > roulette::innerMin && distance < roulette::outerMax ? roulette::slotAt(dx, dy) : -1;
        auto entries = wheelEntries();
        auto index = categories.back().second * wheelSlots + static_cast<std::size_t>(slot < 0 ? 0 : slot);
        bool const exists = slot >= 0 && index < entries.size();
        int const outer = exists && distance > roulette::outerMin && distance < roulette::outerMax ? slot : -1;
        int const inner = exists && distance > roulette::innerMin && distance < roulette::innerMax &&
                                  !entries[index].form.empty()
                              ? slot
                              : -1;
        if (outer != wheelHovered || inner != wheelConfigHovered) sceneDirty = true;
        wheelHovered = outer;
        wheelConfigHovered = inner;
    };
    if (button == 0 && x == mouseX && y == mouseY && !dragging && !previewDrag) return true;
    if (button != 0 || dragging || previewDrag) sceneDirty = true;
    else {
        if (isWheel()) refreshWheelHover(x, y);
        if (!sceneDirty) for(auto const& hit:hits) if(hit.rect.contains(x,y)!=hit.rect.contains(mouseX,mouseY)){sceneDirty=true;break;}
    }

    bool const overPreview = previewArea && previewArea->contains(x,y);
    if (overPreview != previewHovered) { previewHovered = overPreview; sceneDirty = true; }
    mouseX=x;mouseY=y;
    if (previewDrag && (button == 0 || button == previewDrag->button)) {
        auto& drag = *previewDrag;
        auto dx = x - drag.x, dy = y - drag.y;

        if (drag.button == kMouseLeft) rotatePreview(previewCamera, dx, dy);
        else if (drag.button == kMouseRight) panPreview(previewCamera, dx, dy, drag.side);
        drag.x=x; drag.y=y;
        if (button != 0 && !value) {
            previewDrag.reset();
            persistPreviewCamera();
        }
        return true;
    }
    if(dragging) {
        if(button==0||button==1) {
            auto range=*dragging;
            setRange(range,range.min+std::clamp((x-range.rect.x)/range.rect.w,0.f,1.f)*(range.max-range.min));
            if(button==1&&!value)dragging.reset();
            return true;
        }
    }
    if(isWheel()) refreshWheelHover(x,y);

    if (value != 0 && button != kMouseWheel) {
        if (button == kMouseLeft) {
            for (auto const& range : ranges)
                if (range.rect.contains(x,y) && range.max > range.min) {
                    dragging = range; focusId = range.id;
                    setRange(range, range.min + std::clamp((x-range.rect.x)/range.rect.w,0.f,1.f)*(range.max-range.min));
                    return true;
                }
        }
        for (auto hit = hits.rbegin(); hit != hits.rend(); ++hit) {
            if (!hit->rect.contains(x, y)) continue;
            // The star owns left clicks. Right clicks anywhere on the card belong to the model below it.
            if (button == kMouseRight && page == Page::Models && hit->id.starts_with("favorite:")) continue;
            if (button == kMouseRight && page == Page::Models && hit->id.starts_with("select:")) {
                activate(hit->id);
                activate("textures");
                return true;
            }
            if (button == kMouseLeft) { focusId = hit->id; activate(hit->id); }
            return true;
        }
    }

    if (page == Page::OtherSettings) return true;
    if (previewArea && previewArea->contains(x,y) && value != 0) {

        if (button == kMouseWheel) {
            zoomPreview(previewCamera, value > 0 ? 1.f : -1.f);
            persistPreviewCamera();
            return true;
        }
        if (button == kMouseLeft || button == kMouseRight) {
            previewDrag = PreviewDrag{button, x, y, std::min(previewArea->w, previewArea->h), x, y};
            searchFocused = false;
            return true;
        }
    }
    if (button == kMouseRight && value && page == Page::Models && !currentPack.empty()) {
        activate("pack_up");
        return true;
    }
    if (button == 2 && value && isWheel()) {

        auto const metrics = ui::measure(cachedWidth, cachedHeight, -1.f, x, y);
        if (metrics.valid) {
            float const dx = metrics.mouseX - roulette::centerX, dy = metrics.mouseY - roulette::centerY;
            float const distance = std::hypot(dx, dy);
            if (distance > roulette::innerMin && distance < roulette::outerMax) {
                int const slot = roulette::slotAt(dx, dy);
                if (slot >= 0) editWheel(static_cast<std::size_t>(slot));
            }
        }
        return true;
    }
    if (button == 4 && value) {
        auto const metrics = ui::measure(cachedWidth, cachedHeight, -1.f, x, y);

        bool const wheelLeft = !metrics.valid || metrics.mouseX < roulette::centerX + 110.f;
        if (isWheel() && wheelLeft) {
            activate(value > 0 ? "wheel_prev" : "wheel_next");
        } else if (isWheel() && page != Page::Forms && !wheelConfig.empty() && wheelConfigMaxScroll > 0) {
            float const delta = value > 0 ? -roulette::configWheelStep : roulette::configWheelStep;
            wheelConfigScroll = std::clamp(wheelConfigScroll + delta, 0.f, wheelConfigMaxScroll);
            sceneDirty = true;
        } else if (page == Page::Textures && metrics.valid) {
            if (UiRect{552, 152, 118, 235}.contains(metrics.mouseX, metrics.mouseY))
                activate(value > 0 ? "texture_cards_prev" : "texture_cards_next");
            else if (UiRect{250, 174, 90, 213}.contains(metrics.mouseX, metrics.mouseY))
                activate(value > 0 ? "prev" : "next");
        } else if (!isWheel() || page == Page::Forms) {
            activate(value > 0 ? "prev" : "next");
        }
        return true;
    }
    if(button==1&&value!=0) {

        if (isWheel() && wheelConfigHovered >= 0) {
            auto entries = wheelEntries();
            auto index = categories.back().second * wheelSlots + static_cast<std::size_t>(wheelConfigHovered);
            if (index < entries.size() && !entries[index].form.empty()) {
                wheelConfig = entries[index].form;
                wheelConfigScroll = wheelConfigMaxScroll = 0;
                sceneDirty = true;
                return true;
            }
        }
        if(isWheel()&&wheelHovered>=0){chooseWheel(wheelHovered);return true;}
        searchFocused=false;
    }
    return true;
}
void YsmUi::setRange(ui::Range const& range,double value) {
    value=std::clamp(value,range.min,range.max);
    if(range.step>0)value=std::clamp(range.min+std::round((value-range.min)/range.step)*range.step,range.min,range.max);
    auto& target=range.setting?data.settings:data.values;
    if(target.contains(range.route) && target.value(range.route,0.)==value)return;
    target[range.route]=value;
    command(range.setting?"setting":"form",range.route,value);
}
}
