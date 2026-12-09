#include "ClientGeometry.h"
#include "LocatorRules.h"
#include <array>
#include <algorithm>
#include <cmath>

namespace ysm {
double geometryTextureDimension(Json const& description, char const* key) {
    double value = description.is_object() ? description.value(key, 64.0) : 64.0;
    return value == 0 ? 64.0 : value;
}
static void translate(Json& value, std::array<double, 3> const& offset) {
    if (!value.is_array() || value.size() != 3) return;
    for (int axis = 0; axis < 3; ++axis) value[axis] = value[axis].get<double>() + offset[axis];
}
static void rescaleUV(Json& cube, std::array<double, 2> const& factor) {
    if (!cube.contains("uv")) return;
    auto& uv = cube["uv"];
    if (uv.is_array()) {
        auto size = cube.at("size").get<std::array<double, 3>>();
        double x = std::floor(size[0]), y = std::floor(size[1]), z = std::floor(size[2]);
        double u = uv[0], v = uv[1];
        uv = {{"east", {{"uv", {u, v + z}}, {"uv_size", {z, y}}}},
            {"west", {{"uv", {u + z + x, v + z}}, {"uv_size", {z, y}}}},
            {"north", {{"uv", {u + z, v + z}}, {"uv_size", {x, y}}}},
            {"south", {{"uv", {u + z + x + z, v + z}}, {"uv_size", {x, y}}}},
            {"up", {{"uv", {u + z, v}}, {"uv_size", {x, z}}}},
            {"down", {{"uv", {u + z + x, v + z}}, {"uv_size", {x, -z}}}}};
    }
    for (auto& face : uv) for (auto key : {"uv", "uv_size"}) if (face.contains(key))
        for (int axis = 0; axis < 2; ++axis) face[key][axis] = face[key][axis].get<double>() * factor[axis];
}
bool signedClosedCube(Json const& cube, double boneInflate) {
    auto size = cube.find("size");
    auto uv = cube.find("uv");
    if (size == cube.end() || !size->is_array() || size->size() != 3 || uv == cube.end()) return false;
    auto field = cube.find("inflate");
    double inflate = field != cube.end() && field->is_number() ? field->get<double>() : boneInflate;
    bool signedExtent = false;
    for (auto const& axis : *size) {
        if (!axis.is_number()) return false;
        double extent = axis.get<double>() + 2 * inflate;
        if (extent == 0) return false;
        if (extent < 0) signedExtent = true;
    }
    if (!signedExtent) return false;
    if (uv->is_array()) return uv->size() == 2;
    if (!uv->is_object()) return false;
    for (auto face : {"north", "south", "east", "west", "up", "down"}) {
        auto declaration = uv->find(face);
        if (declaration == uv->end() || !declaration->is_object()) return false;
    }
    return true;
}
static void stabilizePackedEdgeUvs(Json& mesh, std::array<unsigned, 2> const& pixels) {
    if (!mesh.value("normalized_uvs", false)) return;
    auto& uvs = mesh.at("uvs");
    std::map<std::pair<std::size_t, unsigned>, std::size_t> adjusted;
    for (auto& face : mesh.at("polys")) {
        if (face.empty()) continue;
        auto const first = uvs.at(face.front().at(2).get<std::size_t>()).get<std::array<double, 2>>();
        unsigned axes = 0;
        for (unsigned axis = 0; axis < 2; ++axis) {
            if ((first[axis] == 0 || first[axis] == 1) && std::ranges::all_of(face, [&](Json const& corner) {
                return uvs.at(corner.at(2).get<std::size_t>()).at(axis) == first[axis];
            })) axes |= 1u << axis;
        }
        if (!axes) continue;

        for (auto& corner : face) {
            auto index = corner.at(2).get<std::size_t>();
            auto [entry, inserted] = adjusted.try_emplace({index, axes}, uvs.size());
            if (inserted) {
                auto uv = uvs.at(index).get<std::array<double, 2>>();
                for (unsigned axis = 0; axis < 2; ++axis) if (axes & (1u << axis)) {
                    double halfTexel = 0.5 / pixels[axis];
                    uv[axis] = uv[axis] == 0 ? halfTexel : 1 - halfTexel;
                }
                uvs.push_back(uv);
            }
            corner[2] = entry->second;
        }
    }
}
static void stabilizeEdgePointUvs(Json& geometry, ModelTexture const& texture, bool packedPlayer = false) {
    if (!texture.uv || !texture.uv->width || !texture.uv->height) return;
    auto const& desc = geometry.at("description");
    std::array dimensions{geometryTextureDimension(desc, "texture_width"), geometryTextureDimension(desc, "texture_height")};
    std::array pixels{texture.uv->width, texture.uv->height};
    for (auto& bone : geometry.at("bones")) {
        if (packedPlayer) if (auto mesh = bone.find("poly_mesh"); mesh != bone.end())
            stabilizePackedEdgeUvs(*mesh, pixels);
        auto cubes = bone.find("cubes");
        if (cubes == bone.end()) continue;
        for (auto& cube : *cubes) {
            auto faces = cube.find("uv");
            if (faces == cube.end() || !faces->is_object()) continue;
            for (auto& face : *faces) {
                auto pos = face.find("uv"), size = face.find("uv_size");
                if (pos == face.end() || !pos->is_array() || pos->size() != 2 ||
                    size == face.end() || !size->is_array() || size->size() != 2 || (*size)[0] != 0 || (*size)[1] != 0) continue;

                for (int axis = 0; axis < 2; ++axis) {
                    auto& uv = (*pos)[axis];
                    double halfTexel = dimensions[axis] / (2.0 * pixels[axis]);
                    if (uv == 0) uv = halfTexel;
                    else if (uv == dimensions[axis]) uv = dimensions[axis] - halfTexel;
                }
            }
        }
    }
}
static void isolatePackedSurfaces(ClientGeometry& result, TextureImage const* transparentFaces = nullptr);
static void isolateSignedCubes(ClientGeometry& result) {
    auto& bones = result.document.at("minecraft:geometry").at(0).at("bones");
    Json leaves = Json::array();
    for (auto& bone : bones) {
        auto cubes = bone.find("cubes");
        if (cubes == bone.end() || cubes->empty()) continue;
        auto inflate = bone.value("inflate", 0.0);
        auto signedCube = [inflate](Json const& c) { return signedClosedCube(c, inflate); };
        auto count = static_cast<std::size_t>(std::count_if(cubes->begin(), cubes->end(), signedCube));
        if (!count) continue;
        auto name = bone.at("name").get<std::string>();
        if (count == cubes->size() && !bone.contains("poly_mesh") && !bone.contains("texture_meshes")) {
            result.oneSidedParts.insert(name);
            continue;
        }

        auto leaf = "__ysm_signed_" + std::to_string(leaves.size());
        Json part = {{"name", leaf}, {"parent", name}, {"pivot", bone.value("pivot", Json::array({0,0,0}))},
            {"cubes", Json::array()}};
        Json remaining = Json::array();
        for (auto& cube : *cubes) (signedCube(cube) ? part["cubes"] : remaining).push_back(std::move(cube));
        *cubes = std::move(remaining);
        for (auto key : {"mirror", "inflate", "neverRender", "material"})
            if (bone.contains(key)) part[key] = bone.at(key);
        auto owner = result.opacityParts.find(name);
        result.opacityParts[leaf] = owner == result.opacityParts.end() ? name : owner->second;
        if (auto arm = result.armParts.find(name); arm != result.armParts.end()) result.armParts[leaf] = arm->second;
        result.oneSidedParts.insert(leaf);
        leaves.push_back(std::move(part));
    }
    for (auto& leaf : leaves) bones.push_back(std::move(leaf));
}
static void isolateOpacityParts(ClientGeometry& result) {
    auto& bones = result.document.at("minecraft:geometry").at(0).at("bones");
    std::set<std::string> parents;
    for (auto const& bone : bones) if (bone.contains("parent")) parents.insert(bone.at("parent"));
    Json leaves = Json::array();
    for (auto& bone : bones) {
        auto name = bone.at("name").get<std::string>();
        if (!result.bodyBones.contains(name) && !result.armBones.contains(name)) continue;
        if (!bone.contains("cubes") && !bone.contains("poly_mesh") && !bone.contains("texture_meshes")) continue;
        if (!parents.contains(name) && !bone.contains("locators") && !result.itemLocators.contains(name)
            && !name.starts_with("__ysm_rightitem") && !name.starts_with("__ysm_leftitem")) {
            result.opacityParts[name] = name;
            continue;
        }

        auto leaf = "__ysm_surface_" + std::to_string(leaves.size());
        Json part = {{"name", leaf}, {"parent", name}, {"pivot", bone.value("pivot", Json::array({0, 0, 0}))}};
        for (auto key : {"cubes", "poly_mesh", "texture_meshes"}) if (bone.contains(key)) {
            part[key] = std::move(bone.at(key));
            bone.erase(key);
        }
        for (auto key : {"mirror", "inflate", "neverRender", "material"})
            if (bone.contains(key)) part[key] = bone.at(key);
        result.opacityParts[leaf] = name;
        if (result.oneSidedParts.erase(name)) result.oneSidedParts.insert(leaf);
        if (auto found = result.armParts.find(name); found != result.armParts.end()) result.armParts[leaf] = found->second;
        leaves.push_back(std::move(part));
    }
    for (auto& leaf : leaves) bones.push_back(std::move(leaf));
}
std::array<unsigned, 2> ClientGeometry::visibleHandMasks(Pose const& pose) const {
    auto masks = handDrawMasks;
    auto boneVisible = [&pose](std::string const& bone) {
        auto it = pose.find(bone);
        return it == pose.end() || drawableLocatorScale(it->second.scale);
    };
    for (std::size_t side = 0; side < masks.size(); ++side) {
        auto const& chains = handLocatorChains[side];
        auto const& primary = chains[0];
        // A clip can hide the held item at the locator while leaving its arm visible.
        if (redundantHandCopies[side] && !primary.empty()
            && std::all_of(primary.begin() + 1, primary.end(), boneVisible))
            masks[side] &= ~redundantHandCopies[side];

        for (unsigned i = 0; i < chains.size(); ++i) {
            auto bit = 1u << i;
            if ((masks[side] & bit) && !std::ranges::all_of(chains[i], boneVisible))
                masks[side] &= ~bit;
        }
    }
    return masks;
}
namespace {
bool shareArmAncestor(locatorRules::HandSide side, std::vector<std::string> const& primary,
                      std::vector<std::string> const& copy) {
    std::string_view prefix = side == locatorRules::HandSide::Right ? "Right" : "Left";
    return std::ranges::any_of(primary, [&](std::string const& bone) {
        auto name = locatorRules::strippedBoneName(bone);
        if (!name.starts_with(prefix)) return false;
        name.remove_prefix(prefix.size());
        return (name == "Arm" || name == "ForeArm" || name == "Hand")
            && std::ranges::find(copy, bone) != copy.end();
    });
}

using HandCopySlots = std::map<std::string_view, std::pair<unsigned, unsigned>>;
void removeAnimatedHandCopies(HandCopySlots& copies, Json const& animations) {
    // Read the authored groups before bodyAnimations() inserts default weapon tracks.
    for (auto const& group : animations) {
        for (auto const& clip : group.at("animations")) {
            if (copies.empty()) return;
            auto tracks = clip.find("bones");
            if (tracks == clip.end() || !tracks->is_object()) continue;
            for (auto const& [name, track] : tracks->items()) copies.erase(name);
        }
    }
}
struct ArmSection {
    std::map<std::string, Json const*> bones;
    bool drawable = false;
};

bool hasArmMesh(Json const& bone) {
    for (char const* key : {"cubes", "poly_mesh", "texture_meshes"}) {
        auto found = bone.find(key);
        if (found != bone.end() && !found->empty()) return true;
    }
    return false;
}

ArmSection armSection(Json const& geometry, std::string const& rootName) {
    ArmSection result;
    auto source = geometry.find("bones");
    if (source == geometry.end() || !source->is_array()) return result;
    std::map<std::string, std::vector<Json const*>> children;
    std::vector<Json const*> pending;
    for (auto const& bone : *source) {
        if (bone.at("name") == rootName) pending.push_back(&bone);
        else children[bone.value("parent", "")].push_back(&bone);
    }
    while (!pending.empty()) {
        auto const* bone = pending.back();
        pending.pop_back();
        auto name = bone->at("name").get<std::string>();
        if (!result.bones.emplace(name, bone).second) continue;
        result.drawable |= hasArmMesh(*bone);
        auto next = children.find(name);
        if (next != children.end()) pending.insert(pending.end(), next->second.begin(), next->second.end());
    }
    return result;
}
}
ClientGeometry ClientGeometry::build(ModelPack const& pack) {
    ClientGeometry result;
    result.document = pack.renderGeometry();
    auto& geometry = result.document.at("minecraft:geometry").at(0);
    auto const& bodySource = pack.mainGeometry.at("minecraft:geometry").at(0);
    auto authored = pack.armGeometry.find("minecraft:geometry");
    Json const* handSource = (authored != pack.armGeometry.end() && authored->is_array() && !authored->empty())
        ? &authored->front() : nullptr;
    auto& bones = geometry.at("bones");
    std::map<std::string, std::string> renamed;
    std::map<std::string, std::string> nativeNames;
    std::map<std::string, std::string> parents;
    for (auto const& bone : bones) parents.emplace(bone.at("name").get<std::string>(), bone.value("parent", ""));

    std::vector<std::string> sourceNames;
    sourceNames.reserve(bones.size());
    for (auto const& bone : bones) sourceNames.push_back(bone.at("name").get<std::string>());
    HandCopySlots redundantCopies;
    for (auto side : locatorRules::handSides) {
        auto const nativeName = std::string(locatorRules::handNativeName(side));
        auto group = locatorRules::handGripGroup(side, sourceNames);
        if (!group.unmapped.empty()) {
            auto& ignored = result.unmappedHandLocators[nativeName];
            for (auto const& name : group.unmapped) ignored.emplace_back(name);
        }
        if (group.copies.empty()) continue;
        auto const hand = side == locatorRules::HandSide::Left ? 1u : 0u;
        auto& mask = result.handDrawMasks[hand];
        auto& chains = result.handLocatorChains[hand];
        for (auto const& entry : group.copies) {
            nativeNames[std::string(entry.bone)] = locatorRules::attachableGripBone(nativeName, entry.copy);
            if (!entry.copy) result.itemLocators[nativeName] = std::string(entry.bone);
            mask |= 1u << entry.maskBit();
            auto& chain = chains[entry.maskBit()];
            std::string bone(entry.bone);
            while (!bone.empty()) {
                if (chain.size() >= parents.size()) throw std::runtime_error("Cyclic hand locator hierarchy");
                chain.push_back(bone);
                bone = parents.at(bone);
            }
        }
        if (chains[0].empty() || chains[0].front() != locatorRules::handLocatorName(side)) continue;
        for (auto const& entry : group.copies) {
            auto const bit = entry.maskBit();
            if (entry.copy >= 2 && shareArmAncestor(side, chains[0], chains[bit]))
                redundantCopies.emplace(entry.bone, std::pair{hand, bit});
        }
    }
    if (!redundantCopies.empty()) removeAnimatedHandCopies(redundantCopies, pack.animations);
    for (auto const& [name, slot] : redundantCopies)
        result.redundantHandCopies[slot.first] |= 1u << slot.second;

    auto const elytraBoneName = std::string(locatorRules::playerLocatorName(locatorRules::PlayerLocator::Elytra));
    auto elytraGroup = locatorRules::locatorGroup(elytraBoneName, sourceNames);
    for (auto const& name : elytraGroup) result.elytraLocators.emplace_back(name);
    std::string elytraName;
    if (std::ranges::any_of(elytraGroup, [&elytraBoneName](auto name) { return name == elytraBoneName; }))
        elytraName = elytraBoneName;
    else if (!elytraGroup.empty()) elytraName = std::string(elytraGroup.front());
    if (!elytraName.empty()) nativeNames[elytraName] = "__ysm_elytra";
    auto const headBoneName = std::string(locatorRules::playerLocatorName(locatorRules::PlayerLocator::Head));
    auto headGroup = locatorRules::locatorGroup(headBoneName, sourceNames);
    for (auto const& name : headGroup) result.headLocators.emplace_back(name);

    auto head = std::find_if(bones.begin(), bones.end(), [&headBoneName](auto const& bone) {
        return bone.at("name") == headBoneName;
    });
    if (head == bones.end()) head = std::find_if(bones.begin(), bones.end(), [&headBoneName](Json const& bone) {
        return locatorRules::isLocatorBone(bone.at("name").get_ref<std::string const&>(), headBoneName);
    });
    if (head != bones.end()) result.headLocator = head->at("name").get<std::string>();
    auto headPivot = head == bones.end() ? Json::array({0, 24, 0}) : head->value("pivot", Json::array({0, 0, 0}));
    for (std::size_t index = 0; index < bones.size(); ++index) {
        auto original = bones[index].at("name").get<std::string>();
        auto native = nativeNames.contains(original) ? nativeNames.at(original) : "__ysm_body_" + std::to_string(index);
        renamed[original] = native;
        result.bodyBones[native] = original;

        if (locatorRules::isLocatorBone(original,
                locatorRules::firstPersonPartName(locatorRules::FirstPersonPart::RightArm)))
            result.meleeSpearArms.insert(native);
        if (!bones[index].contains("parent")) result.bodyRoot = native;
    }
    for (auto& bone : bones) {
        bone["name"] = renamed.at(bone["name"].get<std::string>());
        if (bone.contains("parent")) bone["parent"] = renamed.at(bone["parent"].get<std::string>());
    }
    bones.push_back(Json{{"name", "__ysm_world_head"}, {"parent", result.headLocator.empty() ? result.bodyRoot : renamed.at(result.headLocator)},
        {"pivot", std::move(headPivot)}});
    auto& bodyDescription = geometry["description"];
    bodyDescription["texture_width"] = geometryTextureDimension(bodyDescription, "texture_width");
    bodyDescription["texture_height"] = geometryTextureDimension(bodyDescription, "texture_height");

    bones.push_back(Json{{"name", "root"}, {"pivot", {0, 0, 0}}});
    bones.push_back(Json{{"name", "waist"}, {"parent", "root"}, {"pivot", {0, 12, 0}}});
    bones.push_back(Json{{"name", "body"}, {"parent", "waist"}, {"pivot", {0, 24, 0}}});

    bones.push_back(Json{{"name", "head"}, {"parent", "body"}, {"pivot", {0, 24, 0}}});
    bones.push_back(Json{{"name", "__ysm_camera_head"}, {"parent", "body"}, {"pivot", {0, 24, 0}}});

    static constexpr std::array portParts{locatorRules::FirstPersonPart::RightArm,
        locatorRules::FirstPersonPart::LeftArm, locatorRules::FirstPersonPart::Background};
    for (auto part : portParts) {
        auto const partName = std::string(locatorRules::firstPersonPartName(part));
        bool const background = part == locatorRules::FirstPersonPart::Background;
        bool const right = part == locatorRules::FirstPersonPart::RightArm;
        auto const hand = right ? locatorRules::HandSide::Right : locatorRules::HandSide::Left;
        std::string carrier = background ? "__ysm_fp_background" : right ? "rightarm" : "leftarm";
        std::array<double, 3> anchor{};
        if (!background) {
            anchor = {right ? -5.0 : 5.0, 22.0, 0.0};
            auto item = std::string(locatorRules::handNativeName(hand));
            std::array<double, 3> wrist{right ? -6.0 : 6.0, 15.0, 1.0};
            bones.push_back(Json{{"name", carrier}, {"parent", "body"}, {"pivot", anchor}});
            bones.push_back(Json{{"name", item}, {"parent", carrier}, {"pivot", wrist}});

            if (nativeNames.contains(std::string(locatorRules::handLocatorName(hand))))
                bones.push_back(Json{{"name", locatorRules::equipmentFrameBone(item)}, {"parent", item}, {"pivot", wrist}});
            result.firstPersonItems[item] = item;
        }
        auto bodySection = background ? ArmSection{} : armSection(bodySource, partName);
        auto handSection = handSource ? armSection(*handSource, partName) : ArmSection{};

        // The Java first-person entity renders the authored arm target, even if the body has sleeves too.
        bool const useHand = handSection.drawable || (!bodySection.drawable && !handSection.bones.empty());
        if (!useHand && !bodySection.drawable) continue;
        auto const& section = useHand ? handSection : bodySection;
        auto const& selected = section.bones;
        auto const& sourceGeometry = useHand ? *handSource : bodySource;
        auto const& armBones = sourceGeometry.at("bones");
        auto armDescription = sourceGeometry.value("description", Json::object());
        std::array<double, 2> uvFactor{
            geometryTextureDimension(bodyDescription, "texture_width") / geometryTextureDimension(armDescription, "texture_width"),
            geometryTextureDimension(bodyDescription, "texture_height") / geometryTextureDimension(armDescription, "texture_height")};
        result.armCarriers.insert(carrier);
        std::array<double, 3> offset{};
        if (background) {
            bones.push_back(Json{{"name", carrier}, {"pivot", anchor}});
        } else {
            auto origin = selected.at(partName)->value("pivot", Json::array({0,0,0})).get<std::array<double,3>>();
            for (int axis = 0; axis < 3; ++axis) offset[axis] = anchor[axis] - origin[axis];
        }
        std::map<std::string, std::string> armRenamed;
        for (auto const& [name, bone] : selected) {
            auto native = std::string("__ysm_fp_") + carrier + "_" + std::to_string(result.armBones.size());
            armRenamed[name] = native;
            result.armBones[native] = name;
            result.armParts[native] = carrier;
        }
        for (auto const& source : armBones) {
            auto name = source.at("name").get<std::string>();
            if (!selected.contains(name)) continue;
            auto bone = source;

            if (!background && name == partName) bone.erase("rotation");
            bone["name"] = armRenamed.at(name);
            auto parent = bone.value("parent", "");
            bone["parent"] = selected.contains(parent) ? armRenamed.at(parent) : carrier;
            if (bone.contains("pivot")) translate(bone["pivot"], offset);
            if (bone.contains("cubes")) for (auto& cube : bone["cubes"]) {
                translate(cube["origin"], offset);
                if (cube.contains("pivot")) translate(cube["pivot"], offset);
                rescaleUV(cube, uvFactor);
            }
            if (auto mesh = bone.find("poly_mesh"); mesh != bone.end() && mesh->is_object()) {
                if (auto positions = mesh->find("positions"); positions != mesh->end())
                    for (auto& position : *positions) translate(position, offset);
                if (!mesh->value("normalized_uvs", false))
                    if (auto uvs = mesh->find("uvs"); uvs != mesh->end())
                        for (auto& uv : *uvs) if (uv.is_array() && uv.size() == 2)
                            for (int axis = 0; axis < 2; ++axis) uv[axis] = uv[axis].get<double>() * uvFactor[axis];
            }
            bones.push_back(std::move(bone));
        }
    }
    stabilizeEdgePointUvs(geometry, pack.currentTexture(), pack.packedV3Geometry);
    if (pack.packedV3Geometry) isolatePackedSurfaces(result);
    if (pack.boneTransparency) isolateOpacityParts(result);
    isolateSignedCubes(result);
    return result;
}

static bool invertedPackedBox(Json const& mesh, std::size_t first) {
    auto const& faces = mesh.at("polys");
    if (faces.size() - first < 6) return false;
    static constexpr int layout[6][4] = {
        {0,1,2,3}, {4,5,6,7}, {1,4,7,2}, {5,0,3,6}, {2,7,6,3}, {0,5,4,1}
    };
    std::array<std::size_t,8> corners{};
    for (int i = 0; i < 6; ++i) {
        auto const& face = faces[first + i];
        if (face.size() != 4) return false;
        for (int j = 0; j < 4; ++j) {
            auto index = face[j][0].get<std::size_t>();
            auto& corner = corners[layout[i][j]];
            if (i < 2) corner = index;
            else if (corner != index) return false;
        }
    }

    std::array<std::array<double,3>,8> positions{};
    std::array<double,3> center{};
    for (int i = 0; i < 8; ++i) {
        positions[i] = mesh.at("positions").at(corners[i]).get<std::array<double,3>>();
        for (int axis = 0; axis < 3; ++axis) center[axis] += positions[i][axis] / 8;
    }
    for (int i = 0; i < 6; ++i) {
        auto const& face = faces[first + i];
        auto normal = mesh.at("normals").at(face[0][1].get<std::size_t>()).get<std::array<double,3>>();
        double dot = 0, distanceSquared = 0;
        for (int axis = 0; axis < 3; ++axis) {
            double delta = -center[axis];
            for (int corner : layout[i]) delta += positions[corner][axis] / 4;
            distanceSquared += delta * delta;
            dot += normal[axis] * delta;
        }
        if (distanceSquared > 256e-12 && dot < 0) return true;
    }
    return false;
}

static bool emptyPackedFace(Json const& mesh, Json const& face, TextureImage const& texture) {
    if (!texture.width || !texture.height || texture.rgba.empty()) return false;
    unsigned left = texture.width, right = 0, top = texture.height, bottom = 0;
    for (auto const& corner : face) {
        auto const& uv = mesh.at("uvs").at(corner.at(2).get<std::size_t>());
        double x = uv[0].get<double>() * texture.width;
        double y = (1 - uv[1].get<double>()) * texture.height;
        if (x < 0 || x > texture.width || y < 0 || y > texture.height
            || std::abs(x - std::round(x)) > .0001 || std::abs(y - std::round(y)) > .0001) return false;
        auto u = static_cast<unsigned>(std::round(x)), v = static_cast<unsigned>(std::round(y));
        left = std::min(left, u); right = std::max(right, u);
        top = std::min(top, v); bottom = std::max(bottom, v);
    }

    if (left >= right || top >= bottom || std::uint64_t(right-left) * (bottom-top) > 4096) return false;
    for (auto y = top; y < bottom; ++y)
        for (auto x = left; x < right; ++x)
            if (texture.rgba[(std::size_t(y) * texture.width + x) * 4 + 3]) return false;
    return true;
}
static void isolatePackedSurfaces(ClientGeometry& result, TextureImage const* transparentFaces) {
    auto& bones = result.document.at("minecraft:geometry").at(0).at("bones");
    Json leaves = Json::array();
    for (auto& bone : bones) {
        auto mesh = bone.find("poly_mesh");
        if (mesh == bone.end()) continue;
        auto name = bone.at("name").get<std::string>();
        if (!result.bodyBones.contains(name) && !result.armBones.contains(name)) continue;
        auto& faces = mesh->at("polys");
        std::vector<bool> culled(faces.size());
        std::size_t count = 0;
        for (std::size_t i = 0; i < faces.size();) {
            if (invertedPackedBox(*mesh, i)) {
                std::fill_n(culled.begin() + i, 6, true);

                for (std::size_t f = i; f < i + 6; ++f) std::reverse(faces[f].begin(), faces[f].end());
                count += 6;
                i += 6;
            } else ++i;
        }
        if (transparentFaces) {
            std::size_t write = 0;
            for (std::size_t i = 0; i < faces.size(); ++i) {
                if (emptyPackedFace(*mesh, faces[i], *transparentFaces)) {
                    if (culled[i]) --count;
                    continue;
                }
                if (write != i) {
                    faces[write] = std::move(faces[i]);
                    culled[write] = culled[i];
                }
                ++write;
            }
            faces.erase(faces.begin() + write, faces.end());
            if (faces.empty()) {
                bone.erase(mesh);
                continue;
            }
        }
        if (!count) continue;
        if (count == faces.size() && !bone.contains("cubes") && !bone.contains("texture_meshes")) {
            result.oneSidedParts.insert(name);
            continue;
        }
        Json outer = Json::object(), ordinary = Json::array(), inverted = Json::array();
        for (auto const& [key, value] : mesh->items()) if (key != "polys") outer[key] = value;
        for (std::size_t i = 0; i < faces.size(); ++i)
            (culled[i] ? inverted : ordinary).push_back(std::move(faces[i]));
        if (ordinary.empty()) bone.erase(mesh);
        else faces = std::move(ordinary);
        outer["polys"] = std::move(inverted);
        auto leaf = "__ysm_packed_surface_" + std::to_string(leaves.size());
        Json part{{"name", leaf}, {"parent", name}, {"pivot", bone.value("pivot", Json::array({0, 0, 0}))},
            {"poly_mesh", std::move(outer)}};
        for (auto key : {"neverRender", "material"}) if (bone.contains(key)) part[key] = bone.at(key);
        leaves.push_back(std::move(part));
        result.oneSidedParts.insert(leaf);
        auto owner = result.opacityParts.find(name);
        result.opacityParts[leaf] = owner == result.opacityParts.end() ? name : owner->second;
        if (auto arm = result.armParts.find(name); arm != result.armParts.end()) result.armParts[leaf] = arm->second;
    }
    for (auto& leaf : leaves) bones.push_back(std::move(leaf));
}
ClientGeometry ClientGeometry::buildTarget(ReplacedModelTarget const& target, bool boat) {
    ClientGeometry result;
    result.document = target.geometry;
    auto& geometry = result.document.at("minecraft:geometry").at(0);
    auto& bones = geometry.at("bones");
    std::map<std::string, std::string> renamed;
    for (std::size_t i = 0; i < bones.size(); ++i) {
        auto original = bones[i].at("name").get<std::string>();
        auto native = "__ysm_target_" + std::to_string(i);
        renamed[original] = native;
        result.bodyBones[native] = original;
    }
    for (auto& bone : bones) {
        bone["name"] = renamed.at(bone.at("name").get<std::string>());
        if (bone.contains("parent")) bone["parent"] = renamed.at(bone.at("parent").get<std::string>());
    }
    if (target.kind == ReplacedModelKind::Projectile) {
        if (target.packedV3Geometry) isolatePackedSurfaces(result, target.texture.uv.get());

        result.projectileYawCarrier = "__ysm_projectile_yaw";
        result.projectilePitchCarrier = "__ysm_projectile_pitch";
        for (auto& bone : bones) if (!bone.contains("parent")) bone["parent"] = result.projectilePitchCarrier;
        bones.push_back({{"name", result.projectileYawCarrier}, {"pivot", {0, 0, 0}}});
        bones.push_back({{"name", result.projectilePitchCarrier}, {"parent", result.projectileYawCarrier},
            {"pivot", {0, 0, 0}}});
    }
    if (boat && target.kind == ReplacedModelKind::Vehicle) {
        result.boatYawCarrier = "__ysm_boat_yaw";
        for (auto& bone : bones) if (!bone.contains("parent")) bone["parent"] = result.boatYawCarrier;
        bones.push_back({{"name", result.boatYawCarrier}, {"pivot", {0, 0, 0}}});
    }
    auto& description = geometry["description"];
    for (auto key : {"texture_width", "texture_height"})
        if (!description.contains(key) || description.at(key) == 0) description[key] = 64;

    stabilizeEdgePointUvs(geometry, target.texture);
    if (target.boneTransparency) isolateOpacityParts(result);
    isolateSignedCubes(result);
    return result;
}
Json ClientGeometry::report() const {
    return {{"geometry", document}, {"body_bones", bodyBones}, {"arm_bones", armBones},
        {"arm_parts", armParts}, {"arm_carriers", armCarriers}, {"item_locators", itemLocators}, {"hand_draw_masks", handDrawMasks},
        {"redundant_hand_copies", redundantHandCopies}, {"opacity_parts", opacityParts}, {"one_sided_parts", oneSidedParts},
        {"first_person_items", firstPersonItems}, {"melee_spear_arms", meleeSpearArms},
        {"head_locator", headLocator}, {"head_locators", headLocators}, {"elytra_locators", elytraLocators},
        {"unmapped_hand_locators", unmappedHandLocators}, {"body_root", bodyRoot},
        {"boat_yaw_carrier", boatYawCarrier}, {"projectile_yaw_carrier", projectileYawCarrier}, {"projectile_pitch_carrier", projectilePitchCarrier}};
}
}
