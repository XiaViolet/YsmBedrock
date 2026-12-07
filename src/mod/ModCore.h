#pragma once

#include "ModelLocalization.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/mod/ModManagerRegistry.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/input/KeyInputEvent.h"
#include "ll/api/event/input/MouseInputEvent.h"
#include "ll/api/event/render/UIRenderEvent.h"
#include "ll/api/event/client/ClientStartJoinLevelEvent.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientCancelJoinLevelEvent.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/components/ClientSkinSystem.h"
#include "mc/client/components/ClientSkin.h"
#include "mc/client/model/GeometryGroup.h"
#include "mc/client/model/GeometryInfo.h"
#include "mc/client/model/Geometry.h"
#include "mc/world/actor/player/SerializedSkinRef.h"
#include "mc/world/actor/player/SerializedSkinImpl.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/input/ClientMoveInputHandler.h"
#include "mc/entity/components/MoveInputComponent.h"
#include "mc/client/options/IOptionRegistry.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/sound/SoundEngine.h"
#include "mc/deps/audio/SoundSystemBase.h"
#include "mc/deps/audio/ServerSoundHandle.h"
#include "mc/deps/audio/PlaySoundOptions.h"
#include "mc/deps/audio/PlayingSoundAttributes.h"
#include "mc/deps/core/file/Path.h"
#include "mc/client/renderer/screen/MinecraftUIRenderContext.h"
#include "ModelPack.h"
#include "DeferredModelAudio.h"
#include "ModelLibrary.h"
#include "SkinRuntime.h"
#include "NativePbrDrawProbe.h"
#include "AnimationRuntime.h"
#include "NativeRenderBindings.h"
#include "HandSlotBinding.h"
#include "NativeAddonHands.h"
#include "NativeGunArms.h"
#include "NativePoseLayout.h"
#ifdef YSM_COMPARE_EQUIPMENT
#include "NativeEquipmentEvaluation.h"
#endif
#include "mc/client/renderer/actor/ActorResourceDefinition.h"
#include "mc/world/actor/animation/BoneOrientation.h"
#include "NativeReplacedResources.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "mc/world/Minecraft.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "NativeModelRelay.h"
#include "NativeBoneVisual.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "NativeModelParticles.h"
#include "NativeModelAudio.h"
#include "mc/client/renderer/actor/v2/DataDrivenRendererV2.h"
#include "mc/deps/minecraft_renderer/resources/MERSUniformData.h"
#include "KeyBindings.h"
#include "ModPaths.h"
#include "mod/ModSettings.h"
#include "mod/ModReports.h"
#include "TaczCompat.h"
#include "NativeYsmUi.h"
#include "NativeMenuTouch.h"
#include "NativeModelPicker.h"
#include "NativeWeather.h"
#include "mc/client/network/ClientNetworkHandler.h"
#include "mc/client/network/LegacyClientNetworkHandler.h"
#include "mc/client/multiplayer/ClientLevel.h"
#include "mc/network/packet/AddActorPacket.h"
#include "mc/network/packet/LevelEventPacket.h"
#include "mc/network/packet/StartGamePacket.h"
#include "mc/client/renderer/controller/RenderController.h"
#include "mc/client/model/models/DataDrivenGeometry.h"
#include "mc/client/renderer/game/ItemInHandRenderer.h"
#include "mc/deps/minecraft_renderer/game/ItemContextFlags.h"
#include "mc/client/renderer/BaseActorRenderContext.h"
#include "mc/deps/renderer/Camera.h"
#include <glm/gtc/matrix_transform.hpp>
#include "mc/client/world/actor/animation/ClientAnimationComponent.h"
#include "mc/client/renderer/actor/ActorRenderData.h"
#include "mc/client/renderer/actor/ActorRenderDispatcher.h"
#include "mc/client/renderer/actor/ActorRenderer.h"
#include "mc/client/model/models/DataDrivenModel.h"
#include "mc/client/model/models/SkinnedMeshGroup.h"
#include "mc/client/model/models/SkinnedMesh.h"
#include "mc/client/model/models/MeshInstanceConstants.h"
#include "mc/client/model/geom/ModelPart.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/components/ProjectileItemComponent.h"
#include "mc/world/item/components/ShooterItemComponent.h"
#include "mc/world/item/CrossbowItem.h"
#include "mc/world/level/Spawner.h"
#include "mc/world/actor/player/PlayerItemInUse.h"
#include "mc/world/actor/ActorDefinitionIdentifier.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorType.h"
#include "NativeShoulderParrot.h"
#include "mc/world/actor/animation/AttachableSlotIndex.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/entity/components_json_legacy/ProjectileComponent.h"
#include <Windows.h>
#include <shellapi.h>
#include <fstream>
#include <optional>
#include <atomic>
#include <bit>
#include <chrono>
#include <future>
#include <cstdint>
#include <utility>

namespace ysm {

struct AudioHost {
    struct Voice {
        uint64_t handle;
        std::string owner;
        bool firstPerson;
        std::shared_ptr<ModelAudio const> clip;
        std::optional<std::string> id;
        bool looping = false;
        bool observedPlaying = false;
        WeakEntityRef entity;
        PlayingSoundState playback;
        bool reportedMove = false;
        std::string event;
        std::optional<std::weak_ptr<void const>> source;
        NativeSoundReadback lastUpdate;
        std::shared_ptr<AudioTicket> decode;
        std::string soundPath;
        float pitch = 1;
        std::chrono::steady_clock::time_point startDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    };
    std::vector<Voice> voices;
    DeferredModelAudio deferredAudio;
    std::set<std::string> missingSounds;
    std::set<std::string> reportedSounds;
    Json audioHistory = Json::array();
};

struct InputHost {
    KeyBindings keys;
    std::map<std::string, std::string> modVersions;
};

void prepareMenuScreenQuery(IClientInstance& client);

void installSkinHooks();
void removeSkinHooks();
void installHandHooks();
void removeHandHooks();
void installRenderHooks();
void removeRenderHooks();
void installMiscHooks();
void removeMiscHooks();
void installEquipmentSetupHooks();
void removeEquipmentSetupHooks();
void installTargetHooks();
void removeTargetHooks();
void removeSurfaceHooks();
void removeMenuQueryHook();

struct Mod {

    std::shared_ptr<ModelPack> pack;
    std::optional<ModelLibrary> library;
    bool cardPrewarmed = false;
    AnimationRuntime::Prepared startupAnimation;
    SkinRuntime runtime;
    std::atomic_uint skinPublishDepth{0};
    std::atomic_uint64_t skinFrame{0};
    AnimationRuntime animation;
    NativeModelRelay relay;
    std::shared_ptr<NativeReplacedResources> targetStorage = std::make_shared<NativeReplacedResources>();
    NativeReplacedResources& targetResources = *targetStorage;
    bool targetRenderingEnabled = false;
    std::set<std::string> targetRendererTypes;
    Json targetRendererReports = Json::array();
    MolangRoamingSession roaming;
    void const* roamingLevel = nullptr;
    ll::mod::NativeMod* self = nullptr;
    report::Writer reports;
    std::shared_ptr<TextureImage const> uiIcons, uiDefaultCard;
    Player* lastPlayer = nullptr;
    std::optional<std::chrono::steady_clock::time_point> applyAfter;

    std::chrono::steady_clock::time_point applyWaitStarted{};
    bool applyWaitFallback = false;

    bool earlySkinApply = false;
    std::size_t skinOverwriteRefreshes = 0;
    std::atomic<bool> toggleRequested = false;
    NativeYsmUi ui;
    Json uiSettings = YsmUi::defaultSettings();
    std::optional<std::chrono::steady_clock::time_point> settingsSaveAt;
    std::atomic_bool debugOverlay{false};
    std::atomic<bool> arkeShaderEnabled{false};
    std::chrono::steady_clock::time_point nextArkeCheck{};
    void refreshArkeShader() {
        auto now = std::chrono::steady_clock::now();
        if (now < nextArkeCheck) return;
        nextArkeCheck = now + std::chrono::seconds(2);
        auto arke = ll::mod::ModManagerRegistry::getInstance().getMod("arke");
        bool enabled = false;
        if (arke && arke->isEnabled() && uiSettings.value("arke_extra_emissive_layer", false)) {
            std::ifstream stream(arke->getModDir() / "config.json");

            std::array<char, 4097> bytes;
            stream.read(bytes.data(), bytes.size());
            auto count = stream.gcount();
            if (!stream.bad() && count > 0 && count < static_cast<std::streamsize>(bytes.size())) {
                auto config = Json::parse(bytes.begin(), bytes.begin() + count, nullptr, false);
                enabled = config.is_object() && config.contains("enabled") && config["enabled"] == true &&
                    config.contains("shaderpack") && config["shaderpack"].is_string() &&
                    !config["shaderpack"].get_ref<std::string const&>().empty();
            }
        }
        arkeShaderEnabled.store(enabled, std::memory_order_relaxed);
    }
    std::shared_ptr<ModelPreview const> uiPreview;
    std::uint64_t uiGeneration = 1;
    struct LoadRequest { std::string source; bool wear; std::string texture; };
    std::optional<LoadRequest> queuedModel;
    std::string uiMessage;
    struct PreparedSelection {
        bool wear = false;
        ModelChoice choice;
        AnimationRuntime::Prepared animations;
        SkinRuntime::Prepared skin;
        std::shared_ptr<ModelPreview const> preview;
        std::optional<ModelLibrary> library;
    };
    struct ModelJob {
        std::future<PreparedSelection> future;
        std::shared_ptr<std::atomic<unsigned>> completed;
        std::stop_source cancellation;
        std::uint64_t epoch;
    };
    std::optional<ModelJob> modelJob;
    enum class BrowseKind { Catalog, ImportFile, ImportFolder };
    struct BrowseRequest {
        BrowseKind kind;
        std::string source;
        HWND owner;
    };
    struct BrowseResult {
        bool scanned = false;
        ModelChoice choice;
        std::shared_ptr<LibraryPreview> info;
        std::shared_ptr<ModelPreview const> renderer;
    };
    std::future<BrowseResult> browseJob;
    std::stop_source browseStop;
    std::optional<BrowseRequest> nextBrowse;
    std::shared_ptr<LibraryPreview const> browseInfo;
    std::shared_ptr<ModelPreview const> browseRenderer;
    std::string browseLoading;
    bool returnAfterPicker = false;
    struct CardRead {
        ModelCardRequest request;
        std::future<std::optional<CachedModelMetadata>> future;
    };
    std::optional<CardRead> cardRead;
    std::optional<PreparedSelection> pendingModel;
    std::uint64_t selectionEpoch = 0;
    ll::event::ListenerPtr keyListener;
    ll::event::ListenerPtr mouseListener, uiListener;
    std::vector<ll::event::ListenerPtr> weatherListeners;
    Json uiRenderContexts = Json::array();
    AudioHost audio;
    InputHost input;

    static Mod& getInstance() { static Mod instance; return instance; }

    bool usesArkeShader() const;
    std::filesystem::path animationDiagnostics() const;
    std::shared_ptr<TextureImage const> loadUiImage(std::string const& relative) const;
    bool load();
    bool enable();
    void status(std::string const& stage);
    void applyInputSettings();
    void saveUiSettings();
    void updateCatalogCards();
    void resetBrowse();
    void requestBrowse(BrowseKind kind, std::string const& source = {});
    void pollBrowse();
    void refreshUi(IClientInstance& client);
    void uiCommands(IClientInstance& client, Player& player);
    void renderFirstPerson(BaseActorRenderContext& context, std::function<void()> const& draw);
    bool ownsMenuPointer(IClientInstance const& client) const;
    bool suppressMenuMouseCapture(IClientInstance const& client);
    void geometryStatus(ClientSkin const& skin, SerializedSkinRef const& serialized);
    void updateRenderTexture(ClientSkinInfoData& skin, SerializedSkinRef const& serialized);
    void prepareGeometry(RenderController& controller, std::shared_ptr<DataDrivenGeometry> const& geometry, RenderParams& params);
    std::span<BoneVisual const> boneVisuals(SkinnedMesh const& mesh, RenderController const* controller,
        std::span<BoneVisual> local, std::vector<BoneVisual>& overflow);
    bool needsIndividualSurfaces(Actor& actor) const;
#ifdef YSM_COMPARE_EQUIPMENT
    bool samplesEquipmentPose(Actor const& actor) const;
#endif
    bool hasPlayerModel(Actor const& actor) const;
    unsigned handDrawMask(Actor const& actor, AttachableSlotIndex slot, bool nativeUi) const;
    int usingHand(Actor const& actor) const;
    bool drivesLanceCharge(Actor const& actor) const;
    bool drawParrot(BaseActorRenderContext& context, ActorRenderData& data, std::function<void()> const& draw);
    bool drawPassenger(Actor& actor, BaseActorRenderContext& context, std::function<void()> const& draw);
    bool suppressNativeGlideRotation(Actor const& actor, bool firstPerson, std::array<float, 2> const& rotation);
    void bindResourceTexture(SerializedSkinRef const& skin, std::shared_ptr<ActorResourceDefinition> const& definition);
    void frameUpdate(IClientInstance& client);
    void reportFirstPersonPass(bool rendered);
    void prepareAnimationForRender(ActorRenderData& data, AnimationComponent& component);
    std::shared_ptr<DataDrivenModel> resolveTargetModel(ActorRenderData& data, std::shared_ptr<DataDrivenModel> model);
    std::shared_ptr<ActorRenderer> resolveTargetRenderer(Actor& actor, std::shared_ptr<ActorRenderer> renderer);
    bool usesTargetRendering() const;
    void entityLoaded(Actor const& actor, CompoundTag const& data);
    void entitySaving(Actor const& actor, CompoundTag& data);
    void observeTargetMount(Actor const& actor);
    void recordProjectileOwner(Actor const& actor, ActorUniqueID const& owner);
    void publishSpawnedArrow(Actor* arrow, Actor* shooter);
    void recordProjectileShot(Actor& actor, ProjectileComponent const& component);
    void recordClientActorSpawn(Actor const& actor, LocalPlayer const* localPlayer);
    bool drawTarget(ActorRenderer& original, BaseActorRenderContext& context, ActorRenderData& data);
    void probeActorRenderer(Actor& actor, std::shared_ptr<ActorRenderer> const& renderer);
    void resetRoamingConnection();
    RoamingInstallationId drainRoaming(AnimationRuntime& source, bool retire = false);
    void recordAudio(IClientInstance& client, SoundCue const& cue, std::string const& result);
    void stopModelAudio(IClientInstance& client, bool all = false);
    static uint64 playRawSound(SoundSystemBase& system, std::string const& name, std::vector<unsigned char> const& bytes,
        Vec3 const& origin, float volume, float pitch, bool looping);
    void updateModelAudio(IClientInstance& client);
    void playModelAudio(IClientInstance& client, ModelPack const& model, WeakEntityRef const& entity, std::span<SoundCue const> cues,
        std::shared_ptr<void const> const& source = {});
    void endModel(IClientInstance& client, Player& player);
    void dispatchAnimationEffects(IClientInstance& client, Player& player);
    void tick(IClientInstance& client);
    void cycleTexture(IClientInstance& client, Player& player, std::string const& selected = {});
    void apply(IClientInstance& client, Player& player);
    void invalidateModelLoad();
    void requestModelLoad(IClientInstance& client, std::string target = {}, bool wear = false, std::string texture = {});
    void pollModelLoad(IClientInstance& client, Player* player);
    void publishModel(IClientInstance& client, Player& player, std::shared_ptr<ModelPack> const& source, AnimationRuntime::Prepared prepared, bool wear = false, SkinRuntime::Prepared skin = {});
    bool disable();
    void tickWithoutPlayer(IClientInstance& client);
    void tickPlayerSwitch(IClientInstance& client, Player* player);
    void tickModelTick(IClientInstance& client, Player* player);
    bool uiCommandBrowse(UiCommand const& c);
    bool uiCommandRoom(UiCommand const& c);
    bool uiCommandLibrary(IClientInstance& client, UiCommand const& c);
    bool uiCommandModel(IClientInstance& client, Player& player, UiCommand const& c);
    bool uiCommandVisibility(UiCommand const& c);
    bool uiCommandSettings(IClientInstance& client, Player& player, UiCommand const& c);
    bool matchesAudioOwner(AudioHost::Voice const& voice, SoundCue const& cue, std::shared_ptr<void const> const& source) const;
    void stopModelCue(IClientInstance& client, SoundCue const& cue, std::shared_ptr<void const> const& source);
    void playModelCue(IClientInstance& client, ModelPack const& model, Vec3 const& origin, WeakEntityRef const& entity,
        SoundCue const& cue, std::shared_ptr<void const> const& source);
};

}
