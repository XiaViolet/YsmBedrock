#pragma once
#include "ModelPreview.h"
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
inline std::shared_ptr<TextureImage const> render(ModelPreview const& player, PreviewDepthRenderer& renderer,
    std::size_t texture, double time, bool tile, Interaction const& state, std::string const& source = {}) {
    auto mesh = player.catalogFrame(texture, time, tile, state.hover, state.fade, state.focus);
    if (!mesh.skin) return {};
    unsigned w = tile ? 108 : 104, h = tile ? 164 : 140;
    // An authored pose may hide every bone for one frame. Publish that transparent frame to clear the preceding pose.
    auto image = mesh.vertices.empty() ? TextureImage{source, w, h, {}, std::vector<unsigned char>(w * h * 4), "RGBA"}
                                       : renderer.render(mesh, w, h);
    if (!tile) { image.height = 180; image.rgba.resize(104 * 180 * 4); }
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
        bool same(Card const& other) const {
            return source == other.source && texture == other.texture && tiles == other.tiles && roomFile == other.roomFile && spec == other.spec && origin == other.origin && stamp == other.stamp;
        }
    };
    static UiCardAnimator& instance() { static UiCardAnimator animator; return animator; }
    void show(std::vector<Card> const& cards, int quality, std::filesystem::path const& root = {}) {
        std::scoped_lock lock(mutex);
        auto now = seconds();
        bool changed = slots.size() != cards.size() || level != quality || library != root;
        if (!changed) {
            for (std::size_t i = 0; i < cards.size(); ++i)
                if (!slots[i].card.same(cards[i]) || slots[i].card.hover != cards[i].hover ||
                    slots[i].card.focus != cards[i].focus) { changed = true; break; }
        }
        if (!changed) return;
        std::vector<Slot> next;
        for (auto const& card : cards) {
            auto found = std::find_if(slots.begin(), slots.end(), [&](auto const& s) { return s.card.same(card); });
            Slot slot;
            if (found != slots.end() && library == root) slot = std::move(*found);
            else { slot.serial = ++serial; slot.start = now; }
            if (card.hover != slot.card.hover || card.focus != slot.card.focus) {
                slot.state.update(card.hover, card.focus, now - slot.start);
                slot.last = -1.; slot.retry = 0.;
                if (card.hover || card.focus) slot.failed = false;
            }
            slot.card = card;
            next.push_back(std::move(slot));
        }
        slots = std::move(next);
        library = root;
        level = std::clamp(quality, 0, 2);
        if (!slots.empty() && !worker.joinable()) worker = std::thread([this] { run(); });
        ++revision;
        cv.notify_one();
    }
    std::shared_ptr<TextureImage const> image(Card const& card) {
        std::scoped_lock lock(mutex);
        for (auto const& slot : slots) if (slot.card.source == card.source && slot.card.tiles == card.tiles && slot.card.texture == card.texture) return slot.image;
        return {};
    }
    std::uint64_t version() const { return generation.load(std::memory_order_relaxed); }
    static double seconds() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
    static std::string dots() { return std::string(1 + static_cast<int>(std::fmod(seconds() * 4., 3.)), '.'); }
    ~UiCardAnimator() {
        { std::scoped_lock lock(mutex); stop = true; }
        cv.notify_one();
        if (worker.joinable()) worker.join();
    }
private:
    struct Slot {
        Card card;
        std::uint64_t serial = 0;
        double start = 0., last = -1., retry = 0.;
        cardart::Interaction state;
        bool failed = false;
        std::shared_ptr<TextureImage const> image;
    };
    struct Actor {
        std::unique_ptr<ModelPreview> player;
        std::size_t texture = 0, bytes = 0;
        double used = 0.;
    };
    void run();
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<Slot> slots;
    std::filesystem::path library;
    std::atomic<std::uint64_t> generation{0};
    std::uint64_t serial = 0, revision = 0;
    int level = 1;
    bool stop = false;
    std::thread worker;
};
}
