#include "NativeModelFactory.h"
#include "mc/client/model/models/DataDrivenModel.h"
#include "mc/client/model/models/DataDrivenGeometry.h"
#include "mc/client/model/GeometryPtr.h"
#include "mc/client/model/GeometryInfo.h"
#include "mc/client/model/Geometry.h"
#include "mc/client/model/geom/ModelPart.h"
#include "mc/client/renderer/actor/ActorResourceDefinition.h"
#include "mc/client/renderer/actor/DataDrivenRenderer.h"
#include "mc/client/renderer/controller/RenderController.h"
#include "mc/util/NamedMolangScript.h"
#include "mc/world/actor/animation/ActorSkeletalAnimationPtr.h"
#include "mc/world/actor/animation/ActorAnimationControllerPtr.h"
#include <algorithm>
#include "NativeModelLayout.h"
#include <stdexcept>

namespace ysm {
namespace {
using namespace native_model_layout;
static_assert(sizeof(DataDrivenModel) == 0x1e0 && sizeof(ActorResourceDefinition) == 0x370);
std::uintptr_t imageBase() { return reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"Minecraft.Windows.exe")); }
}
bool NativeModelFactory::supports(Model const& original) {
    return native_model_layout::supports(imageBase(), *reinterpret_cast<std::uintptr_t const*>(&original));
}
NativeModelInstance NativeModelFactory::createTarget(DataDrivenModel const& original,
    std::shared_ptr<GeometryInfo> const& geometry, std::set<std::string> const& bones, std::string const& identity, float drawScale) {
    if (!supports(original)) throw std::runtime_error("Native model factory is unavailable for this client layout");
    auto source = original.mResourceDefinition.lock();
    if (!source || !geometry || !geometry->mPtr || bones.empty() || identity.empty())
        throw std::runtime_error("Incomplete native target model input");
    auto base = imageBase();

    using Copy = ActorResourceDefinition* (*)(void*, ActorResourceDefinition const&);
    void* storage = ::operator new(sizeof(ActorResourceDefinition));
    ActorResourceDefinition* created;
    try { created = reinterpret_cast<Copy>(base + definitionCopy)(storage, *source); }
    catch (...) { ::operator delete(storage); throw; }
    NativeModelInstance result;
    result.definition = std::shared_ptr<ActorResourceDefinition>(created, [base](ActorResourceDefinition* value) {
        reinterpret_cast<void (*)(ActorResourceDefinition*)>(base + definitionDestroy)(value);
        ::operator delete(value);
    });
    auto& definition = *result.definition;
    if (definition.mGeometryMap->empty()) throw std::runtime_error("Native source model has no geometry aliases");
    for (auto& [name, slot] : *definition.mGeometryMap) slot.mGeometryInfoPtr = geometry;
    definition.mName = HashedString(identity);

    definition.mActorScripts->clear();

    definition.mActorAnimateScriptArray->clear();
    for (auto& [name, controller] : *definition.mActorAnimationControllerMap)
        controller.mActorAnimationControllerInfoPtr.reset();
    for (auto& [name, animation] : *definition.mActorAnimationMap)
        animation.mActorAnimationInfoPtr.reset();

    definition.mActorScripts->try_emplace(HashedString("scale")).first->second.mImpl->emplace<float>(drawScale);
    definition.mEnableAttachables = false;
    definition.mHideArmor = true;
    definition.mQueryableGeometryBoneNames->clear();
    using Construct = DataDrivenModel* (*)(void*, std::weak_ptr<ActorResourceDefinition>);
    storage = ::operator new(sizeof(DataDrivenModel));
    DataDrivenModel* model;
    try { model = reinterpret_cast<Construct>(base + modelConstructor)(storage, std::weak_ptr<ActorResourceDefinition>(result.definition)); }
    catch (...) { ::operator delete(storage); throw; }
    result.model = std::shared_ptr<DataDrivenModel>(model, [owner = result.definition](DataDrivenModel* value) {
        auto table = *reinterpret_cast<std::uintptr_t const* const*>(value);
        reinterpret_cast<void (*)(void*, unsigned)>(table[0])(value, 0);
        ::operator delete(value);
    });
    if (model->mGeometries->empty()) throw std::runtime_error("Native target model did not bake a geometry");
    for (auto const& data : *model->mGeometries) {
        std::set<std::string> names;
        if (data) for (auto const& part : *data->mModelParts) names.insert(part.mName->getString());
        if (names != bones) throw std::runtime_error("Native target model baked a different bone set");
    }

    definition.mQueryableGeometryBoneNames = model->mGeometries->front()->getQueryableBoneOrientations();
    for (auto const& candidate : *model->mRenderControllers)
        for (auto const& current : *original.mRenderControllers)
            if (candidate.first && candidate.first == current.first)
                throw std::runtime_error("Native target model reused an original render controller");
    auto selected = std::find_if(model->mRenderControllers->begin(), model->mRenderControllers->end(), [](auto const& entry) {
        return entry.first && entry.first->mName->getString() == "controller.render.player.third_person";
    });
    if (selected == model->mRenderControllers->end())
        throw std::runtime_error("Native target prototype lacks the selected surface controller");
    auto controller = selected->first;
    model->mRenderControllers->clear();
    model->mRenderControllers->emplace_back(controller, ExpressionNode{});
    model->mRenderControllers->back().second.mImpl->emplace<float>(1.0f);
    controller->mPartVisibility->clear();
    controller->mPartVisibility->emplace_back("*", ExpressionNode{});
    controller->mPartVisibility->back().second.mImpl->emplace<float>(1.0f);
    controller->mShouldRebuildAnimationMatrices = true;
    model->mEnableAttachables = false;
    return result;
}
std::shared_ptr<ActorRenderer> NativeModelFactory::createRenderer(NativeModelInstance const& instance,
    std::shared_ptr<mce::TextureGroup> const& textures) {
    static_assert(sizeof(DataDrivenRenderer) == 0x210);
    auto base = imageBase();
    if (!instance.model || !instance.definition || !textures || !supports(*instance.model)
        || !matches(base, rendererConstructor, rendererSignature))
        throw std::runtime_error("Native independent renderer is unavailable for this client layout");

    using Construct = DataDrivenRenderer* (*)(void*, std::shared_ptr<ActorResourceDefinition>,
        std::shared_ptr<mce::TextureGroup>, DataDrivenRendererLifecycle);
    auto storage = ::operator new(sizeof(DataDrivenRenderer));
    DataDrivenRenderer* renderer;
    try { renderer = reinterpret_cast<Construct>(base + rendererConstructor)(storage,
        instance.definition, textures, DataDrivenRendererLifecycle::Independent); }
    catch (...) { ::operator delete(storage); throw; }
    std::shared_ptr<ActorRenderer> result(renderer, [owner = instance.definition](ActorRenderer* value) {
        auto table = *reinterpret_cast<std::uintptr_t const* const*>(value);
        reinterpret_cast<void (*)(void*, unsigned)>(table[0])(value, 0);
        ::operator delete(value);
    });
    if (*reinterpret_cast<std::uintptr_t const*>(renderer) != base + 0xf26a7f0)
        throw std::runtime_error("Native independent renderer has an unexpected type");
    renderer->mModel = instance.model;
    return result;
}
}
