#pragma once
#include "ModelPack.h"
#include "AnimationSampler.h"
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <set>

namespace ysm {
inline bool drawableLocatorScale(Triple const& scale) {
    return std::ranges::all_of(scale, [](double axis) { return std::isfinite(axis) && axis != 0.; });
}

class HandVisibilityByPass {
    std::array<std::atomic<unsigned>, 2> masks{};
public:
    explicit HandVisibilityByPass(std::array<unsigned, 2> declared) {

        std::array<unsigned, 2> primary{declared[0] & -declared[0], declared[1] & -declared[1]};
        update(false, primary);
        update(true, primary);
    }
    static bool inventoryPass(bool nativeUi, bool uiContext, bool inGame, bool remote) {
        // In a level both native paper dolls display the live owner, including in first person.
        return !inGame && !remote && (nativeUi || uiContext);
    }
    void update(bool inventory, std::array<unsigned, 2> hands) {
        masks[inventory].store(hands[0] | (hands[1] << 8), std::memory_order_relaxed);
    }
    unsigned get(bool inventory, bool offhand) const {
        return (masks[inventory].load(std::memory_order_relaxed) >> (offhand ? 8 : 0)) & 255u;
    }
};
bool signedClosedCube(Json const& cube, double boneInflate);
double geometryTextureDimension(Json const& description, char const* key);

struct ClientGeometry {
    Json document;
    std::map<std::string, std::string> bodyBones;
    std::map<std::string, std::string> armBones;
    std::map<std::string, std::string> armParts;

    std::map<std::string, std::string> opacityParts;
    std::set<std::string> oneSidedParts;
    std::set<std::string> armCarriers;
    std::set<std::string> meleeSpearArms;
    std::map<std::string, std::string> itemLocators;
    std::array<unsigned, 2> handDrawMasks{}, redundantHandCopies{};
    std::array<std::array<std::vector<std::string>, 8>, 2> handLocatorChains;
    std::array<unsigned, 2> visibleHandMasks(Pose const& pose) const;
    std::map<std::string, std::string> firstPersonItems;

    std::vector<std::string> headLocators, elytraLocators;

    std::map<std::string, std::vector<std::string>> unmappedHandLocators;
    std::string headLocator;
    std::string bodyRoot;
    std::string projectileYawCarrier, projectilePitchCarrier, boatYawCarrier;
    static ClientGeometry build(ModelPack const& pack);
    static ClientGeometry buildTarget(ReplacedModelTarget const& target, bool boat);
    Json report() const;
};
}
