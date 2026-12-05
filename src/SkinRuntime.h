#pragma once
#include "ModelPack.h"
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
// One immutable model variant. The room's warm model cache keeps only weak
// references to native resources once the last visible owner releases them.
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
    bool active = false;
public:
    // Pure CPU preparation. Published once, only after the caller revalidates
    // the actor, world session and selection. Native skin/GPU calls stay in apply.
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
    SkinRuntime();
    ~SkinRuntime();
    void apply(IClientInstance& client, Player& player, ModelPack const& pack, std::string_view owner = {},
        std::string const* preparedGeometry = nullptr, std::shared_ptr<SkinTextureResources> shared = {}, Prepared prepared = {});
    bool updateRenderTexture(IClientInstance& client, ClientSkinInfoData& skin, SerializedSkinRef const& serialized);
    bool refreshIfReplaced(IClientInstance& client, Player& player);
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
