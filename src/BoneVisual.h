#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <span>
#include <vector>

namespace ysm {
// Compare both ownership and the aliased pointer. This permits native geometry
// registration to validate a palette without taking a strong lease per mesh.
template<class T>
class RenderResourceIdentity {
    std::weak_ptr<T> owner;
    T const* address = nullptr;
public:
    RenderResourceIdentity() = default;
    explicit RenderResourceIdentity(std::shared_ptr<T> const& current) : owner(current), address(current.get()) {}
    bool matches(std::shared_ptr<T> const& current) const {
        return address == current.get() && !owner.owner_before(current) && !current.owner_before(owner);
    }
    bool expired() const { return owner.expired(); }
};

// Entity-owned attributes. They affect this bone's surface, never its children.
struct BoneVisual {
    std::array<int, 3> color{255, 255, 255};
    int alpha = 255;
    int glow = -1;
    bool cutout = false;
    bool operator==(BoneVisual const&) const = default;
};
// The opaque eye layer needs depth from a matching cutout draw. Glint,
// damage overlays, custom alpha and tint keep their native materials.
inline bool supportsArkeGlowLayer(BoneVisual const& v, std::string_view material) {
    auto base = material.substr(0, material.find('.'));
    return v.glow == 15 && v.alpha == 255 && v.color == BoneVisual{}.color
        && (base == "entity_alphatest" || base == "entity_alphatest_one_sided");
}
// A cloned native mesh has no stable address in the preparation cache.
// The caller already established the draw owner. Require every non-null
// palette slot to belong to it and at least one YSM-generated part name.
template<class Parts, class Resolve>
bool resolveOwnedPalette(Parts const& parts, std::span<BoneVisual> result, Resolve&& resolve) {
    bool recognized = false;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i]) return false;
        auto const& name = parts[i]->mName->getString();
        if (!resolve(name, result[i])) return false;
        recognized |= name.starts_with("__ysm_");
    }
    return recognized;
}
using BoneVisuals = std::map<std::string, BoneVisual>;
struct BoneVisualPass {
    BoneVisual visual;
    std::vector<std::size_t> bones;
};
std::vector<BoneVisualPass> planBoneVisualPasses(std::span<BoneVisual const> visuals);
struct BoneDrawPlan {
    std::optional<BoneVisual> uniform;
    std::vector<BoneVisualPass> groups;
    std::size_t passCount() const { return uniform ? (uniform->alpha == 0 ? 0 : 1) : groups.size(); }
};
std::optional<BoneVisual> uniformBoneVisual(std::span<BoneVisual const> visuals);
BoneDrawPlan planBoneDraws(std::span<BoneVisual const> visuals);
// The renderer supplies a predicate only for rigid skinning palettes whose
// current and previous transforms both collapse the bone to a point.
template <class Collapsed>
std::size_t omitCollapsedMaterialPasses(BoneDrawPlan& plan, std::span<BoneVisual const> visuals, Collapsed collapsed) {
    if (plan.uniform || plan.groups.empty()) return 0;
    auto omitted = std::erase_if(plan.groups, [&](auto const& group) {
        return std::all_of(group.bones.begin(), group.bones.end(), collapsed);
    });
    if (plan.groups.size() == 1) {
        // Zero-alpha geometry has no pass in the original plan. A full
        // palette would expose it if it can still cover any pixels.
        for (std::size_t i = 0; i < visuals.size(); ++i)
            if (visuals[i].alpha == 0 && !collapsed(i)) return omitted;
        plan.uniform = plan.groups.front().visual;
        plan.groups.clear();
    }
    return omitted;
}

// A native skinned draw typically uses a small palette. Collect its index masks
// on the stack and materialize index lists only for passes that need masking.
template <class Collapsed>
BoneDrawPlan planMixedRigidDraws(std::span<BoneVisual const> visuals, Collapsed collapsed, std::size_t& omitted) {
    auto generalPlan = [&] {
        BoneDrawPlan plan{std::nullopt, planBoneVisualPasses(visuals)};
        omitted = omitCollapsedMaterialPasses(plan, visuals, collapsed);
        return plan;
    };
    if (visuals.size() > 64) return generalPlan();
    struct Surface {
        BoneVisual const* material;
        std::uint64_t mask;
        bool visible;
    };
    std::array<Surface, 8> surfaces;
    std::size_t used = 0, visible = 0;
    BoneVisual const* lastVisible = nullptr;
    for (std::size_t i = 0; i < visuals.size(); ++i) {
        auto const& material = visuals[i];
        if (material.alpha == 0) continue;
        std::size_t group = 0;
        while (group < used && *surfaces[group].material != material) ++group;
        if (group == used) {
            if (used == surfaces.size()) return generalPlan();
            surfaces[used++] = {&material, 0, false};
        }
        auto& surface = surfaces[group];
        surface.mask |= std::uint64_t{1} << i;
        if (!surface.visible && !collapsed(i)) {
            surface.visible = true;
            ++visible;
            lastVisible = &material;
        }
    }
    omitted = used - visible;
    if (!visible) return {};
    if (visible == 1) {
        // A surviving material can draw the entire palette only if the
        // zero-alpha bones cannot cover pixels in either interpolated pose.
        bool needsMask = false;
        for (std::size_t i = 0; i < visuals.size() && !needsMask; ++i)
            needsMask = visuals[i].alpha == 0 && !collapsed(i);
        if (!needsMask) return {*lastVisible, {}};
    }
    BoneDrawPlan plan;
    plan.groups.reserve(visible);
    for (std::size_t i = 0; i < used; ++i) {
        auto const& surface = surfaces[i];
        if (!surface.visible) continue;
        auto& pass = plan.groups.emplace_back(*surface.material, std::vector<std::size_t>{});
        pass.bones.reserve(std::popcount(surface.mask));
        for (auto bits = surface.mask; bits; bits &= bits - 1)
            pass.bones.push_back(std::countr_zero(bits));
    }
    return plan;
}

// A collapsed affine transform has three zero basis columns and a valid
// homogeneous translation. An unpopulated palette entry is not evidence of collapse.
bool collapsedSkinMatrix(std::span<float const, 16> matrix);
}
