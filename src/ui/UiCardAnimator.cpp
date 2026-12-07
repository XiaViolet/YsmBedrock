#include "UiCardAnimator.h"

namespace ysm {
namespace {
// Include decoded skin buffers and a conservative allowance for JSON nodes, compiled tracks and pose history.
std::size_t cost(ModelPack const& pack) {
    std::size_t bytes = (pack.mainGeometry.dump().size() + pack.animations.dump().size() +
                         pack.controllers.dump().size() + pack.functions.dump().size()) * 16 + (1u << 20);
    for (auto const& skin : pack.textures) for (auto const& image : {skin.uv, skin.normal, skin.specular})
        if (image) bytes += image->rgba.size() + image->encoded.size();
    for (auto const& image : {pack.previewBackground, pack.previewForeground, pack.icon, pack.thumbnail})
        if (image) bytes += image->rgba.size() + image->encoded.size();
    return bytes;
}
}

void UiCardAnimator::run() {
    std::unique_ptr<PreviewDepthRenderer> renderer;
    std::map<std::uint64_t, Actor> actors;
    std::uint64_t seen = 0;
    std::unique_lock lock(mutex);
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
        double best = 1.;
        for (auto& slot : slots) {
            if (slot.failed || now < slot.retry) continue;
            int fps = (slot.card.hover || slot.card.focus ? 8 : 2) * (level + 1);
            double debt = slot.last < 0 ? 1000. + fps : (now - slot.last) * fps;
            if (debt > best) { best = debt; chosen = &slot; }
        }
        if (!chosen) {
            if (slots.empty()) cv.wait(lock);
            else cv.wait_for(lock, std::chrono::milliseconds(20));
            continue;
        }
        Slot job = *chosen;
        chosen->last = now;
        auto root = library;
        auto const interval = std::chrono::milliseconds(1000 / (15 * (level + 1)));
        lock.unlock();
        std::shared_ptr<TextureImage const> frame;
        bool failed = false;
        try {
            auto& actor = actors[job.serial];
            if (!actor.player) {
                std::optional<ModelPack> pack;
                if (job.card.tiles) {
                    actor.bytes = job.card.tiles->cardStateBytes();
                    actor.texture = job.card.texture;
                } else {
                    bool room = !job.card.roomFile.empty();
                    auto const& name = room ? job.card.roomFile : job.card.source;
                    std::filesystem::path path{std::u8string_view(reinterpret_cast<char8_t const*>(name.data()), name.size())};
                    pack = room ? ModelPack::loadRoom(path) : ModelPack::load(root / path);
                    if (room && ("server:" + pack->localContentKey != job.card.source ||
                        pack->descriptor.at("spec") != job.card.spec ||
                        (pack->binaryOriginVersion() ? static_cast<int>(*pack->binaryOriginVersion()) : -1) != job.card.origin))
                        throw std::runtime_error("Room card identity changed");
                    actor.bytes = cost(*pack);
                    actor.texture = pack->selectedTexture;
                }
                constexpr std::size_t budget = 192u << 20;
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
                    for (auto& s : slots) if (s.serial == victim->first) s.retry = now + 3.;
                    lock.unlock();
                    actors.erase(victim);
                }
                // Oversized actors, including room/texture cards with no disk image, get one posed frame.
                failed = actor.bytes > budget;
                actor.player = pack ? std::make_unique<ModelPreview>(*pack) : job.card.tiles->forkForCard();
            }
            actor.used = now;
            if (!renderer) renderer = std::make_unique<PreviewDepthRenderer>();
            frame = cardart::render(*actor.player, *renderer, actor.texture, now - job.start,
                                    bool(job.card.tiles), job.state, job.card.source);
        } catch (std::exception const&) { failed = true; }
        if (failed) actors.erase(job.serial);
        if (frame && job.image && frame->rgba == job.image->rgba) frame.reset();

        lock.lock();
        for (auto& slot : slots) if (slot.serial == job.serial) {
            slot.failed = failed;
            if (frame) { slot.image = std::move(frame); ++generation; }
            break;
        }
        cv.wait_for(lock, interval, [&] { return stop || revision != seen; });
    }
}
}
