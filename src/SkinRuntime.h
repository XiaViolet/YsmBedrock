#pragma once
#include "ModelPack.h"
#include "SkinPublication.h"
#include "NativeTextureSet.h"
#include "mc/deps/json/Value.h"
#include <atomic>
#include <memory>
#include <functional>
#include <mutex>
class IClientInstance;
class Player;
class SerializedSkinRef;
struct ClientSkin;
class ClientSkinInfoData;
struct BedrockTextureData;
class ResourceLocation;
class ActorResourceDefinition;
namespace mce { class TextureGroup; struct Image; }
namespace ysm {
class NativeTextureUpload;

class SkinTextureResources {
    friend class SkinRuntime;
    ModelTexture variant;
    PbrEncoding encoding;
    std::mutex mutex;
    std::weak_ptr<mce::Image const> pixels;
    std::map<std::weak_ptr<mce::TextureGroup>, std::weak_ptr<NativeTextureUpload>, std::owner_less<>> uploads;
    std::shared_ptr<mce::Image const> image();
    std::shared_ptr<NativeTextureUpload> acquire(std::shared_ptr<mce::TextureGroup> const&, bool& reused);
public:
    SkinTextureResources(ModelTexture const& texture, PbrEncoding format) : variant(texture), encoding(format) {}
};
class SkinRuntime {
    struct TextureBindingState;
    std::shared_ptr<SkinTextureResources> resources;
    std::shared_ptr<NativeTextureUpload> resident;
    std::unique_ptr<SerializedSkinRef> original;
    std::unique_ptr<SerializedSkinRef> applied;
    std::shared_ptr<mce::Image const> renderImage;
    std::string activeKey;
    std::string renderId;
    std::string renderName;
    NativeTextureSet uploadedTexture;
    std::atomic<std::shared_ptr<TextureBindingState>> textureBinding;
    SkinRefreshBudget refreshBudget;
    bool active = false;
public:

    struct PreparedData {
        std::string owner;
        std::string key;
        std::string const* document{};
        ModelTexture variant;
        ::Json::Value geometry;
        double parseMs{};
    };
    using Prepared = std::unique_ptr<PreparedData>;
    static Prepared prepare(ModelPack const& pack, std::string_view owner, std::string const& geometry);

    static std::string_view playerSkinReadiness(IClientInstance& client, Player& player);
    SkinRuntime();
    ~SkinRuntime();
    void apply(IClientInstance& client, Player& player, ModelPack const& pack, std::string_view owner = {},
        std::string const* preparedGeometry = nullptr, std::shared_ptr<SkinTextureResources> shared = {}, Prepared prepared = {});
    bool updateRenderTexture(IClientInstance& client, ClientSkinInfoData& skin, SerializedSkinRef const& serialized);
    bool refreshIfReplaced(IClientInstance& client, Player& player, std::uint64_t frame);
    void restore(IClientInstance& client, Player& player);
    bool isActive() const { return active; }
    NativeTextureSet renderTexture() const { return uploadedTexture; }
    NativeTextureSet publishedTextures() const;
    std::string const& textureName() const { return renderName; }
    void bindResourceTexture(SerializedSkinRef const& skin, std::shared_ptr<ActorResourceDefinition> const& definition);
    void reset();
    void vanillaHands(Player& player, std::function<void()> const& draw);
};
}
