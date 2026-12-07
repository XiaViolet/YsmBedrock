
#include "ui/ModelUiBindings.h"
#include "ui/UiRuntime.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace ysm {
using namespace ui::actions;

ModelUiBindings::ModelUiBindings(Json const& descriptor) {
    auto const& definitions=buttons(descriptor);
    if(definitions.size()>256) throw std::runtime_error("Too many model UI buttons");
    for(auto const& button:definitions) {
        auto id=str(button,"id");
        if(id.empty() || id.size()>128) throw std::runtime_error("Invalid model UI button id");
        auto list=button.value("config_forms",Json::array());
        if(!list.is_array() || list.size()>16384) throw std::runtime_error("Invalid model UI forms");
        std::size_t index=0;
        for(auto const& form:list) {
            Form binding; binding.type=str(form,"type"); auto value=str(form,"value");
            auto labels=form.value("labels",Json::object());
            if(binding.type!="checkbox"&&binding.type!="radio"&&binding.type!="range")
                throw std::runtime_error("Invalid model UI form type");

            bool actionOnly=value.empty()&&binding.type=="radio"&&labels.is_object()&&!labels.empty();
            bool constant=value.empty()&&!actionOnly;
            binding.read=MolangProgram(actionOnly||constant?"0":value);

            if (binding.type != "radio" && !constant)
                binding.write=MolangProgram("t.value=args;"+value+"=t.value;");
            binding.min=form.value("min",0.0); binding.max=form.value("max",100.0); binding.step=form.value("step",1.0);

            if(!std::isfinite(binding.min)) binding.min=0.0;
            if(!std::isfinite(binding.max)) binding.max=100.0;
            if(!std::isfinite(binding.step)) binding.step=1.0;
            if(binding.max<binding.min) std::swap(binding.min,binding.max);

            binding.step=std::abs(binding.step);
            if(!labels.is_object() || labels.size()>1024) throw std::runtime_error("Invalid model UI labels");
            for(auto const& [name,program]:labels.items()) {
                if(!program.is_string())throw std::runtime_error("Invalid model UI label program");
                binding.labels.emplace_back(program.get<std::string>());
            }
            formVariables.merge(binding.write.assignedModelVariables());
            for (auto const& label : binding.labels) formVariables.merge(label.assignedModelVariables());

            auto route=id+"/"+std::to_string(index++);
            if(!forms.emplace(route,binding).second) {
                auto unique=route;
                for(std::size_t n=2;forms.contains(unique);++n) unique=route+"#"+std::to_string(n);
                forms.emplace(std::move(unique),std::move(binding));
            }
        }
    }
}
Json ModelUiBindings::describeForms() const {
    auto forms = Json::array();
    for (auto const& [route, form] : this->forms)
        forms.push_back({{"route", route}, {"type", form.type}, {"min", form.min}, {"max", form.max},
            {"step", form.step}});
    return forms;
}
std::map<std::string,float> ModelUiBindings::snapshotScalars(MolangContext const& context) const {
    std::map<std::string,float> result;
    for (auto const& name : formVariables) {
        if (name.size() > 96) continue;
        auto it = context.variables.find(name);
        if (it == context.variables.end()) continue;
        auto const& value = it->second;
        if (!value.present() || value.isArray() || value.isRecord() || value.isString()) continue;
        auto number = static_cast<float>(value.number());
        if (std::isfinite(number)) result.emplace(name, number);
        if (result.size() == 128) break;
    }
    return result;
}
bool ModelUiBindings::applyScalars(MolangContext& context, std::map<std::string,float> const& previous,
    std::map<std::string,float> const& next) const {
    bool changed = false;
    for (auto const& [name, value] : previous)
        if (!next.contains(name) && formVariables.contains(name)) changed |= context.variables.erase(name) != 0;
    for (auto const& [name, value] : next) {
        if (!formVariables.contains(name) || !std::isfinite(value)) continue;
        auto current = context.variables.find(name);
        MolangValue restored(static_cast<double>(value));
        if (current == context.variables.end() || !(current->second == restored)) {
            context.writeVariable(name, std::move(restored));
            changed = true;
        }
    }
    return changed;
}
Json ModelUiBindings::observe(MolangContext const& context) const {
    Json values=Json::object();
    for(auto const& [route,form]:forms) { auto observer=context.forObservation(); auto value=form.read.evaluate(observer).number(); values[route]=std::isfinite(value)?value:0; }
    return values;
}
bool ModelUiBindings::act(MolangContext& context,std::string const& route,double value,int label) const {
    auto found=forms.find(route); if(found==forms.end() || !std::isfinite(value) || context.observation)return false;
    auto const& form=found->second;
    if ((form.type=="radio") != (label>=0) || (label>=0 && static_cast<std::size_t>(label)>=form.labels.size())) return false;

    MolangDeferredScope deferred(context,this); MolangActionScope actions(context,true);
    auto previous=context.localVariables.find("temp.value");
    std::optional<MolangValue> saved=previous==context.localVariables.end()?std::nullopt:std::optional(previous->second);
    if(label>=0) form.labels[label].invoke(context);
    else {
        if(form.type=="checkbox")value=value!=0?1:0;
        else if(form.type=="range") {

            value=std::clamp(value,form.min,form.max);
            if(form.step>0)value=std::clamp(form.min+std::round((value-form.min)/form.step)*form.step,form.min,form.max);
        }
        form.write.invoke(context,MolangValue(static_cast<double>(static_cast<float>(value))));
    }
    if(saved)context.localVariables["temp.value"]=*saved; else context.localVariables.erase("temp.value");
    return true;
}
std::set<std::string> ModelUiBindings::roamingFields() const {
    std::set<std::string> result;
    for(auto const& [route,form]:forms) {
        auto add=[&](MolangProgram const& p){auto fields=p.roamingFields();result.insert(fields.begin(),fields.end());};
        add(form.read);add(form.write);for(auto const& p:form.labels)add(p);
    } return result;
}
}
