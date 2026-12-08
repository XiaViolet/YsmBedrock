#pragma once
#include "ModelPreview.h"
#include "PortraitCadence.h"
#include "PreviewDepthRenderer.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <thread>

namespace ysm {
namespace cardart {
struct Interaction {
    double hover = -1, fade = -1, focus = -1;
    void update(bool hovered, bool focused, double time) {
        if (hovered && hover < 0) { hover = time; fade = -1; }
        if (!hovered && hover >= 0) { hover = -1; fade = time; }
        if (focused && focus < 0) focus = time;
        if (!focused) focus = -1;
    }
};
struct FrameKey {
    std::uint64_t digest;
    std::size_t texture;
    bool hover, fade, focus;
    bool operator==(FrameKey const&) const = default;
};
inline std::shared_ptr<TextureImage const> render(ModelPreview const& player, PreviewDepthRenderer& renderer,
    std::size_t texture, double time, bool tile, Interaction const& state, std::string const& source = {},
    std::optional<FrameKey>* previous = nullptr) {
    auto pose = player.catalogPose(texture, time, tile, state.hover, state.fade, state.focus);
    FrameKey key{player.sampledPoseDigest(), texture, state.hover >= 0,
                 state.fade >= 0 && time - state.fade < player.catalogFadeSeconds(), state.focus >= 0};
    if (previous && *previous == key) return {};
    auto draw = player.catalogRigDraw(texture, pose, tile ? 54.f : 52.f, tile ? 82.f : 70.f);
    if (!draw.skin) return {};
    unsigned w = tile ? 108 : 104, h = tile ? 164 : 140;
    // Publishing a transparent frame also clears the preceding pose when every bone is hidden.
    auto image = renderer.renderRigged(draw,w,h);
    if (!tile) { image.height = 180; image.rgba.resize(104 * 180 * 4); }
    if (previous) *previous = key;
    image.path = source;
    return std::make_shared<TextureImage const>(std::move(image));
}
}
// The UI publishes only visible keys and interaction edges. Parsing, posing, rasterizing and releasing
// heavyweight controller state all run on this worker, including on a page change.
class UiCardAnimator {
    using Clock = std::chrono::steady_clock;
public:
    struct Card {
        std::string source;
        std::size_t texture = 0;
        std::shared_ptr<ModelPreview const> tiles;
        bool hover = false, focus = false;
        std::string roomFile;
        unsigned spec = 2;
        int origin = -1;
        std::uint64_t stamp = 0;
        std::string roomDigest;
        std::uint64_t roomSize = 0;
        bool same(Card const& other) const {
            return source == other.source && texture == other.texture && tiles == other.tiles && roomFile == other.roomFile && spec == other.spec && origin == other.origin && stamp == other.stamp && roomDigest == other.roomDigest && roomSize == other.roomSize;
        }
    };
    explicit UiCardAnimator(std::size_t residentBudget = 512u << 20);
    static UiCardAnimator& instance() { static UiCardAnimator animator; return animator; }
    void notifyFrame();
    void setDisplayRefreshHz(int hz) {
        std::scoped_lock lock(mutex);
        if (displayHz == hz) return;
        displayHz = hz;
        ++revision;
        wake();
    }
    void show(std::vector<Card> const& cards, int quality, std::filesystem::path const& root = {}, int fps = 0) {
        std::scoped_lock lock(mutex);
        auto now = seconds();
        const bool pageChanged = library != root || cards.size() != slots.size() ||
            !std::equal(cards.begin(), cards.end(), slots.begin(), [](auto const& c, auto const& s) { return c.same(s.card); });
        bool changed = pageChanged || fpsLimit != fps || level != quality;
        if (!changed) {
            for (std::size_t i = 0; i < cards.size(); ++i)
                if (slots[i].card.hover != cards[i].hover ||
                    slots[i].card.focus != cards[i].focus) { changed = true; break; }
        }
        if (!changed) return;
        std::vector<Slot> next;
        for (auto const& card : cards) {
            auto found = std::find_if(slots.begin(), slots.end(), [&](auto const& s) { return s.card.same(card); });
            Slot slot;
            if (found != slots.end() && library == root) slot = std::move(*found);
            else { slot.serial = ++serial; slot.start = now; }
            if (pageChanged || card.hover || card.focus) slot.suspended = false;
            if (card.hover != slot.card.hover || card.focus != slot.card.focus) {
                slot.state.update(card.hover, card.focus, now - slot.start);
                ++slot.interactionRevision;
                slot.nextDue = 0.;
                if (card.hover || card.focus) slot.failed = false;
            }
            slot.card = card;
            next.push_back(std::move(slot));
        }
        slots = std::move(next);
        // A closed page cannot supply another presentation beat to the next session.
        if (slots.empty()) lastFrameAt.store(-1., std::memory_order_relaxed);
        library = root;
        fpsLimit = fps;
        level = std::clamp(quality, 0, 2);
        if (!slots.empty() && !worker.joinable()) worker = std::thread([this] { run(); });
        ++revision;
        wake();
    }
    std::shared_ptr<TextureImage const> image(Card const& card) {
        std::scoped_lock lock(mutex);
        for (auto const& slot : slots) if (slot.card.source == card.source && slot.card.tiles == card.tiles && slot.card.texture == card.texture) return slot.image;
        return {};
    }
    std::uint64_t version() const { return generation.load(std::memory_order_relaxed); }
    Json diagnostics() {
        std::scoped_lock lock(mutex);
        std::size_t active = 0, failed = 0;
        Json paused = Json::array();
        for (auto const& slot : slots) {
            active += slot.active;
            failed += slot.failed;
            if (slot.suspended) paused.push_back(slot.card.source);
        }
        return {{"suspended_sources", std::move(paused)}, {"visible", slots.size()}, {"active", active}, {"failed", failed},
                {"display_refresh_hz", displayHz}, {"target_fps", menuPreviewFps(fpsLimit, displayHz, level)},
                {"frame_driven", recentFrame(seconds())}, {"evictions", evictions}, {"updates", version()}, {"loading",loading}, {"batches",batches},
                {"last_batch_ms",lastBatchMs}, {"avg_pose_ms",poseSamples ? poseMs/poseSamples : 0.},
                {"avg_gpu_ms",batches ? gpuMs/batches : 0.}};
    }
    static double seconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
    static std::string dots() { return std::string(1 + static_cast<int>(std::fmod(seconds() * 4., 3.)), '.'); }
    ~UiCardAnimator();
private:
    const std::size_t residentBudget;
    void wake();
    std::atomic<std::uint64_t> frameSeq{0};
    std::atomic<double> lastFrameAt{-1.};
    bool recentFrame(double now) const {
        return now - lastFrameAt.load(std::memory_order_relaxed) < .25;
    }
    void* wakeEvent = nullptr;
    std::size_t loading=0;
    std::uint64_t batches=0, poseSamples=0;
    double lastBatchMs=0,poseMs=0,gpuMs=0;
    struct Slot {
        Card card;
        std::uint64_t serial = 0, interactionRevision = 0;
        double start = 0., nextDue = 0., imageTime = 0.;
        cardart::Interaction state;
        bool active = false, failed = false, suspended = false;
        std::shared_ptr<TextureImage const> image;
    };
    struct Actor {
        std::unique_ptr<ModelPreview> player;
        std::size_t texture = 0, bytes = 0;
        std::optional<cardart::FrameKey> previous;
        double used = 0.;
    };
    void run();
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<Slot> slots;
    std::filesystem::path library;
    std::atomic<std::uint64_t> generation{0};
    std::uint64_t serial = 0, revision = 0, evictions = 0;
    int level = 1, fpsLimit = 0, displayHz = 60;
    bool stop = false;
    std::thread worker;
};
}
