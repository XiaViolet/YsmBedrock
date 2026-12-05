#include "NativeGunArms.h"
#include "ModelPreview.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "mc/client/renderer/Tessellator.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include "mc/deps/minecraft_renderer/renderer/Mesh.h"
#include "mc/deps/minecraft_renderer/renderer/TexturePtr.h"
#include "mc/deps/minecraft_renderer/resources/OffscreenCaptureDescription.h"
#include "mc/deps/minecraft_renderer/resources/ServerTexture.h"
#include <cmath>
#include <utility>

namespace ysm {
namespace {
using Texture = std::variant<std::monostate, mce::TexturePtr, mce::ClientTexture, mce::ServerTexture>;
using MeshDraw = void (mce::Mesh::*)(mce::MeshContext&, mce::MaterialPtr const&, Texture const&,
    uint, uint, OffscreenCaptureDescription const&, mce::IndexBufferContainer const*) const;

struct ArmPass {
    ScreenContext& screen;
    std::shared_ptr<ClientGeometry const> geometry;
    std::shared_ptr<BedrockTextureData const> color;
};
thread_local ArmPass* current = nullptr;

// The provider binds this dedicated atlas only when drawing player-skin limbs.
// Gun-pack geometry and skinned weapons use different textures.
bool playerArmTexture(Texture const& texture) {
    auto const* tex = std::get_if<mce::TexturePtr>(&texture);
    if (!tex || !tex->mResourceLocationPtr) return false;
    std::string_view path = tex->mResourceLocationPtr->mPath->value;
    if (!path.starts_with("tacz/runtime/")) return false;
    path.remove_prefix(sizeof("tacz/runtime/") - 1);
    auto number = [](std::string_view& value) {
        auto end = value.find_first_not_of("0123456789");
        auto count = std::min(end, value.size());
        value.remove_prefix(count);
        return count != 0;
    };
    if (!number(path) || !path.starts_with('/')) return false;
    path.remove_prefix(1);
    if (!number(path) || !path.starts_with("/arms/")) return false;
    path.remove_prefix(sizeof("/arms/") - 1);
    return number(path) && path.empty();
}
struct PlayerLimb { mce::Mesh const* mesh{}; std::weak_ptr<void> buffer; };
thread_local std::array<PlayerLimb, 4> playerLimbs;
int playerArmSlot(mce::Mesh const& mesh) {
    auto const& buffer = mesh.mVertexBuffer->mResourcePointerBlock;
    if (buffer) for (unsigned i = 0; i < playerLimbs.size(); ++i)
        if (playerLimbs[i].mesh == &mesh && playerLimbs[i].buffer.lock() == buffer) return i;
    // Buffered meshes upload lazily on the first draw. Classify the actual
    // player box while CPU vertices still exist, then remember its GPU owner.
    auto const& positions = *mesh.mMeshData->mPositions;
    if (positions.size() != 24) return -1;
    glm::vec3 lo(16.f), hi(-16.f);
    for (auto const& p : positions) { lo = glm::min(lo, p * 16.f); hi = glm::max(hi, p * 16.f); }
    bool sleeve = std::abs(lo.y + .25f) < .01f;
    float inflation = sleeve ? .25f : 0.f;
    auto near = [](float a, float b) { return std::abs(a - b) < .01f; };
    bool left = lo.x > 0.f;
    float width = hi.x - lo.x - 2.f * inflation;
    if (!near(lo.y, -inflation) || !near(hi.y, 12.f + inflation)
        || !near(lo.z, -2.f - inflation) || !near(hi.z, 2.f + inflation)
        || !near(left ? lo.x : -hi.x, 4.f - inflation) || (!near(width, 3.f) && !near(width, 4.f))) return -1;
    return (left ? 0 : 2) + int(sleeve);
}

struct ArmMesh {
    std::optional<mce::Mesh> mesh;
    uint vertices = 0;
    bool attempted = false;
};
struct ArmMeshes {
    std::weak_ptr<ClientGeometry const> geometry;
    std::weak_ptr<mce::BufferResourceService> buffers;
    std::array<ArmMesh, 2> sides;
    void reset() {
        for (auto& arm : sides) { arm.mesh.reset(); arm.attempted = false; arm.vertices = 0; }
        geometry.reset(); buffers.reset();
    }
};
thread_local ArmMeshes cached;
ArmMesh const& armMesh(ArmPass const& pass, bool left) {
    auto& service = pass.screen.tessellator.mBufferResourceService;
    if (cached.geometry.lock() != pass.geometry || service.owner_before(cached.buffers) || cached.buffers.owner_before(service)) {
        cached.reset();
        cached.geometry = pass.geometry;
        cached.buffers = service;
    }
    auto& arm = cached.sides[left];
    if (arm.attempted && (!arm.mesh || arm.mesh->isValid())) return arm;
    arm.attempted = true;
    auto vertices = gunArmVertices(*pass.geometry, left);
    if (vertices.empty()) return arm;
    Tessellator batch(service);
    batch.begin({}, mce::PrimitiveMode::QuadList, static_cast<int>(vertices.size()), false);
    batch.color(1.f, 1.f, 1.f, 1.f);
    for (auto const& v : vertices) {
        batch.mNextUV[0] = v.uv;
        batch.mNextUV[1] = glm::vec2(1);
        batch.mNextNormal = glm::vec4(v.normal, 0);
        batch.vertex(v.position.x, v.position.y, v.position.z);
    }
    arm.mesh.emplace(batch.end(Tessellator::UploadMode::Buffered, "ysm player gun arm", {}));
    arm.vertices = static_cast<uint>(vertices.size());
    return arm;
}
LL_TYPE_INSTANCE_HOOK(DrawPlayerArm, ll::memory::HookPriority::Normal, mce::Mesh,
    static_cast<MeshDraw>(&mce::Mesh::renderMesh), void, mce::MeshContext& ctx, mce::MaterialPtr const& mat,
    Texture const& tex, uint start, uint count, OffscreenCaptureDescription const& capture, mce::IndexBufferContainer const* indices) {
    if (start || count != 24 || indices || !playerArmTexture(tex)) {
        origin(ctx, mat, tex, start, count, capture, indices);
        return;
    }
    int slot = playerArmSlot(*this);
    if (slot >= 0 && current) {
        ArmMesh const* arm = nullptr;
        try { arm = &armMesh(*current, slot < 2); }
        catch (std::exception const&) { /* The original player mesh remains available. */ }
        if (arm && arm->mesh && arm->mesh->isValid()) {
            if ((slot & 1) == 0) {
                Texture texture{*current->color->mClientTexture};
                arm->mesh->renderMesh(ctx, mat, texture, 0, arm->vertices, capture, nullptr);
            }
            return;
        }
    }
    origin(ctx, mat, tex, start, count, capture, indices);
    if (slot >= 0) playerLimbs[slot] = {this, mVertexBuffer->mResourcePointerBlock};
}
using Hooks = ll::memory::HookRegistrar<DrawPlayerArm>;
std::unique_ptr<Hooks> hooks;
}
void drawWithGunArms(ScreenContext& screen, std::shared_ptr<ClientGeometry const> geometry,
    std::shared_ptr<BedrockTextureData const> color, std::function<void()> const& draw) {
    ArmPass pass{screen, std::move(geometry), std::move(color)};
    struct Restore {
        ArmPass* previous;
        ~Restore() { current = previous; }
    } restore{std::exchange(current, pass.geometry && pass.color && pass.color->mClientTexture->mResourcePointerBlock ? &pass : nullptr)};
    draw();
}
void installGunArmHooks() { hooks = std::make_unique<Hooks>(); }
void removeGunArmHooks() { hooks.reset(); cached.reset(); playerLimbs = {}; }
}

