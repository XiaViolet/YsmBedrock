#include "UiCardAnimator.h"

namespace ysm {
void UiCardAnimator::run() {
    std::unique_ptr<PreviewDepthRenderer> renderer;
    std::map<std::uint64_t, Actor> actors;
    std::uint64_t seen = 0;
    std::unique_lock lock(mutex);
    auto burstStart = Clock::now();
    while (!stop) {
        if (seen != revision) {
            std::vector<std::uint64_t> visible;
            for (auto const& s : slots) visible.push_back(s.serial);
            seen = revision;
            lock.unlock();
            std::erase_if(actors, [&](auto const& a) { return std::find(visible.begin(), visible.end(), a.first) == visible.end(); });
            if (visible.empty()) renderer.reset();
            lock.lock();
            continue;
        }
        auto now = seconds();
        Slot* chosen = nullptr;
        double nextDue = std::numeric_limits<double>::infinity();
        for (auto& slot : slots) {
            if (slot.failed) continue;
            auto due = std::max(slot.nextDue, slot.retry);
            if (due < nextDue) { nextDue = due; chosen = &slot; }
        }
        if (!chosen) {
            cv.wait(lock);
            burstStart = Clock::now();
            continue;
        }
        if (nextDue > now) {
            cv.wait_until(lock, std::chrono::time_point<Clock, std::chrono::duration<double>>(
                                    std::chrono::duration<double>(nextDue)));
            burstStart = Clock::now();
            continue;
        }
        constexpr int normal[] = {12, 20, 30}, active[] = {24, 30, 45};
        Slot job = *chosen;
        auto fps = (job.card.hover || job.card.focus) ? active[level] : normal[level];
        chosen->nextDue = now + 1. / std::min(fps, fpsLimit);
        auto root = library;
        lock.unlock();
        std::shared_ptr<TextureImage const> frame;
        bool failed = false;
        try {
            auto& actor = actors[job.serial];
            if (!actor.player) {
                std::optional<ModelPack> pack;
                if (job.card.tiles) {
                    actor.texture = job.card.texture;
                } else {
                    bool room = !job.card.roomFile.empty();
                    auto const& name = room ? job.card.roomFile : job.card.source;
                    std::filesystem::path path{std::u8string_view(reinterpret_cast<char8_t const*>(name.data()), name.size())};
                    pack = ModelPack::loadCatalogCard(room ? path : root / path, false, job.card.roomDigest, job.card.roomSize);
                    if (room && (pack->descriptor.at("spec") != job.card.spec ||
                        (pack->binaryOriginVersion() ? static_cast<int>(*pack->binaryOriginVersion()) : -1) != job.card.origin))
                        throw std::runtime_error("Room card identity changed");
                    actor.texture = pack->selectedTexture;
                }
                actor.player = pack ? std::make_unique<ModelPreview>(*pack) : job.card.tiles->forkForCard();
                actor.bytes = actor.player->cardStateBytes(!job.card.tiles);
                now = seconds();
                constexpr std::size_t budget = 256u << 20;
                std::size_t resident = 0;
                for (auto const& [id, item] : actors) resident += item.bytes;
                while (resident > budget && actors.size() > 1) {
                    auto victim = actors.end();
                    for (auto it = actors.begin(); it != actors.end(); ++it) {
                        if (it->first == job.serial) continue;
                        if (victim == actors.end() || it->second.used < victim->second.used) victim = it;
                    }
                    resident -= victim->second.bytes;
                    // Retain the last image while the least recently used controller gives up its memory.
                    lock.lock();
                    ++evictions;
                    for (auto& s : slots) if (s.serial == victim->first) { s.active = false; s.retry = now + 3.; }
                    lock.unlock();
                    actors.erase(victim);
                }
            }
            actor.used = now;
            if (!renderer) renderer = std::make_unique<PreviewDepthRenderer>();
            frame = cardart::render(*actor.player, *renderer, actor.texture, now - job.start,
                                    bool(job.card.tiles), job.state, job.card.source, &actor.previous);
        } catch (std::exception const&) { failed = true; }
        if (failed) actors.erase(job.serial);
        if (frame && job.image && frame->rgba == job.image->rgba) frame.reset();

        lock.lock();
        for (auto& slot : slots) if (slot.serial == job.serial) {
            slot.active = !failed;
            slot.failed = failed;
            if (frame) { slot.image = std::move(frame); ++generation; }
            break;
        }
        // Bound a saturated batch while letting all cards already due run back to back.
        if (Clock::now() - burstStart >= std::chrono::milliseconds(16)) {
            cv.wait_until(lock, Clock::now() + std::chrono::milliseconds(1), [&] { return stop || revision != seen; });
            burstStart = Clock::now();
        }
    }
}
}
