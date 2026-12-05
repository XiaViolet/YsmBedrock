#pragma once
#include <functional>
#include <memory>
class ScreenContext;
struct BedrockTextureData;
namespace ysm {
struct ClientGeometry;
void drawWithGunArms(ScreenContext& screen, std::shared_ptr<ClientGeometry const> geometry,
    std::shared_ptr<BedrockTextureData const> color, std::function<void()> const& draw);
void installGunArmHooks();
void removeGunArmHooks();
}

