#pragma once

#include "AnimationSampler.h"
#include <array>
#include <cstddef>
#include <memory>

class ItemStack;
class LocalPlayer;
class MinecraftUIRenderContext;

namespace ysm {
class AnimationRuntime;
struct PreviewHandGrips;
struct UiRect;

struct PortraitHeldItems {
    std::array<std::shared_ptr<ItemStack const>, 2> stacks{};
    std::array<unsigned, 2> masks{};
};
// bodyPose 必须与身体位图/握点来自同一份姿态快照；掩码从这里算，
// 不要再用 handDrawMask() 的缓存掩码（它与绘制帧不同步，见 AnimationRuntime::handDrawMaskForPose）。
PortraitHeldItems capturePortraitHeldItems(LocalPlayer const& player, AnimationRuntime const& animation,
    Pose const& bodyPose);

std::size_t drawPortraitHeldItems(MinecraftUIRenderContext& context, UiRect const& bitmapRect,
    PreviewHandGrips const& grips, PortraitHeldItems const& items);
}
