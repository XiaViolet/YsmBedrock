#include "NativePortraitHeldItems.h"

#include "AnimationRuntime.h"
#include "NativeOrdinaryHandPose.h"
#include "ModelPreview.h"
#include "TaczCompat.h"
#include "YsmUi.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/renderer/BaseActorRenderContext.h"
#include "mc/client/renderer/Tessellator.h"
#include "mc/client/renderer/TextureGroup.h"
#include "mc/client/renderer/game/ItemInHandRenderer.h"
#include "mc/client/renderer/screen/MinecraftUIRenderContext.h"
#include "mc/common/client/renderer/helpers/MeshHelpers.h"
#include "mc/deps/core/file/PathView.h"
#include "mc/deps/core/renderer/RenderMaterialInfo.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include "mc/deps/minecraft_renderer/resources/ClientTexture.h"
#include "mc/deps/minecraft_renderer/resources/OffscreenCaptureDescription.h"
#include "mc/deps/minecraft_renderer/resources/ServerTexture.h"
#include "mc/deps/renderer/Camera.h"
#include "mc/deps/renderer/ShaderColor.h"
#include "mc/resources/ResourcePackManager.h"
#include "mc/world/item/Item.h"

#include <chrono>
#include <cmath>

namespace ysm {
namespace {
constexpr float modelPixelsPerBlock = 16.f;
constexpr float uiDepthMidpoint = .5f;
constexpr auto heldUiFlags = static_cast<ItemContextFlags>(
    static_cast<unsigned>(ItemContextFlags::UIPass) | static_cast<unsigned>(ItemContextFlags::InHand));

std::optional<glm::mat4> uiHandProjection(ScreenContext& screen, UiRect const& bitmapRect) {
    auto const& projections = screen.camera.projectionMatrixStack.get();
    if (!screen.normalizedClipRegion->has_value() || projections.stack->empty()) return {};
    auto const projection = projections.top()._m.get();

    if (projection[2][3] != 0.f || projection[3][3] != 1.f || projection[2][2] == 0.f) return {};
    auto const depthCenter = (uiDepthMidpoint - projection[3][2]) / projection[2][2];
    if (!std::isfinite(depthCenter)) return {};
    return glm::scale(glm::translate(glm::mat4(1), {bitmapRect.x, bitmapRect.y, depthCenter}),
        {bitmapRect.w, bitmapRect.h, -std::copysign(bitmapRect.h, projection[2][2])});
}

struct RestoreShaderColor {
    ShaderColor& color;
    ShaderColor& dark;
    mce::Color previous;
    mce::Color previousDark;
    ~RestoreShaderColor() {
        *color.color = previous;
        *dark.color = previousDark;
        color.dirty = dark.dirty = true;
    }
};

struct SpyglassFace {
    std::array<glm::vec3, 4> points;
    std::array<glm::vec2, 4> uv;
};

void appendSpyglassCube(std::vector<SpyglassFace>& mesh, Json const& cube, glm::vec2 atlas) {
    auto o = cube.at("origin").get<std::array<float, 3>>();
    auto s = cube.at("size").get<std::array<float, 3>>();
    auto uv = cube.at("uv").get<std::array<float, 2>>();
    auto [x,y,z] = o;
    auto [dx,dy,dz] = s;
    for (float n : o) if (!std::isfinite(n) || std::abs(n) > 64.f) return;
    for (float n : s) if (!std::isfinite(n) || n <= 0.f || n > 64.f) return;
    for (float n : uv) if (!std::isfinite(n)) return;

    glm::vec3 const p[] = {{x,-y,z},{x+dx,-y,z},{x+dx,-y-dy,z},{x,-y-dy,z},
        {x,-y,z+dz},{x+dx,-y,z+dz},{x+dx,-y-dy,z+dz},{x,-y-dy,z+dz}};
    constexpr unsigned indices[6][4] = {{6,7,4,5},{3,2,1,0},{7,3,0,4},{2,6,5,1},{7,6,2,3},{0,1,5,4}};

    auto a = std::floor(dx), b = std::floor(dy), c = std::floor(dz);
    auto [u,v] = uv;
    float const rects[6][4] = {{u+c+a+c,v+c,a,b},{u+c,v+c,a,b},{u+c+a,v+c,c,b},
        {u,v+c,c,b},{u+c,v,a,c},{u+c+a,v+c,a,-c}};
    for (unsigned face = 0; face < 6; ++face) {
        auto [left, top, width, height] = rects[face];
        SpyglassFace quad;
        quad.uv = {glm::vec2(left,top)/atlas, glm::vec2(left+width,top)/atlas,
            glm::vec2(left+width,top+height)/atlas, glm::vec2(left,top+height)/atlas};
        for (unsigned corner = 0; corner < 4; ++corner) quad.points[corner] = p[indices[face][corner]];
        mesh.push_back(quad);
    }
}

std::vector<SpyglassFace> loadSpyglassMesh(ResourcePackManager const& packs) {
    constexpr std::size_t maxGeometryBytes = 64 * 1024;
    std::string bytes;
    if (!packs.load(ResourceLocation(Core::PathView("models/entity/spyglass.geo.json")), bytes)
        || bytes.size() > maxGeometryBytes) return {};
    auto document = Json::parse(bytes, nullptr, false, true);
    try {
        for (auto const& geometry : document.at("minecraft:geometry")) {
            auto const& desc = geometry.at("description");
            if (desc.value("identifier", "") != "geometry.spyglass") continue;
            auto const& bones = geometry.at("bones");
            if (!bones.is_array() || bones.size() != 1 || bones.front().value("name", "") != "spyglass") break;
            auto const& cubes = bones.front().at("cubes");

            if (!cubes.is_array() || cubes.empty() || cubes.size() > 16) break;
            glm::vec2 atlas(desc.at("texture_width").get<float>(), desc.at("texture_height").get<float>());
            if (!(atlas.x >= 1 && atlas.y >= 1 && atlas.x <= 4096 && atlas.y <= 4096)) break;
            std::vector<SpyglassFace> mesh;
            for (auto const& cube : cubes) {
                if (cube.contains("rotation") || cube.contains("inflate") || cube.contains("mirror")) return {};
                appendSpyglassCube(mesh, cube, atlas);
            }
            if (mesh.size() == cubes.size() * 6) return mesh;
        }
    } catch (Json::exception const&) { return {}; }
    return {};
}

bool drawSpyglass(BaseActorRenderContext& context, ItemInHandRenderer& renderer, glm::mat4 const& grip) {
    auto group = context.mClientInstance.getTextureGroup();
    auto const& material = renderer.mMatAlphaBlock.get();
    if (!group || !material.mRenderMaterialInfoPtr || !material.mRenderMaterialInfoPtr->mPtr) return false;
    auto& packs = context.mClientInstance.getResourcePackManager();
    using Clock = std::chrono::steady_clock;
    struct Cache {
        std::weak_ptr<mce::TextureGroup> group;
        ResourcePackManager const* packs = nullptr;
        Clock::time_point retry{};
        std::vector<SpyglassFace> mesh;
    };
    static thread_local Cache cache;
    if (cache.group.lock() != group || cache.packs != &packs) cache = {group, &packs, {}, {}};
    auto now = Clock::now();
    if (cache.mesh.empty() && now >= cache.retry) {
        cache.retry = now + std::chrono::seconds(2);
        cache.mesh = loadSpyglassMesh(packs);
    }
    if (cache.mesh.empty()) return false;
    static auto const texturePath = ResourceLocation(Core::PathView("textures/entity/spyglass"));
    auto texture = group->getTexture(texturePath, false, std::nullopt, cg::TextureSetLayerType::Color);
    if (!texture.mClientTexture || &*texture.mClientTexture == &mce::TexturePtr::mDefaultTextureData()) return false;
    auto& screen = context.mScreenContext;
    auto matrix = screen.camera.worldMatrixStack->push(false);
    matrix.stack->_isDirty = true;
    matrix.mat->_m = hudItemFromWorld(grip, spyglassAtGrip(grip));
    auto& tessellator = screen.tessellator;
    tessellator.begin({}, mce::PrimitiveMode::QuadList, static_cast<int>(cache.mesh.size() * 4), false);
    tessellator.color(1.f, 1.f, 1.f, 1.f);
    for (auto const& face : cache.mesh) for (unsigned i = 0; i < face.points.size(); ++i) {
        auto const& p = face.points[i];
        tessellator.tex2({face.uv[i].x, face.uv[i].y});
        tessellator.vertex(p.x, p.y, p.z);
    }
    MeshHelpers::renderMeshImmediately(screen, tessellator, material, std::move(texture), OffscreenCaptureDescription{});
    return true;
}

std::size_t drawHand(BaseActorRenderContext& context, ItemInHandRenderer& renderer, LocalPlayer& player,
    MatrixStack& world, glm::mat4 const& projection, ItemStack const& item, bool offhand, unsigned mask,
    std::array<std::optional<glm::mat4>, 8> const& grips) {
    if (!item.mItem) return 0;
    auto const& id = item.mItem->mFullName->getString();
    // TaCZ 的 UIPass 纸娃娃分支只接管主手；非主手的枪它在 GunRenderer.cpp:6776 直接 return，
    // 既不乘 bedrockToJavaThirdPersonHandTransform()，也不会回退到原生绘制。
    // HUD 小人因此不画非主手枪（世界里的副手枪由 TaCZ 背挂分支画，HUD 没有那层身体）。
    bool const taCzGun = tacz::rendersGunItem(item);
    if (taCzGun && offhand) return 0;
    bool const spyglass = id == "minecraft:spyglass";
    auto const ordinary = ordinaryHandModel(id, item.mBlock != nullptr, item.mItem->isHandEquipped());
    // 物品归类：原版物品照旧；TaCZ 枪只在 TaCZ 会接管时交给 TaCZ，
    // 否则按普通 Java 物品的持物层画（此时栈里不能再带 TaCZ 的逆矩阵）。
    auto const kind = ordinary != OrdinaryHandModel::None ? ordinary
        : (taCzGun ? OrdinaryHandModel::None : OrdinaryHandModel::Generated);
    std::size_t submitted = 0;
    for (std::size_t slot = 0; slot < grips.size(); ++slot) {
        if (!(mask & (1u << slot)) || !grips[slot]) continue;
        auto const grip = projection * *grips[slot];

        auto hand = glm::scale(grip, glm::vec3(modelPixelsPerBlock));
        if (!addonGripPosition(hand, false)) continue;
        if (spyglass && drawSpyglass(context, renderer, grip)) {
            ++submitted;
            continue;
        }

        // 只有 TaCZ 会在这条路径上再乘 B 时才预先乘 B⁻¹；两条分支的最终手部姿态都等于
        // YSM Java 持物层，状态切换（TaCZ 加载/卸载、枪状态丢失、主副手）不再产生 180° 翻转。
        hand = taczPortraitItemStackAtGrip(grip, taCzGun);
        auto matrix = world.push(false);
        matrix.stack->_isDirty = true;
        matrix.mat->_m = hand;

        NativeOrdinaryHandPose pose{item.mItem.get(), kind,
            kind != OrdinaryHandModel::None ? hudItemFromWorld(grip, ordinaryItemAtGrip(grip, kind, offhand)) : hand,
            true};
        NativeOrdinaryHandPose::Scope apply(kind != OrdinaryHandModel::None ? &pose : nullptr);

        renderer.renderItem(context, player, item, false, heldUiFlags, false, !offhand);
        ++submitted;
    }
    return submitted;
}
}

PortraitHeldItems capturePortraitHeldItems(LocalPlayer const& player, AnimationRuntime const& animation,
    Pose const& bodyPose) {
    PortraitHeldItems result;

    for (std::size_t hand = 0; hand < result.stacks.size(); ++hand) {
        bool const offhand = hand != 0;
        // 掩码必须与身体位图/握点同一份姿态（previewPose），不能再用跨帧缓存的
        // handDrawMask()：那份缓存只在原生渲染（且分 UI/世界两套）时更新，
        // 行为一变就可能把物品画到另一个隐藏/改位的握点骨上，表现为朝向翻转。
        result.masks[hand] = animation.handDrawMaskForPose(player, bodyPose, offhand);
        if (!result.masks[hand]) continue;
        auto const& item = offhand ? player.getOffhandSlot() : player.getSelectedItem();
        if (!item.isNull()) result.stacks[hand] = std::make_shared<ItemStack const>(item);
    }
    return result;
}

std::size_t drawPortraitHeldItems(MinecraftUIRenderContext& context, UiRect const& bitmapRect,
    PreviewHandGrips const& grips, PortraitHeldItems const& items) {
    if (!items.stacks[0] && !items.stacks[1]) return 0;
    IClientInstance& client = context.mClient;
    auto* player = client.getLocalPlayer();
    auto* renderer = client.getItemInHandRenderer();
    ScreenContext& screen = context.mScreenContext;
    auto& world = screen.camera.worldMatrixStack.get();
    if (!player || !renderer || world.stack->empty()) return 0;
    auto projection = uiHandProjection(screen, bitmapRect);
    if (!projection) return 0;

    BaseActorRenderContext actorContext(screen, client, client.getMinecraftGame_DEPRECATED());
    actorContext.mIsOnScreen = true;
    actorContext.mIgnoresLighting = true;
    ShaderColor& shader = screen.currentShaderColor;
    ShaderColor& dark = screen.currentShaderDarkColor;
    RestoreShaderColor const restore{shader, dark, *shader.color, *dark.color};
    auto const base = world.top()._m.get() * *projection;
    std::size_t submitted = 0;
    for (std::size_t hand = 0; hand < items.stacks.size(); ++hand)
        if (auto const& item = items.stacks[hand])
            submitted += drawHand(actorContext, *renderer, *player, world, base, *item, hand != 0,
                items.masks[hand], grips.slots[hand]);
    return submitted;
}
}
