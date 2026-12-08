#include "ClientGeometry.h"
#include "ModelPreview.h"
#include "ModelResourceLimits.h"
#include "HandAnimationController.h"
#include "LocatorRules.h"
#include "MolangPhysics.h"
#include "ui/ModelUiBindings.h"
#include "ui/UiCatalogProjection.h"
#include "ui/UiPreviewFrame.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cfloat>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace ysm {
namespace {
glm::dvec3 triple(Json const& j,glm::dvec3 fallback={0,0,0}) {
    if(!j.is_array()||j.size()!=3)return fallback;
    for(int i=0;i<3;++i)if(j[i].is_number())fallback[i]=j[i].get<double>();return fallback;
}
Json const& field(Json const& object,char const* name) {
    static const Json empty;
    auto it=object.find(name);
    return it==object.end()?empty:*it;
}
glm::dvec3 vec(Triple const& a){return {a[0],a[1],a[2]};}
glm::dvec2 texturePair(Json const& value) {
    if (!value.is_array() || value.size() < 2 || !value[0].is_number() || !value[1].is_number()) return {};
    return {value[0].get<double>(), value[1].get<double>()};
}
glm::dvec3 sourcePoint(glm::dvec3 p){return {-p.x,p.y,p.z};}
glm::dvec3 sourceAngle(glm::dvec3 r){return {-r.x,-r.y,r.z};}
glm::dmat4 rotate(glm::dvec3 r){constexpr double rad=3.141592653589793/180;glm::dmat4 m(1);for(int i=2;i>=0;--i){if(r[i]==0)continue;glm::dvec3 axis(0);axis[i]=1;m=glm::rotate(m,r[i]*rad,axis);}return m;}
struct Face {glm::dvec3 p[4];glm::dvec2 uv[4];double light;BoneVisual visual;TextureImage const* image;double tw,th;};
void composite(TextureImage& target, TextureImage const& layer) {
    for (std::size_t y = 0; y < target.height; ++y) {
        auto layerY = y * layer.height / target.height;
        for (std::size_t x = 0; x < target.width; ++x) {
            auto layerX = x * layer.width / target.width;
            auto* out = &target.rgba[(y * target.width + x) * 4];
            auto const* in = &layer.rgba[(layerY * layer.width + layerX) * 4];
            auto inputAlpha = unsigned(in[3]) * 255;
            auto remainingAlpha = unsigned(out[3]) * (255 - in[3]);
            auto alpha = inputAlpha + remainingAlpha;
            if (!inputAlpha) continue;
            for (int channel = 0; channel < 3; ++channel)
                out[channel] = static_cast<unsigned char>((in[channel] * inputAlpha + out[channel] * remainingAlpha + alpha / 2) / alpha);
            out[3] = static_cast<unsigned char>((alpha + 127) / 255);
        }
    }
}
}
Json PreviewShoulders::readJson(std::string_view bytes) {
    if (bytes.size() > MaxModelResourceFile) return {};
    return Json::parse(bytes, nullptr, false, true);
}
TextureImage PreviewShoulders::readSkin(std::string path, std::string_view bytes) {
    if (bytes.size() > MaxModelResourceFile) throw std::runtime_error("Portrait skin exceeds model resource limit");
    auto skin = decodeTexture(std::move(path), {bytes.begin(), bytes.end()}, 16 * 1024 * 1024);
    std::vector<unsigned char>().swap(skin.encoded);
    return skin;
}
namespace {

std::uint64_t digestMix(std::uint64_t hash, void const* data, std::size_t size) {
    auto const* bytes = static_cast<unsigned char const*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}
std::uint64_t digestMixName(std::uint64_t hash, std::string const& name) {
    constexpr unsigned char terminator = 0xff;
    hash = digestMix(hash, name.data(), name.size());
    return digestMix(hash, &terminator, 1);
}
template<class T>
std::uint64_t digestMixValue(std::uint64_t hash, T const& value) {
    return digestMix(hash, &value, sizeof(value));
}
}
std::uint64_t ModelPreview::poseDigest(Pose const& bones, BoneVisuals const& visuals) {
    constexpr std::uint64_t fnvOffset = 1469598103934665603ull;
    auto hash = fnvOffset;
    for (auto const& [name, bone] : bones) {
        hash = digestMixName(hash, name);
        hash = digestMixValue(hash, bone.position);
        hash = digestMixValue(hash, bone.rotation);
        hash = digestMixValue(hash, bone.scale);
        for (bool driven : bone.driven) {
            const unsigned char flag = driven ? 1 : 0;
            hash = digestMix(hash, &flag, sizeof(flag));
        }
    }
    constexpr unsigned char separator = 0xfe;
    hash = digestMix(hash, &separator, 1);
    for (auto const& [name, visual] : visuals) {
        hash = digestMixName(hash, name);
        hash = digestMixValue(hash, visual.color);
        hash = digestMixValue(hash, visual.alpha);
        hash = digestMixValue(hash, visual.glow);
        const unsigned char cutout = visual.cutout ? 1 : 0;
        hash = digestMix(hash, &cutout, sizeof(cutout));
    }

    return hash ? hash : 1;
}
static std::shared_ptr<PreviewRigGeometry const> bakeRig(Json const& model, bool cutout, bool compact);
ModelPreview::ModelPreview(ModelPack const& source, std::shared_ptr<AnimationSampler const> bodySampler)
    : geometry(source.isCatalogCard() ? nullptr : std::make_shared<Json const>(source.mainGeometry)), controllerDocument(std::make_shared<Json const>(source.controllers)),
      catalogClip(source.descriptor.at("properties").value("preview_animation", std::string{})), textures(source.textures),
      background(source.previewBackground), foreground(source.previewForeground),
      thumbnailImage(source.thumbnail ? source.thumbnail : source.icon),
      noLighting(source.descriptor.at("properties").value("gui_no_lighting", false)),
      forceCutout(source.descriptor.at("properties").value("all_cutout", false)),
      catalogFixedRotation(field(source.descriptor.at("properties"), "disable_preview_rotation") == true),
      catalogWidthScale(source.widthScale), catalogHeightScale(source.heightScale),
      sampler(bodySampler ? std::move(bodySampler) : std::make_shared<AnimationSampler const>(source.bodyAnimations(), source.mainGeometry)),
      controllers(source.controllers,ControllerPolicy::SourcePackage) {
    rigGeometry = bakeRig(source.mainGeometry.at("minecraft:geometry").at(0), forceCutout, source.isCatalogCard());
    evaluation.expressions.physics=std::make_shared<MolangPhysics>();
    auto fields=controllers.roamingFields(*sampler,false,RoamingLimit::LocalOnly);auto uiFields=ModelUiBindings(source.descriptor).roamingFields();fields.insert(uiFields.begin(),uiFields.end());
    previewFields = std::move(fields);
    evaluation.expressions.roaming.emplace(previewFields,RoamingRole::Producer,RoamingLimit::LocalOnly);
}
namespace {
// Count the backing storage of the retained ordered JSON, without serializing it or counting discarded source files.
std::size_t documentBytes(Json const& value) {
    if (value.is_string()) return sizeof(std::string) + value.get_ref<std::string const&>().capacity();
    std::size_t bytes = 0;
    if (value.is_object()) {
        auto const& object = value.get_ref<Json::object_t const&>();
        bytes = sizeof(object) + object.capacity() * sizeof(Json::object_t::value_type);
        for (auto const& [key, child] : object) bytes += key.capacity() + documentBytes(child);
    } else if (value.is_array()) {
        auto const& array = value.get_ref<Json::array_t const&>();
        bytes = sizeof(array) + array.capacity() * sizeof(Json);
        for (auto const& child : array) bytes += documentBytes(child);
    }
    return bytes;
}
}
std::size_t ModelPreview::cardStateBytes(bool ownsAssets) const {
    // Budget the two pose maps (preview and controller) with their tree links. Tile actors share immutable assets.
    constexpr auto poseNodeBytes = sizeof(Pose::value_type) + 3 * sizeof(void*);
    auto bytes = sizeof(*this) + rigGeometry->bones.size() * 2 * poseNodeBytes;
    if (ownsAssets) {
        bytes += rigGeometry->approxBytes() + (geometry ? documentBytes(*geometry) : 0) + documentBytes(*controllerDocument) + sampler->compiledTrackBytes();
        for (auto const& skin : textures) if (skin.uv) bytes += skin.uv->rgba.capacity();
    }
    return bytes;
}
std::unique_ptr<ModelPreview> ModelPreview::forkForCard() const {
    return std::unique_ptr<ModelPreview>(new ModelPreview(*this, CardCopy{}));
}
ModelPreview::ModelPreview(ModelPreview const& assets, CardCopy)
    : geometry(assets.geometry), controllerDocument(assets.controllerDocument), previewFields(assets.previewFields),
      catalogClip(assets.catalogClip), textures(assets.textures), noLighting(assets.noLighting),
      forceCutout(assets.forceCutout), catalogFixedRotation(assets.catalogFixedRotation),
      catalogWidthScale(assets.catalogWidthScale), catalogHeightScale(assets.catalogHeightScale),
      sampler(assets.sampler), controllers(*controllerDocument, ControllerPolicy::SourcePackage), rigGeometry(assets.rigGeometry) {
    evaluation.expressions.physics = std::make_shared<MolangPhysics>();
    evaluation.expressions.roaming.emplace(previewFields, RoamingRole::Producer, RoamingLimit::LocalOnly);
}
double ModelPreview::catalogFadeSeconds() const {
    auto clip = sampler->clipInfo("hover_fadeout");
    return clip ? clip->length : 0.;
}
PreviewPose ModelPreview::catalogPose(std::size_t texture, double time, bool tile, double hoverStart,
                                       double fadeStart, double focusStart) const {
    std::array<AnimationLayer, 2> layers;
    std::size_t count = 0;
    auto select = [&](char const* stage, char const* clip, double start, double& previous, AnimationLoop loop) {
        if (start >= 0 && sampler->hasClip(clip)) {
            AnimationLayer request{clip, std::max(0., time - start), false, stage};
            request.restart = start != previous;
            request.seekOnStart = true;
            request.loop = loop;
            layers[count++] = std::move(request);
        }
        previous = start;
    };
    bool fading = !tile && hoverStart < 0 && fadeStart >= 0 && time - fadeStart < catalogFadeSeconds();
    select("player.gui_hover", "hover", tile ? -1 : hoverStart, lastHoverStart, AnimationLoop::Loop);
    select("player.gui_hover", "hover_fadeout", fading ? fadeStart : -1, lastFadeStart, AnimationLoop::Hold);
    select("player.gui_focus", "focus", tile ? -1 : focusStart, lastFocusStart, AnimationLoop::Loop);
    auto base = samplePose(tile || catalogClip.empty() ? "idle" : catalogClip, time, texture, nullptr, false,
                           std::span(layers).first(count));
    PreviewPose pose{base.bones, base.visuals};
    // Default controllers also drive vanilla bones absent from the author's geometry. They cannot move this card.
    auto filter = [&](auto& values) {
        auto name = rigGeometry->sortedBoneNames.begin();
        std::erase_if(values, [&](auto const& entry) {
            while (name != rigGeometry->sortedBoneNames.end() && name->first < entry.first) ++name;
            return name == rigGeometry->sortedBoneNames.end() || name->first != entry.first;
        });
    };
    filter(pose.bones);
    filter(pose.visuals);
    lastPoseDigest = poseDigest(pose.bones, pose.visuals);
    return pose;
}
PreviewMesh ModelPreview::catalogFrame(std::size_t texture, double time, bool tile, double hoverStart,
                                       double fadeStart, double focusStart) const {
    auto pose = catalogPose(texture, time, tile, hoverStart, fadeStart, focusStart);
    return meshInCatalogCard(texture, pose, tile ? 54.f : 52.f, tile ? 82.f : 70.f);
}
Json ModelPreview::report() const {return {{"expression_failures",evaluation.expressions.failures},{"diagnostics",evaluation.expressions.diagnostics},{"pose",AnimationSampler::report(lastPose)}};}
PreviewPoseView ModelPreview::samplePose(std::string const& clip, double time, std::size_t texture,
    PreviewCamera const* inventoryView, bool computeDigest, std::span<AnimationLayer const> catalogLayers) const {
    auto& context = evaluation.expressions;
    context.queries["query.life_time"] = time;
    context.queries["query.anim_time"] = time;
    EntityQueryInput entity;
    entity.renderingInInventory = true;
    entity.health = entity.maxHealth = 20;
    entity.onGround = true;
    entity.tick = static_cast<std::int64_t>(time * 20);
    entity.renderTicks = time * 20;
    if (inventoryView) {
        entity.headYaw = inventoryView->headYaw;
        entity.headPitch = inventoryView->headPitch;
    }
    queries.bind(context, entity);
    if (!textures.empty()) context.queries["ysm.texture_name"] = textures[std::min(texture, textures.size() - 1)].name;
    HandInput input;
    input.enabled = true;

    lastPose = controllers.samplePlayer(*sampler, "", 0, time, evaluation, input, {}, clip.empty() ? "idle" : clip, time, true,
        ExtraPlayback::Local, {}, catalogLayers);
    context.soundCues.clear();
    context.particleCues.clear();
    if (computeDigest) lastPoseDigest = poseDigest(lastPose, context.boneVisuals);
    return {lastPose, context.boneVisuals};
}
using ShoulderMounts = std::array<std::optional<glm::dmat4>, 2>;
struct GeometryFaces {
    std::vector<Face> faces;
    glm::dvec2 low{std::numeric_limits<double>::max()}, high{std::numeric_limits<double>::lowest()};
    void append(Json const& model, Pose const& pose, BoneVisuals const& visuals, glm::dmat4 const& transformRoot,
        TextureImage const& skin, bool cullFaces, bool forceCutout, ShoulderMounts* mounts,
        ClientGeometry const* arms = nullptr, std::string_view carrier = {}, glm::dvec3* palm = nullptr,
        PreviewHandGrips* grips = nullptr, PreviewRigGeometry* bake = nullptr) {
        auto const& bones = model.at("bones");
        std::map<std::string,Json const*> byName;std::map<std::string,glm::dmat4> transforms;std::set<std::string> visiting;
        for(auto const& b:bones)byName[b.at("name").get<std::string>()]=&b;
        std::function<glm::dmat4(std::string const&)> world=[&](std::string const& name)->glm::dmat4 {
            if(auto f=transforms.find(name);f!=transforms.end())return f->second;
            if(!byName.contains(name)||!visiting.insert(name).second)return glm::dmat4(1);
            auto const& b=*byName.at(name);auto pivot=sourcePoint(triple(field(b,"pivot")));auto r=sourceAngle(triple(field(b,"rotation")));auto pos=glm::dvec3(0),scale=glm::dvec3(1);
            if(auto p=pose.find(name);p!=pose.end()){pos=sourcePoint(vec(p->second.position));r+=sourceAngle(vec(p->second.rotation));scale=vec(p->second.scale);}
            auto m=glm::translate(glm::dmat4(1),pivot+pos)*rotate(r)*glm::scale(glm::dmat4(1),scale)*glm::translate(glm::dmat4(1),-pivot);
            if(b.contains("parent"))m=world(b["parent"].get_ref<std::string const&>())*m;
            visiting.erase(name);transforms[name]=m;return m;
        };
        auto const& description = field(model,"description");
        static const Json emptyDescription = Json::object();
        double tw = geometryTextureDimension(description.is_object()?description:emptyDescription, "texture_width");
        double th = geometryTextureDimension(description.is_object()?description:emptyDescription, "texture_height");
        constexpr int indices[6][4]={{6,7,4,5},{3,2,1,0},{7,3,0,4},{2,6,5,1},{7,6,2,3},{0,1,5,4}};
        constexpr char const* faceNames[]={"south","north","west","east","up","down"};
        constexpr int mirroredFaces[2][6]={{0,1,3,2,4,5},{0,1,3,2,5,4}};
        for(auto const& b:bones) {
            auto cubes = b.find("cubes");
            auto mesh = b.find("poly_mesh");
            if ((cubes == b.end() || cubes->empty()) && mesh == b.end()) continue;
            auto const& name = b.at("name").get_ref<std::string const&>();
            if (arms) {
                auto part = arms->armParts.find(name);
                if (part == arms->armParts.end() || part->second != carrier) continue;
            }
            BoneVisual visual;
            if(auto v=visuals.find(name);v!=visuals.end())visual=v->second;
            if(visual.alpha==0)continue;
            auto transform = bake ? glm::dmat4(1) : world(name);
            std::uint32_t index = 0;
            if (bake)
                index = std::lower_bound(bake->sortedBoneNames.begin(), bake->sortedBoneNames.end(), name,
                                         [](auto const& entry, auto const& key) { return entry.first < key; })
                            ->second;
            auto emit = [&](Face const& face, bool poly, bool closed) {
                if (!bake) {
                    faces.push_back(face);
                    return;
                }
                if (bake->vertices.size() >= 200000 * 6)
                    throw std::runtime_error("Preview geometry exceeds face limit");
                auto& bone = bake->bones[index];
                auto n = glm::normalize(glm::cross(face.p[1] - face.p[0], face.p[2] - face.p[0]));
                for (int k : {0, 1, 2, 0, 2, 3}) {
                    auto const& p = face.p[k];
                    bake->vertices.push_back({float(p.x), float(p.y), float(p.z), float(face.uv[k].x / tw),
                                              float(face.uv[k].y / th), poly ? -1.f : float(face.light), float(n.x),
                                              float(n.y), float(n.z), index, poly ? 2u : unsigned(closed)});
                    for (int axis = 0; axis < 3; ++axis) {
                        float x = float(p[axis]);
                        if (!bone.hasGeometry)
                            bone.minBounds[axis] = bone.maxBounds[axis] = x;
                        else {
                            bone.minBounds[axis] = std::min(bone.minBounds[axis], x);
                            bone.maxBounds[axis] = std::max(bone.maxBounds[axis], x);
                        }
                    }
                    bone.hasGeometry = true;
                }
            };

            auto zero = glm::dvec4(0.0);
            if (transform[0] == zero && transform[1] == zero && transform[2] == zero) continue;
            auto m = transformRoot * transform;
            if (mesh != b.end() && mesh->is_object() && mesh->contains("polys") && mesh->at("polys").is_array()
                && mesh->contains("positions") && mesh->contains("uvs")) {
                auto const& points = mesh->at("positions");
                auto const& textureCoordinates = mesh->at("uvs");
                auto multiplier = mesh->value("normalized_uvs", false) ? glm::dvec2(tw, th) : glm::dvec2(1);
                for (auto const& polygon : mesh->at("polys")) {
                    if (!polygon.is_array() || polygon.size() < 3 || polygon.size() > 4) continue;
                    Face face{};
                    bool valid = true;
                    for (std::size_t vertex = 0; vertex < 4; ++vertex) {
                        auto const& indices = polygon[std::min(vertex, polygon.size() - 1)];
                        if (!indices.is_array() || indices.size() != 3 || !indices[0].is_number_unsigned()
                            || !indices[2].is_number_unsigned()) { valid = false; break; }
                        auto pointIndex = indices[0].get<std::size_t>(), uvIndex = indices[2].get<std::size_t>();
                        if (pointIndex >= points.size() || uvIndex >= textureCoordinates.size()) { valid = false; break; }
                        auto const& uv = textureCoordinates[uvIndex];
                        if (!uv.is_array() || uv.size() != 2 || !uv[0].is_number() || !uv[1].is_number()) { valid = false; break; }
                        face.p[vertex] = glm::dvec3(m * glm::dvec4(sourcePoint(triple(points[pointIndex])), 1));
                        auto texel = glm::dvec2(uv[0].get<double>(), uv[1].get<double>()) * multiplier;
                        face.uv[vertex] = {texel.x, th - texel.y};
                    }
                    if (!valid) continue;
                    auto normal = glm::cross(face.p[1] - face.p[0], face.p[2] - face.p[0]);
                    if (glm::dot(normal,normal) < 1.e-16 || faces.size() >= 200000) continue;
                    for (auto const& point : face.p) {
                        low = glm::min(low, glm::dvec2(point.x, point.y));
                        high = glm::max(high, glm::dvec2(point.x, point.y));
                    }
                    face.light = .75 + .2 * std::abs(glm::normalize(normal).z);
                    face.visual = visual;
                    face.image = &skin; face.tw = tw; face.th = th; emit(face, true, false);
                }
            }
            if (cubes == b.end()) continue;
            auto ownerInflate = b.find("inflate");
            double boneInflate = ownerInflate != b.end() && ownerInflate->is_number() ? ownerInflate->get<double>() : 0.0;
            bool boneMirror = b.value("mirror", false);
            for(auto const& cube:*cubes) {
                bool oneSided = cullFaces && (forceCutout || signedClosedCube(cube, boneInflate)) && visual.alpha == 255 && visual.color == BoneVisual{}.color;
                auto origin=triple(field(cube,"origin")),dimensions=triple(field(cube,"size"));

                auto inflateField = cube.find("inflate");
                double inflate = inflateField != cube.end() && inflateField->is_number()
                    ? inflateField->get<double>() : boneInflate;
                auto minimum = origin - glm::dvec3(inflate);
                auto maximum = origin + dimensions + glm::dvec3(inflate);
                auto cp=sourcePoint(triple(field(cube,"pivot")));auto cm=m*glm::translate(glm::dmat4(1),cp)*rotate(sourceAngle(triple(field(cube,"rotation"))))*glm::translate(glm::dmat4(1),-cp);
                glm::dvec3 v[8]={{minimum.x,minimum.y,minimum.z},{maximum.x,minimum.y,minimum.z},{maximum.x,maximum.y,minimum.z},{minimum.x,maximum.y,minimum.z},{minimum.x,minimum.y,maximum.z},{maximum.x,minimum.y,maximum.z},{maximum.x,maximum.y,maximum.z},{minimum.x,maximum.y,maximum.z}};
                for(auto& p:v)p=glm::dvec3(cm*glm::dvec4(sourcePoint(p),1));
                auto const& uv=field(cube,"uv");
                bool perFace=uv.is_object(), cubeMirror=cube.value("mirror", false);
                bool mirrorLayout=boneMirror || cubeMirror;
                auto offset=texturePair(uv);
                auto u=offset.x,vv=offset.y;
                auto a=std::floor(dimensions.x),z=std::floor(dimensions.z),h=std::floor(dimensions.y);
                double rects[6][4]={{u+z+a+z,vv+z,a,h},{u+z,vv+z,a,h},{u+z+a,vv+z,z,h},{u,vv+z,z,h},{u+z,vv,a,z},{u+z+a,vv+z,a,-z}};
                for(int f=0;f<6;++f) {
                    auto layout = mirrorLayout ? mirroredFaces[perFace][f] : f;
                    double u0=rects[layout][0],v0=rects[layout][1],uw=rects[layout][2],vh=rects[layout][3];
                    if(perFace) {
                        auto authored=uv.find(faceNames[layout]);
                        if(authored==uv.end()||!authored->is_object())continue;
                        auto pos=texturePair(field(*authored,"uv"));

                        auto sz=texturePair(field(*authored,"uv_size"));
                        u0=pos.x;v0=pos.y;uw=sz.x;vh=sz.y;
                    }
                    Face face;for(int i=0;i<4;++i)face.p[i]=v[indices[f][i]];

                    auto cross=glm::cross(face.p[1]-face.p[0],face.p[3]-face.p[0]);
                    if(glm::dot(cross,cross)<1.e-16 || (oneSided && cross.z >= 0))continue;
                    for(auto const& point:face.p){low=glm::min(low,glm::dvec2(point.x,point.y));high=glm::max(high,glm::dvec2(point.x,point.y));}
                    auto u1=u0+uw;
                    if(cubeMirror)std::swap(u0,u1);
                    face.uv[0]={u0,v0};face.uv[1]={u1,v0};face.uv[2]={u1,v0+vh};face.uv[3]={u0,v0+vh};
                    face.light=f==4?1:f==5?.6:f==1?.94:.8;face.visual=visual;face.image = &skin; face.tw = tw; face.th = th; emit(face, false, bake && (forceCutout || signedClosedCube(cube,boneInflate)));
                }
            }
        }
        if (arms && palm) {

            auto hand = carrier == "leftarm" ? locatorRules::HandSide::Left : locatorRules::HandSide::Right;
            auto side = std::string(carrier == "leftarm" ? "Left" : "Right");
            for (auto const& joint : {std::string(locatorRules::handLocatorName(hand)), side + "Hand"}) {
                bool found = false;
                for (auto const& [name, source] : arms->armBones) {
                    if (source != joint || arms->armParts.at(name) != carrier) continue;
                    auto const& bone = *byName.at(name);
                    *palm = glm::dvec3(world(name) * glm::dvec4(sourcePoint(triple(field(bone, "pivot"))), 1));
                    found = true;
                    break;
                }
                if (found) break;
            }
        }
        if (grips) {
            for (std::size_t side = 0; side < grips->slots.size(); ++side) {
                auto locator = locatorRules::handLocatorName(locatorRules::handSides[side]);
                for (auto entry : locatorRules::handGripGroup(locator, byName).copies) {
                    std::string name(entry.bone);
                    auto pivot = sourcePoint(triple(field(*byName.at(name), "pivot")));
                    grips->slots[side][entry.maskBit()] = glm::mat4(glm::translate(transformRoot * world(name), pivot));
                }
            }
        }
        if (mounts) {
            for (std::size_t side = 0; side < mounts->size(); ++side) {
                auto name = std::string(locatorRules::playerLocatorName(side == 0
                    ? locatorRules::PlayerLocator::LeftShoulder : locatorRules::PlayerLocator::RightShoulder));
                auto it = byName.find(name);
                if (it == byName.end()) continue;
                auto pivot = sourcePoint(triple(field(*it->second,"pivot")));
                (*mounts)[side] = glm::translate(transformRoot * world(name), pivot);
            }
        }
    }
};

static std::shared_ptr<PreviewRigGeometry const> bakeRig(Json const& model, bool cutout, bool compact) {
    auto rig = std::make_shared<PreviewRigGeometry>();
    auto const& src = model.at("bones");
    std::map<std::string, std::size_t> byName;
    for (std::size_t i = 0; i < src.size(); ++i) byName.emplace(src[i].at("name").get<std::string>(), i);
    std::vector<int> index(src.size(), -1);
    for (std::size_t start = 0; start < src.size(); ++start) {
        std::vector<std::size_t> chain;
        int parent = -1;
        for (auto i = start; index[i] < 0;) {
            if (index[i] == -2) break;
            chain.push_back(i);
            index[i] = -2;
            auto found = byName.find(src[i].value("parent", std::string{}));
            if (found == byName.end()) break;
            i = found->second;
            parent = index[i];
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            auto const& b = src[*it];
            auto p = sourcePoint(triple(field(b, "pivot"))), r = sourceAngle(triple(field(b, "rotation")));
            auto id = static_cast<int>(rig->bones.size());
            auto name = b.at("name").get<std::string>();
            rig->bones.push_back({name,
                                  std::max(-1, parent),
                                  {float(p.x), float(p.y), float(p.z)},
                                  {float(r.x), float(r.y), float(r.z)}});
            rig->sortedBoneNames.emplace_back(name, id);
            parent = index[*it] = id;
        }
    }
    std::sort(rig->sortedBoneNames.begin(), rig->sortedBoneNames.end());
    GeometryFaces faces;
    static TextureImage const unused{};
    faces.append(model, {}, {}, glm::dmat4(1), unused, false, cutout, nullptr, nullptr, {}, nullptr, nullptr,
                 rig.get());
    // A card never appends vertices after baking. Release vector growth slack before admitting it to the page.
    if (compact && (rig->vertices.capacity() - rig->vertices.size()) * sizeof(PreviewRigVertex) > (1u << 20))
        rig->vertices.shrink_to_fit();
    return rig;
}

PreviewRigDraw ModelPreview::rigDraw(std::size_t texture, PreviewPoseView pose, glm::dmat4 const& root,
                                     glm::dvec3& low, glm::dvec3& high) const {
    PreviewRigDraw draw;
    draw.geometry = rigGeometry;
    if (!textures.empty()) draw.skin = textures[std::min(texture, textures.size() - 1)].uv;
    draw.noLighting = noLighting;
    draw.bones.resize(rigGeometry->bones.size());
    std::vector<BonePose const*> inputs(draw.bones.size());
    auto p = pose.bones.begin();
    auto v = pose.visuals.begin();
    for (auto const& [name, i] : rigGeometry->sortedBoneNames) {
        while (p != pose.bones.end() && p->first < name) ++p;
        while (v != pose.visuals.end() && v->first < name) ++v;
        if (p != pose.bones.end() && p->first == name) inputs[i] = &p->second;
        BoneVisual visual{};
        if (v != pose.visuals.end() && v->first == name) visual = v->second;
        auto& f = draw.bones[i];
        f.color =
            std::uint32_t(visual.alpha) << 24 | visual.color[0] << 16 | visual.color[1] << 8 | visual.color[2];
        f.flags = visual.alpha == 0 ? 1 : f.color == 0xffffffff ? 2 : 0;
        draw.anyBoneTranslucent |= visual.alpha != 0 && visual.alpha != 255;
    }
    for (std::size_t i = 0; i < draw.bones.size(); ++i) {
        auto const& b = rigGeometry->bones[i];
        auto& f = draw.bones[i];
        glm::dvec3 pivot(b.pivot[0], b.pivot[1], b.pivot[2]),
            r(b.restRotation[0], b.restRotation[1], b.restRotation[2]);
        glm::dvec3 pos(0), scale(1);
        if (auto* input = inputs[i]) {
            pos = sourcePoint(vec(input->position));
            r += sourceAngle(vec(input->rotation));
            scale = vec(input->scale);
        }
        glm::dmat4 parent = b.parent < 0 ? root : glm::dmat4(glm::make_mat4(draw.bones[b.parent].world));
        auto world = glm::translate(parent, pivot + pos) * rotate(r) * glm::scale(glm::dmat4(1), scale);
        world = glm::translate(world, -pivot);
        glm::mat4 matrix(world);
        std::memcpy(f.world, glm::value_ptr(matrix), sizeof(f.world));
        if (world[0] == glm::dvec4(0) && world[1] == glm::dvec4(0) && world[2] == glm::dvec4(0)) f.flags |= 1;
        if (!b.hasGeometry || (f.flags & 1)) continue;
        // Center plus absolute transformed half-extents equals the extrema of all eight AABB corners.
        glm::dvec3 lo(b.minBounds[0], b.minBounds[1], b.minBounds[2]),
            hi(b.maxBounds[0], b.maxBounds[1], b.maxBounds[2]);
        glm::dvec3 center(world * glm::dvec4((hi + lo) * .5, 1)), half = (hi - lo) * .5;
        auto extent = glm::abs(glm::dvec3(world[0])) * half.x + glm::abs(glm::dvec3(world[1])) * half.y +
                      glm::abs(glm::dvec3(world[2])) * half.z;
        low = glm::min(low, center - extent);
        high = glm::max(high, center + extent);
    }
    draw.projZ[0] = high.z >= low.z ? float(high.z) : 0.f;
    draw.projZ[1] = high.z > low.z ? float(1. / (high.z - low.z)) : 0.f;
    return draw;
}

PreviewRigDraw ModelPreview::catalogRigDraw(std::size_t texture, PreviewPose const& pose, float width,
                                            float height) const {
    namespace card = ui::catalogProjection;
    auto root = glm::scale(glm::dmat4(1), glm::dvec3(-1)) * rotate({card::pitch(catalogFixedRotation), 0, 0}) *
                rotate({0, 180. - card::bodyYaw(catalogFixedRotation), 0});
    root = glm::translate(root, {0, .01 * card::modelUnitsPerBlock, 0});
    root = glm::scale(root, {catalogWidthScale, catalogHeightScale, catalogWidthScale});
    glm::dvec3 low(DBL_MAX), high(-DBL_MAX);
    auto d = rigDraw(texture, {pose.bones, pose.visuals}, root, low, high);
    d.projXY[0] = float(2 * card::pixelsPerBlock / card::modelUnitsPerBlock / width);
    d.projXY[1] = float(-2 * card::pixelsPerBlock / card::modelUnitsPerBlock / height);
    d.projXY[3] = float(-(card::nameSpace + 40. + 2 * card::yOffset(catalogFixedRotation)) / height);
    return d;
}

PreviewRigDraw ModelPreview::libraryRigDraw(std::string const& clip, double time, PreviewCamera const& view,
                                            std::size_t texture) const {
    auto root = glm::scale(glm::dmat4(1), glm::dvec3(-1)) * rotate({view.pitch, 0, 0}) * rotate({0, view.yaw, 0});
    root = glm::translate(root, {0, ui::javaLibraryModelLiftBlocks * ui::javaLibraryModelUnitsPerBlock, 0});
    root = glm::scale(root, {catalogWidthScale, catalogHeightScale, catalogWidthScale});
    glm::dvec3 low(DBL_MAX), high(-DBL_MAX);
    auto d = rigDraw(texture, samplePose(clip, time, texture, &view), root, low, high);
    auto origin = ui::javaLibraryProject(view, {0, 0, 0}), unit = ui::javaLibraryProject(view, {1, 1, 0}) - origin;
    d.projXY[0] = float(2 * unit.x);
    d.projXY[1] = float(-2 * unit.y);
    d.projXY[2] = float(2 * origin.x - 1);
    d.projXY[3] = float(1 - 2 * origin.y);
    return d;
}

PreviewRigDraw ModelPreview::frameRigDraw(std::string const& clip, double time, PreviewCamera const& view,
                                          std::size_t texture, float aspect, bool javaFraming) const {
    glm::dvec3 low(DBL_MAX), high(-DBL_MAX);
    auto d = rigDraw(texture, samplePose(clip, time, texture),
                     rotate({10. - view.pitch, 0, 0}) * rotate({0, 180. + view.yaw, 0}), low, high);
    d.cullOneSided = true;
    if (high.x < low.x) return d;
    auto c = (low + high) * .5;
    auto fill = javaFraming ? std::min(double(ui::javaPreviewFill) * view.zoom, double(ui::javaPreviewMaxFill))
                            : FrameFill * view.zoom;
    aspect = aspect > 0 ? aspect : 1.f;
    double k = 2 * fill / std::max({1., high.y - low.y, (high.x - low.x) / aspect});
    auto pan = javaFraming && view.zoom > 0 ? fill / (FrameFill * view.zoom) : 1.;
    d.projXY[0] = float(k / aspect);
    d.projXY[1] = float(k);
    d.projXY[2] = float(2 * view.panX * pan - c.x * k / aspect);
    d.projXY[3] = float(-2 * view.panY * pan - c.y * k - (javaFraming ? 2 * ui::javaPreviewCenterY - 1 : 0));
    return d;
}

std::vector<GunArmVertex> gunArmVertices(ClientGeometry const& geometry, bool left) {
    auto const& model = geometry.document.at("minecraft:geometry").at(0);
    GeometryFaces mesh;
    static TextureImage const unusedSkin{};
    glm::dvec3 palm(std::numeric_limits<double>::quiet_NaN());
    mesh.append(model, {}, {}, glm::dmat4(1), unusedSkin, false, false, nullptr,
        &geometry, left ? "leftarm" : "rightarm", &palm);

    auto armPoint = [](glm::dvec3 p) { return glm::vec3(-p.x, 22.0 - p.y, p.z); };
    float sign = left ? 1.f : -1.f;
    glm::vec3 shoulder(5.f * sign, 0.f, 0.f), contact(6.f * sign, 10.f, 0.f);
    glm::vec3 offset{};
    float scale = 1.f;
    if (std::isfinite(palm.x) && std::isfinite(palm.y) && std::isfinite(palm.z)) {
        auto source = armPoint(palm);
        auto length = glm::length(source - shoulder);
        if (length > .01f) {
            scale = glm::length(contact - shoulder) / length;
            offset = contact - (shoulder + scale * (source - shoulder));
        }
    }
    auto position = [&](glm::dvec3 point) { return (shoulder + scale * (armPoint(point) - shoulder) + offset) / 16.f; };
    std::vector<GunArmVertex> result;
    result.reserve(mesh.faces.size() * 4);
    for (auto const& face : mesh.faces) {
        auto normal = glm::cross(position(face.p[1]) - position(face.p[0]), position(face.p[2]) - position(face.p[0]));
        if (glm::dot(normal, normal) < 1.e-12f) continue;
        normal = glm::normalize(normal);
        for (unsigned i = 0; i < 4; ++i)
            result.push_back({position(face.p[i]), normal, glm::vec2(face.uv[i] / glm::dvec2(face.tw, face.th))});
    }
    return result;
}
GeometryFaces ModelPreview::collect(std::string const& clip, double time, PreviewCamera const& view,
    std::size_t texture, PreviewPose const* live, PreviewShoulders shoulders, PreviewHandGrips* grips) const {
    GeometryFaces geometryFrame;
    if (!geometry) return geometryFrame;
    auto& [faces, low, high] = geometryFrame;
    auto const& image=*textures[std::min(texture,textures.size()-1)].uv;
    auto const& model=geometry->at("minecraft:geometry").at(0);
    auto frame = live ? PreviewPoseView{live->bones, live->visuals} : samplePose(clip, time, texture);

    auto camera = rotate({10.0 - view.pitch, 0, 0}) * rotate({0, 180.0 + view.yaw, 0});
    std::array<std::optional<glm::dmat4>, 2> mounts{};
    geometryFrame.append(model, frame.bones, frame.visuals, camera, image, true, forceCutout,
        live ? &mounts : nullptr, nullptr, {}, nullptr, live ? grips : nullptr);
    auto playerLow = low, playerHigh = high;
    if (shoulders.model && shoulders.pose) {
        for (std::size_t side = 0; side < mounts.size(); ++side) {
            if (!mounts[side] || !shoulders.skins[side]) continue;
            auto start = faces.size();
            auto bodyLow = low, bodyHigh = high;
            try {
                geometryFrame.append(*shoulders.model, *shoulders.pose, {}, *mounts[side], *shoulders.skins[side], true, false, nullptr);
            } catch (Json::exception const&) {

                faces.resize(start);
                low = bodyLow;
                high = bodyHigh;
            }
        }
    }
    low = playerLow;
    high = playerHigh;
    return geometryFrame;
}

namespace {
template<class ProjectXY>
PreviewMesh projectFaces(std::vector<Face> const& faces, ProjectXY projectXY, bool noLighting) {
    PreviewMesh output;

    double nearZ = std::numeric_limits<double>::lowest(), farZ = std::numeric_limits<double>::max();
    std::vector<std::pair<double, std::size_t>> order;
    order.reserve(faces.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        auto const& p = faces[i].p;
        auto depth = p[0].z + p[1].z + p[2].z + p[3].z;
        if (!std::isfinite(depth)) continue;
        order.emplace_back(depth, i);
        for (auto const& point : p) {
            nearZ = std::max(nearZ, point.z);
            farZ = std::min(farZ, point.z);
        }
    }
    std::sort(order.begin(), order.end());
    output.vertices.reserve(order.size() * 6);
    for (auto const& entry : order) {
        auto const& face = faces[entry.second];
        auto channel = [&](int n) { return static_cast<std::uint32_t>(face.visual.color[n] * (noLighting ? 1.0 : face.light)); };
        auto color = (std::uint32_t(face.visual.alpha) << 24) | (channel(0) << 16) | (channel(1) << 8) | channel(2);
        PreviewMeshVertex quad[4];
        for (int i = 0; i < 4; ++i) {
            auto const& p = face.p[i];
            auto const xy = projectXY(p);
            quad[i] = {static_cast<float>(xy.x), static_cast<float>(xy.y),
                       nearZ == farZ ? .5f : static_cast<float>((nearZ - p.z) / (nearZ - farZ)),
                       static_cast<float>(face.uv[i].x / face.tw), static_cast<float>(face.uv[i].y / face.th), color};
        }
        for (int i : {1, 2}) {
            auto a = quad[0], b = quad[i], c = quad[i+1];

            auto cross = (b.x-a.x)*(c.y-a.y) - (c.x-a.x)*(b.y-a.y);
            if (!std::isfinite(cross) || cross == 0) continue;
            if (cross > 0) std::swap(b,c);
            output.vertices.insert(output.vertices.end(), {a,b,c});
        }
    }
    return output;
}

PreviewMesh projectMesh(GeometryFaces const& frame, PreviewCamera const& view,
    double frameAspect, double fill, bool noLighting) {
    auto const& low = frame.low;
    auto const& high = frame.high;
    if (frame.faces.empty() || !std::isfinite(high.x - low.x) || !std::isfinite(high.y - low.y)) return {};
    auto center = (high + low) * .5;
    double scale = fill * view.zoom / std::max({high.y - low.y, (high.x - low.x) / frameAspect, 1.0});
    return projectFaces(frame.faces, [&](glm::dvec3 const& p) {
        return glm::dvec2(.5 + view.panX + (p.x - center.x) * (scale / frameAspect),
                         .5 + view.panY - (p.y - center.y) * scale);
    }, noLighting);
}
}
PreviewMesh ModelPreview::mesh(std::string const& clip, double time, PreviewCamera const& view, std::size_t texture, PreviewPose const* live) const {
    PreviewMesh output;
    if (textures.empty()) return output;
    output.skin = textures[std::min(texture, textures.size() - 1)].uv;
    if (!live) { output.background = background; output.foreground = foreground; }
    auto geometryFrame = collect(clip, time, view, texture, live, {});
    auto vertices = projectMesh(geometryFrame, view, 1.0, 1.0 - 16.0 / BodyFramePixels, noLighting);
    output.vertices = std::move(vertices.vertices);
    return output;
}
PreviewMesh ModelPreview::meshInFrame(std::string const& clip, double time, PreviewCamera const& view,
    std::size_t texture, float frameAspect, PreviewPose const* live) const {
    PreviewMesh output;
    if (textures.empty()) return output;
    output.skin = textures[std::min(texture, textures.size() - 1)].uv;
    if (!live) { output.background = background; output.foreground = foreground; }
    auto geometryFrame = collect(clip, time, view, texture, live, {});
    auto vertices = projectMesh(geometryFrame, view, frameAspect > 0 ? frameAspect : 1.0, FrameFill, noLighting);
    output.vertices = std::move(vertices.vertices);
    return output;
}
GeometryFaces ModelPreview::collectLibrary(std::string const& clip, double time, PreviewCamera const& view,
    TextureImage const& skin, std::size_t texture) const {
    if (!geometry) return {};
    auto pose = samplePose(clip, time, texture, &view);

    auto root = glm::scale(glm::dmat4(1), glm::dvec3(-1)) * rotate({view.pitch, 0, 0}) * rotate({0, view.yaw, 0});
    root = glm::translate(root, glm::dvec3(0, ui::javaLibraryModelLiftBlocks * ui::javaLibraryModelUnitsPerBlock, 0));
    root = glm::scale(root, glm::dvec3(catalogWidthScale, catalogHeightScale, catalogWidthScale));
    GeometryFaces frame;
    frame.append(geometry->at("minecraft:geometry").at(0), pose.bones, pose.visuals, root, skin, false, forceCutout, nullptr);
    return frame;
}

PreviewMesh ModelPreview::meshInLibrary(std::string const& clip, double time, PreviewCamera const& view,
    std::size_t texture) const {
    if (textures.empty()) return {};
    auto skin = textures[std::min(texture, textures.size() - 1)].uv;
    if (!skin) return {};
    auto frame = collectLibrary(clip, time, view, *skin, texture);
    auto mesh = projectFaces(frame.faces, [&](glm::dvec3 const& p) { return ui::javaLibraryProject(view, p); }, noLighting);
    mesh.skin = std::move(skin);
    return mesh;
}

PreviewMesh ModelPreview::meshInCatalogCard(std::size_t texture, PreviewPose const& pose, float width, float height) const {
    if (!geometry || textures.empty()) return {};
    auto skin = textures[std::min(texture, textures.size() - 1)].uv;
    if (!skin) return {};
    namespace card = ui::catalogProjection;
    bool const fixed = catalogFixedRotation;

    constexpr double liftBlocks = 0.01;
    auto root = rotate({card::pitch(fixed), 0, 0}) * rotate({0, 180.0 - card::bodyYaw(fixed), 0});
    root = glm::translate(root, glm::dvec3(0, liftBlocks * card::modelUnitsPerBlock, 0));
    root = glm::scale(root, glm::dvec3(catalogWidthScale, catalogHeightScale, catalogWidthScale));

    root = glm::scale(glm::dmat4(1), glm::dvec3(-1)) * root;
    GeometryFaces geometryFrame;
    geometryFrame.append(geometry->at("minecraft:geometry").at(0), pose.bones, pose.visuals,
        root, *skin, false, forceCutout, nullptr);
    constexpr double pixelsPerUnit = card::pixelsPerBlock / card::modelUnitsPerBlock;

    auto result = projectFaces(geometryFrame.faces, [&](glm::dvec3 const& p) {
        return glm::dvec2((width / 2.0 + p.x * pixelsPerUnit) / width,
                         ((height + card::nameSpace) / 2.0 + 20 + card::yOffset(fixed) + p.y * pixelsPerUnit) / height);
    }, noLighting);
    result.skin = std::move(skin);
    return result;
}
namespace {
void projectHandGrips(PreviewHandGrips& grips, double scale, glm::dvec2 center,
    int size, PreviewCamera const& view) {
    auto const ratio = scale / size;
    double const panRatio = static_cast<double>(ModelPreview::BodyFramePixels) / size;
    auto projection = glm::translate(glm::dmat4(1), glm::dvec3(
        .5 + panRatio * view.panX - center.x * ratio,
        .5 + panRatio * view.panY + center.y * ratio, 0));
    projection = glm::scale(projection, glm::dvec3(ratio, -ratio, ratio));
    for (auto& hand : grips.slots)
        for (auto& grip : hand)
            if (grip) *grip = glm::mat4(projection * glm::dmat4(*grip));
}

void rasterizeFaces(TextureImage& result, std::vector<Face> const& faces, auto projectXY, bool noLighting) {
    int const width = static_cast<int>(result.width), height = static_cast<int>(result.height);
    std::vector<double> depth(result.width * result.height, std::numeric_limits<double>::lowest());
    for (auto const& face : faces) for (int tri = 0; tri < 2; ++tri) {
        auto const& image = *face.image;
        double tw = face.tw, th = face.th;
        int ids[3] = {0, tri ? 2 : 1, tri ? 3 : 2}; glm::dvec3 p[3]; glm::dvec2 uv[3];
        for (int i = 0; i < 3; ++i) {
            auto const& source = face.p[ids[i]];
            auto const xy = projectXY(source);
            p[i] = {xy.x, xy.y, source.z};
            uv[i] = face.uv[ids[i]];
        }
        double area = (p[1].x-p[0].x)*(p[2].y-p[0].y)-(p[1].y-p[0].y)*(p[2].x-p[0].x);
        if (std::abs(area) < .000001) continue;

        auto minX = static_cast<int>(std::clamp(std::floor(std::min({p[0].x,p[1].x,p[2].x})), 0., double(width)));
        auto maxX = static_cast<int>(std::clamp(std::ceil(std::max({p[0].x,p[1].x,p[2].x})), -1., double(width - 1)));
        auto minY = static_cast<int>(std::clamp(std::floor(std::min({p[0].y,p[1].y,p[2].y})), 0., double(height)));
        auto maxY = static_cast<int>(std::clamp(std::ceil(std::max({p[0].y,p[1].y,p[2].y})), -1., double(height - 1)));
        for (int y = minY; y <= maxY; ++y) for (int x = minX; x <= maxX; ++x) {
            double b = ((x+.5-p[0].x)*(p[2].y-p[0].y)-(y+.5-p[0].y)*(p[2].x-p[0].x))/area;
            double c = ((p[1].x-p[0].x)*(y+.5-p[0].y)-(p[1].y-p[0].y)*(x+.5-p[0].x))/area, a = 1-b-c;
            if (a<0 || b<0 || c<0) continue;
            double z = a*p[0].z + b*p[1].z + c*p[2].z;
            auto pixel = y*width+x;
            if (z < depth[pixel]) continue;
            auto t = uv[0]+b*(uv[1]-uv[0])+c*(uv[2]-uv[0]);
            int tx = std::clamp(static_cast<int>(t.x/tw*image.width), 0, static_cast<int>(image.width)-1);
            int ty = std::clamp(static_cast<int>(t.y/th*image.height), 0, static_cast<int>(image.height)-1);
            auto offset = (ty*image.width+tx)*4;
            if (image.rgba[offset+3] < 32) continue;
            depth[pixel] = z;
            for (int k = 0; k < 3; ++k)
                result.rgba[pixel*4+k] = static_cast<unsigned char>(image.rgba[offset+k]*(noLighting ? 1.0 : face.light)*face.visual.color[k]/255);
            result.rgba[pixel*4+3] = static_cast<unsigned char>(image.rgba[offset+3]*face.visual.alpha/255);
        }
    }
}
}

TextureImage ModelPreview::renderInLibrary(std::string const& clip, double time, PreviewCamera const& view,
    std::size_t texture, unsigned width, unsigned height) const {
    TextureImage result{"", width, height, {}, std::vector<unsigned char>(std::size_t(width) * height * 4), "rgba"};
    if (!width || !height || textures.empty()) return result;
    auto const& skin = textures[std::min(texture, textures.size() - 1)].uv;
    if (!skin) return result;
    auto frame = collectLibrary(clip, time, view, *skin, texture);
    rasterizeFaces(result, frame.faces, [&](glm::dvec3 const& p) {
        return ui::javaLibraryProject(view, p) * glm::dvec2(width, height);
    }, noLighting);
    return result;
}

TextureImage ModelPreview::render(std::string clip,double time,PreviewCamera const& view,std::size_t texture,
    bool decorations, PreviewPose const* live, PreviewShoulders shoulders, PreviewHandGrips* grips) const {
    if (grips) *grips = {};
    PreviewHandGrips bodyGrips;

    bool perched = live && (shoulders.skins[0] || shoulders.skins[1]);
    int size = BodyFramePixels + (perched ? BodyFramePixels / 2 : 0);
    TextureImage result;result.width=size;result.height=size;result.rgba.resize(size*size*4);result.format="rgba";
    if(textures.empty())return result;
    auto [faces, low, high] = collect(clip, time, view, texture, live, shoulders, grips ? &bodyGrips : nullptr);
    auto finish = [&]() -> TextureImage {
        if (decorations && background) {
            auto model = std::move(result.rgba);
            result.rgba.resize(size * size * 4);
            TextureImage layer;
            layer.width = size; layer.height = size; layer.rgba = std::move(model);
            composite(result, *background);
            composite(result, layer);
        }
        if (decorations && foreground) composite(result, *foreground);
        return std::move(result);
    };
    if(faces.empty()||!std::isfinite(high.x-low.x)||!std::isfinite(high.y-low.y))return finish();
    double scale=(BodyFramePixels-16)/std::max({high.x-low.x,high.y-low.y,1.0})*view.zoom;auto center=(high+low)*.5;
    if (grips) {
        projectHandGrips(bodyGrips, scale, center, size, view);
        *grips = std::move(bodyGrips);
    }
    rasterizeFaces(result, faces, [&](glm::dvec3 const& p) {
        return glm::dvec2((p.x-center.x)*scale+size*.5+BodyFramePixels*view.panX,
            size*.5+BodyFramePixels*view.panY-(p.y-center.y)*scale);
    }, noLighting);
    return finish();
}
}
