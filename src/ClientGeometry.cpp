#include "ClientGeometry.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cctype>

namespace ysm {
double geometryTextureDimension(Json const& description, char const* key) {
    double value = description.is_object() ? description.value(key, 64.0) : 64.0;
    return value == 0 ? 64.0 : value;
}
static bool locator(std::string const& name, std::string const& prefix) {
    return name.starts_with(prefix) && std::all_of(name.begin() + prefix.size(), name.end(),
        [](unsigned char c) { return c >= '0' && c <= '9'; });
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
static void stabilizeEdgePointUvs(Json& geometry, ModelTexture const& texture) {
    if (!texture.uv || !texture.uv->width || !texture.uv->height) return;
    auto const& desc = geometry.at("description");
    std::array dimensions{geometryTextureDimension(desc, "texture_width"), geometryTextureDimension(desc, "texture_height")};
    std::array pixels{texture.uv->width, texture.uv->height};
    for (auto& bone : geometry.at("bones")) {
        auto cubes = bone.find("cubes");
        if (cubes == bone.end()) continue;
        for (auto& cube : *cubes) {
            auto faces = cube.find("uv");
            if (faces == cube.end() || !faces->is_object()) continue;
            for (auto& face : *faces) {
                auto pos = face.find("uv"), size = face.find("uv_size");
                if (pos == face.end() || !pos->is_array() || pos->size() != 2 ||
                    size == face.end() || !size->is_array() || size->size() != 2 || (*size)[0] != 0 || (*size)[1] != 0) continue;
                // At an atlas edge a constant UV can wrap or filter across to the
                // opposite texel. Address the boundary texel by its center.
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
        // Keep ordinary faces, flat cards and the authored transform on their
        // existing bone. The child carries only signed closed cuboids. Even two negative axes use this material in Java.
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
        // Isolate a parent's own faces so a zero-alpha parent still poses
        // its descendants, hand locators and equipment normally.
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
    for (std::size_t side = 0; side < masks.size(); ++side) {
        for (unsigned i = 0; i < 8; ++i) {
            if (!(masks[side] & (1u << i))) continue;
            for (auto const& bone : handLocatorChains[side][i]) {
                auto it = pose.find(bone);
                if (it != pose.end() && it->second.scale == Triple{}) {
                    masks[side] &= ~(1u << i);
                    break;
                }
            }
        }
    }
    return masks;
}
namespace {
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
    for (auto const& [source, native] : {std::pair{"RightHandLocator", "rightitem"}, std::pair{"LeftHandLocator", "leftitem"}}) {
        auto found = std::find_if(bones.begin(), bones.end(), [&](auto const& bone) { return bone.at("name") == source; });
        if (found != bones.end()) {
            auto name = found->at("name").get<std::string>();
            nativeNames[name] = "__ysm_world_" + std::string(native);
            result.itemLocators[native] = name;
            auto& mask = result.handDrawMasks[native == std::string_view("leftitem") ? 1 : 0];
            mask = 1;
            // 2.6.5 enables copies 2 through 8 only when the main locator exists.
            for (unsigned copy = 2; copy <= 8; ++copy) {
                auto extra = name + std::to_string(copy);
                if (std::ranges::none_of(bones, [&](auto const& bone) { return bone.at("name") == extra; })) continue;
                nativeNames[extra] = std::string("__ysm_") + native + std::to_string(copy);
                mask |= 1u << (copy - 1);
            }
            auto& chains = result.handLocatorChains[native == std::string_view("leftitem") ? 1 : 0];
            for (unsigned i = 0; i < chains.size(); ++i) {
                if (!(mask & (1u << i))) continue;
                auto bone = i == 0 ? name : name + std::to_string(i + 1);
                while (!bone.empty()) {
                    if (chains[i].size() >= parents.size()) throw std::runtime_error("Cyclic hand locator hierarchy");
                    chains[i].push_back(bone);
                    bone = parents.at(bone);
                }
            }
        }
    }
    auto elytra = std::find_if(bones.begin(), bones.end(), [](auto const& bone) { return bone.at("name") == "ElytraLocator"; });
    if (elytra == bones.end()) elytra = std::find_if(bones.begin(), bones.end(),
        [](auto const& bone) { return locator(bone.at("name"), "ElytraLocator"); });
    if (elytra != bones.end()) nativeNames[elytra->at("name").get<std::string>()] = "__ysm_elytra";
    // The world-space equipment anchor inherits the authored head without
    // adding a second rotation or scale to the character's visible head.
    auto head = std::find_if(bones.begin(), bones.end(), [](auto const& bone) { return bone.at("name") == "Head"; });
    if (head == bones.end()) head = std::find_if(bones.begin(), bones.end(), [](auto const& bone) { return locator(bone.at("name"), "Head"); });
    if (head != bones.end()) result.headLocator = head->at("name").get<std::string>();
    auto headPivot = head == bones.end() ? Json::array({0, 24, 0}) : head->value("pivot", Json::array({0, 0, 0}));
    for (std::size_t index = 0; index < bones.size(); ++index) {
        auto original = bones[index].at("name").get<std::string>();
        auto native = nativeNames.contains(original) ? nativeNames.at(original) : "__ysm_body_" + std::to_string(index);
        renamed[original] = native;
        result.bodyBones[native] = original;
        if (locator(original, "RightArm")) result.meleeSpearArms.insert(native);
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
    // Attachable animations address these bones in geometry.humanoid.custom by name.
    bones.push_back(Json{{"name", "root"}, {"pivot", {0, 0, 0}}});
    bones.push_back(Json{{"name", "waist"}, {"parent", "root"}, {"pivot", {0, 12, 0}}});
    bones.push_back(Json{{"name", "body"}, {"parent", "waist"}, {"pivot", {0, 24, 0}}});
    // Bedrock binds camera-relative equipment to the named head when it builds the skeleton.
    bones.push_back(Json{{"name", "head"}, {"parent", "body"}, {"pivot", {0, 24, 0}}});
    bones.push_back(Json{{"name", "__ysm_camera_head"}, {"parent", "body"}, {"pivot", {0, 24, 0}}});
    for (auto const& part : {std::string("RightArm"), std::string("LeftArm"), std::string("Background")}) {
        bool const background = part == "Background";
        bool const right = part == "RightArm";
        std::string carrier = background ? "__ysm_fp_background" : right ? "rightarm" : "leftarm";
        std::array<double, 3> anchor{};
        if (!background) {
            anchor = {right ? -5.0 : 5.0, 22.0, 0.0};
            auto item = right ? "rightitem" : "leftitem";
            std::array<double, 3> wrist{right ? -6.0 : 6.0, 15.0, 1.0};
            bones.push_back(Json{{"name", carrier}, {"parent", "body"}, {"pivot", anchor}});
            bones.push_back(Json{{"name", item}, {"parent", carrier}, {"pivot", wrist}});
            // An empty child carries the native equipment axes after Bedrock finishes its animation pass.
            if (nativeNames.contains(right ? "RightHandLocator" : "LeftHandLocator"))
                bones.push_back(Json{{"name", std::string("__ysm_equipment_") + item}, {"parent", item}, {"pivot", wrist}});
            result.firstPersonItems[item] = item;
        }
        auto bodySection = background ? ArmSection{} : armSection(bodySource, part);
        auto handSection = handSource ? armSection(*handSource, part) : ArmSection{};
        // A dedicated hand mesh describes what the author intended to show in first person.
        // A body-only renderable branch can be a held prop. Use the authored hand on that side.
        bool const useHand = !handSection.bones.empty() && (!bodySection.drawable ||
            (handSection.drawable && std::any_of(bodySection.bones.begin(), bodySection.bones.end(), [&](auto const& entry) {
                return hasArmMesh(*entry.second) && !handSection.bones.contains(entry.first);
            })));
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
            auto origin = selected.at(part)->value("pivot", Json::array({0,0,0})).get<std::array<double,3>>();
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
            // The native shoulder supplies shoulder rotation. Preserve the authored child rotations.
            if (!background && name == part) bone.erase("rotation");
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
    stabilizeEdgePointUvs(geometry, pack.currentTexture());
    if (pack.boneTransparency) isolateOpacityParts(result);
    isolateSignedCubes(result);
    return result;
}
// The v3 bridge emits cube quads in authored order, with shared position
// indices and X mirrored. Require the exact corner layout of a closed box
// before applying Java's face-center/normal test. Open planes stay two-sided.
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
    // A signed box can bake two coincident corners. Its two broad sides
    // retain their own normals and UVs, so it still needs the six-face test.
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
// Java omits an atlas rectangle with zero alpha before building the draw
// lists. Native alpha testing alone can blend neighbouring texels at the
// edges of the very small UV islands used for these impact effects.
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
    // Keep point/line samples and large rectangles on the native path.
    if (left >= right || top >= bottom || std::uint64_t(right-left) * (bottom-top) > 4096) return false;
    for (auto y = top; y < bottom; ++y)
        for (auto x = left; x < right; ++x)
            if (texture.rgba[(std::size_t(y) * texture.width + x) * 4 + 3]) return false;
    return true;
}
static void isolatePackedProjectileSurfaces(ClientGeometry& result, ModelTexture const& texture) {
    auto& bones = result.document.at("minecraft:geometry").at(0).at("bones");
    Json leaves = Json::array();
    for (auto& bone : bones) {
        auto mesh = bone.find("poly_mesh");
        if (mesh == bone.end()) continue;
        auto& faces = mesh->at("polys");
        std::vector<bool> culled(faces.size());
        std::size_t count = 0;
        for (std::size_t i = 0; i < faces.size();) {
            if (invertedPackedBox(*mesh, i)) {
                std::fill_n(culled.begin() + i, 6, true);
                // Bedrock front faces for poly_mesh use the opposite winding
                // to the packed YSM face plane after the X-axis conversion.
                for (std::size_t f = i; f < i + 6; ++f) std::reverse(faces[f].begin(), faces[f].end());
                count += 6;
                i += 6;
            } else ++i;
        }
        if (texture.uv) {
            std::size_t write = 0;
            for (std::size_t i = 0; i < faces.size(); ++i) {
                if (emptyPackedFace(*mesh, faces[i], *texture.uv)) {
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
        auto name = bone.at("name").get<std::string>();
        if (count == faces.size()) {
            result.oneSidedParts.insert(name);
            continue;
        }
        Json outer = Json::object(), ordinary = Json::array(), inverted = Json::array();
        for (auto const& [key, value] : mesh->items()) if (key != "polys") outer[key] = value;
        for (std::size_t i = 0; i < faces.size(); ++i)
            (culled[i] ? inverted : ordinary).push_back(std::move(faces[i]));
        faces = std::move(ordinary);
        outer["polys"] = std::move(inverted);
        auto leaf = "__ysm_packed_surface_" + std::to_string(leaves.size());
        leaves.push_back({{"name", leaf}, {"parent", name}, {"pivot", bone.at("pivot")}, {"poly_mesh", std::move(outer)}});
        result.oneSidedParts.insert(leaf);
        result.opacityParts[leaf] = name;
    }
    for (auto& leaf : leaves) bones.push_back(std::move(leaf));
}
ClientGeometry ClientGeometry::buildTarget(ReplacedModelTarget const& target) {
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
        if (target.packedV3Geometry) isolatePackedProjectileSurfaces(result, target.texture);
        // GeoProjectilesRenderer rotates the whole authored model about the
        // entity origin, Y first then Z. Separate carriers preserve that order
        // and every authored root's pivot, rotation and animation channels.
        result.projectileYawCarrier = "__ysm_projectile_yaw";
        result.projectilePitchCarrier = "__ysm_projectile_pitch";
        for (auto& bone : bones) if (!bone.contains("parent")) bone["parent"] = result.projectilePitchCarrier;
        bones.push_back({{"name", result.projectileYawCarrier}, {"pivot", {0, 0, 0}}});
        bones.push_back({{"name", result.projectilePitchCarrier}, {"parent", result.projectileYawCarrier},
            {"pivot", {0, 0, 0}}});
    }
    auto& description = geometry["description"];
    for (auto key : {"texture_width", "texture_height"})
        if (!description.contains(key) || description.at(key) == 0) description[key] = 64;
    // Replaced entities own their authored origins and dimensions. Player arm,
    // head, equipment and model-size carriers must not enter this geometry.
    stabilizeEdgePointUvs(geometry, target.texture);
    if (target.boneTransparency) isolateOpacityParts(result);
    isolateSignedCubes(result);
    return result;
}
Json ClientGeometry::report() const {
    return {{"geometry", document}, {"body_bones", bodyBones}, {"arm_bones", armBones},
        {"arm_parts", armParts}, {"arm_carriers", armCarriers}, {"item_locators", itemLocators}, {"hand_draw_masks", handDrawMasks}, {"opacity_parts", opacityParts}, {"one_sided_parts", oneSidedParts},
        {"first_person_items", firstPersonItems}, {"melee_spear_arms", meleeSpearArms},
        {"head_locator", headLocator}, {"body_root", bodyRoot},
        {"projectile_yaw_carrier", projectileYawCarrier}, {"projectile_pitch_carrier", projectilePitchCarrier}};
}
}
