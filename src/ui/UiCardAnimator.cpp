#include "UiCardAnimator.h"
#include <windows.h>
#include <deque>
#include <future>

namespace ysm {
UiCardAnimator::UiCardAnimator() : wakeEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
void UiCardAnimator::wake() {
    if (wakeEvent) SetEvent(wakeEvent);
    cv.notify_one();
}
UiCardAnimator::~UiCardAnimator() {
    {
        std::scoped_lock lock(mutex);
        stop = true;
        wake();
    }
    if (worker.joinable()) worker.join();
    if (wakeEvent) CloseHandle(wakeEvent);
}

void UiCardAnimator::run() {
    auto timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    std::unique_ptr<PreviewDepthRenderer> renderer;
    std::map<std::uint64_t, Actor> actors;
    std::map<std::uint64_t,std::future<Actor>> loads;
    std::deque<std::vector<Slot>> pending;
    std::uint64_t seen=0;
    std::unique_lock lock(mutex);
    auto findSlot = [&](auto id) {
        return std::find_if(slots.begin(), slots.end(), [&](auto const& s) { return s.serial == id; });
    };
    auto wait = [&](double until) {
        if (!std::isfinite(until)) {
            cv.wait(lock);
            return;
        }
        if (timer && wakeEvent) {
            LARGE_INTEGER due;
            due.QuadPart = -std::max<LONGLONG>(1, LONGLONG((until - seconds()) * 1.e7));
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                // Reset under the same lock as show(): a page change cannot slip between reset and wait.
                ResetEvent(wakeEvent);
                HANDLE handles[]{wakeEvent, timer};
                lock.unlock();
                WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                lock.lock();
                return;
            }
        }
        cv.wait_until(lock, std::chrono::time_point<Clock, std::chrono::duration<double>>(
                                std::chrono::duration<double>(until)));
    };
    auto publish = [&](std::vector<Slot> const& jobs, std::vector<TextureImage> images) {
        bool changed = false;
        for (std::size_t i = 0; i < images.size(); ++i) {
            auto it = findSlot(jobs[i].serial);
            if (it == slots.end() || it->interactionRevision != jobs[i].interactionRevision)
                continue;
            auto& image = images[i];
            if (!it->card.tiles) {
                image.height = 180;
                image.rgba.resize(image.width * 180 * 4);
            }
            if (it->image && it->image->rgba == image.rgba) continue;
            image.path = it->card.source;
            it->image = std::make_shared<TextureImage const>(std::move(image));
            changed = true;
        }
        if (changed) ++generation;
    };
    // Keep independent load completions on the same clock so normal cards share one GPU readback.
    auto const phaseOrigin = seconds();
    while (!stop) {
        if (seen != revision) {
            if (renderer) renderer->discardPendingBatches();
            for (auto const& jobs : pending)
                for (auto const& s : jobs)
                    if (auto a = actors.find(s.serial); a != actors.end()) a->second.previous.reset();
            pending.clear();
            std::map<std::uint64_t, Actor> retired;
            for (auto it = actors.begin(); it != actors.end();) {
                if (findSlot(it->first) == slots.end())
                    retired.insert(actors.extract(it++));
                else
                    ++it;
            }
            seen = revision;
            bool empty = slots.empty();
            lock.unlock();
            retired.clear();
            if (empty) renderer.reset();
            lock.lock();
            if (seen != revision || stop) continue;
        }
        auto now = seconds();
        std::vector<Actor> retiredLoads;
        for (auto it = loads.begin(); it != loads.end();) {
            if (it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                ++it;
                continue;
            }
            auto slot = findSlot(it->first);
            try {
                auto actor = it->second.get();
                if (slot == slots.end())
                    retiredLoads.push_back(std::move(actor));
                else {
                    actor.used = now;
                    actors.emplace(slot->serial, std::move(actor));
                    slot->active = true;
                    std::size_t resident = 0;
                    for (auto const& [id, item] : actors) resident += item.bytes;
                    while (resident > (256u << 20) && actors.size() > 1) {
                        auto victim = actors.end();
                        for (auto a = actors.begin(); a != actors.end(); ++a)
                            if (a->first != slot->serial &&
                                (victim == actors.end() || a->second.used < victim->second.used))
                                victim = a;
                        resident -= victim->second.bytes;
                        auto evicted = findSlot(victim->first);
                        if (evicted != slots.end()) {
                            evicted->active = false;
                            evicted->retry = now + 3.;
                        }
                        retiredLoads.push_back(std::move(victim->second));
                        actors.erase(victim);
                        ++evictions;
                    }
                }
            } catch (std::exception const&) {
                if (slot != slots.end()) slot->failed = true;
            }
            it = loads.erase(it);
        }
        if (!retiredLoads.empty()) {
            // Large rigs from an obsolete page can finish loading after the next page opens.
            lock.unlock();
            retiredLoads.clear();
            lock.lock();
        }
        if (stop || seen != revision) continue;
        for (auto& slot : slots) {
            if (loads.size() >= 3) break;
            if (slot.failed || slot.retry > now || actors.contains(slot.serial) || loads.contains(slot.serial))
                continue;
            try {
                loads.emplace(slot.serial, std::async(std::launch::async, [card = slot.card, root = library] {
                                  Actor actor;
                                  if (card.tiles) {
                                      actor.player = card.tiles->forkForCard();
                                      actor.texture = card.texture;
                                  } else {
                                      bool room = !card.roomFile.empty();
                                      auto const& name = room ? card.roomFile : card.source;
                                      auto path = std::filesystem::u8path(name);
                                      auto pack = ModelPack::loadCatalogCard(room ? path : root / path, false,
                                                                             card.roomDigest, card.roomSize);
                                      if (room && (pack.descriptor.at("spec") != card.spec ||
                                                   (pack.binaryOriginVersion() ? int(*pack.binaryOriginVersion())
                                                                               : -1) != card.origin))
                                          throw std::runtime_error("Room card identity changed");
                                      actor.texture = pack.selectedTexture;
                                      actor.player = std::make_unique<ModelPreview>(pack);
                                  }
                                  actor.bytes = actor.player->cardStateBytes(!card.tiles);
                                  return actor;
                              }));
            } catch (std::exception const&) {
                slot.failed = true;
            }
        }
        loading = loads.size();
        if (!pending.empty()) {
            lock.unlock();
            std::vector<TextureImage> images;
            try {
                images = renderer->pollRiggedBatch();
            } catch (std::exception const&) {
                renderer->discardPendingBatches();
                for (auto& [id, a] : actors) a.previous.reset();
                pending.clear();
            }
            lock.lock();
            if (!images.empty()) {
                publish(pending.front(), std::move(images));
                pending.pop_front();
            }
            if (seen != revision || stop) continue;
        }
        now = seconds();
        double next = loads.empty() && pending.empty() ? std::numeric_limits<double>::infinity() : now + .002;
        constexpr int normal[]{24, 30, 60}, active[]{30, 60, 60};
        const bool ringFull = pending.size() >= 2;
        auto needsImmediate = [](Slot const& s) { return !s.image || s.nextDue == 0.; };
        if (ringFull && std::none_of(slots.begin(), slots.end(), [&](Slot const& s) {
                return !s.failed && actors.contains(s.serial) && s.nextDue <= now && needsImmediate(s);
            })) {
            wait(now + .002);
            continue;
        }
        std::vector<Slot> jobs;
        bool immediate = false;
        for (auto& s : slots) {
            if (s.failed) continue;
            if (!actors.contains(s.serial)) {
                if (s.retry > now) next = std::min(next, s.retry);
                continue;
            }
            next = std::min(next, s.nextDue);
            if (s.nextDue > now || (ringFull && !needsImmediate(s))) continue;
            jobs.push_back(s);
            immediate |= needsImmediate(s);
            if (jobs.size() == (s.card.tiles ? 4u : 10u)) break;
        }
        if (jobs.empty()) { wait(next); continue; }
        if (immediate && !pending.empty()) {
            renderer->discardPendingBatches();
            for (auto const& list:pending) for (auto const& s:list)
                if (auto a=actors.find(s.serial);a!=actors.end()) a->second.previous.reset();
            pending.clear();
        }
        lock.unlock();
        std::vector<PreviewRigDraw> draws;
        std::vector<Slot> changed;
        std::vector<cardart::FrameKey> keys;
        std::vector<std::uint64_t> failures;
        auto begin = seconds();
        for (auto const& s : jobs) {
            try {
                auto& a = actors.at(s.serial);
                a.used = now;
                bool tile = bool(s.card.tiles);
                double time = now - s.start;
                auto pose =
                    a.player->catalogPose(a.texture, time, tile, s.state.hover, s.state.fade, s.state.focus);
                cardart::FrameKey key{a.player->sampledPoseDigest(), a.texture, s.state.hover >= 0,
                                      s.state.fade >= 0 && time - s.state.fade < a.player->catalogFadeSeconds(),
                                      s.state.focus >= 0};
                if (s.nextDue == 0.) a.previous.reset(); // show() signaled an interaction edge.
                if (a.previous == key) continue;
                draws.push_back(a.player->catalogRigDraw(a.texture, pose, tile ? 54.f : 52.f, tile ? 82.f : 70.f));
                keys.push_back(key);
                changed.push_back(s);
            } catch (std::exception const&) {
                failures.push_back(s.serial);
            }
        }
        auto gpuStart = seconds();
        std::vector<TextureImage> images;
        bool submitted = false, rendererFailed = false;
        if (!draws.empty()) {
            try {
                if (!renderer) renderer = std::make_unique<PreviewDepthRenderer>();
                bool tile = bool(changed.front().card.tiles);
                unsigned w = tile ? 108 : 104, h = tile ? 164 : 140;
                if (immediate) {
                    images = renderer->renderRiggedBatch(draws, w, h);
                    submitted = images.size() == draws.size();
                } else if (renderer->submitRiggedBatch(draws, w, h)) {
                    pending.push_back(changed);
                    submitted = true;
                }
            } catch (std::exception const&) {
                // A replaced D3D device also invalidates both outstanding readbacks.
                rendererFailed = true;
                renderer.reset();
                pending.clear();
                for (auto& [id, actor] : actors) actor.previous.reset();
            }
            for (std::size_t i = 0; i < changed.size(); ++i) {
                auto& previous = actors.at(changed[i].serial).previous;
                if (submitted) previous = keys[i];
                else previous.reset();
            }
        }
        auto end = seconds();
        for (auto id : failures) actors.erase(id);
        lock.lock();
        for (auto id : failures)
            if (auto it = findSlot(id); it != slots.end()) {
                it->active = false;
                it->failed = true;
            }
        for (auto const& job : jobs) {
            auto slot = findSlot(job.serial);
            if (slot == slots.end() || slot->interactionRevision != job.interactionRevision) continue;
            auto& s = *slot;
            if (!submitted && std::any_of(changed.begin(), changed.end(), [&](auto const& c) { return c.serial == s.serial; }))
                continue;
            auto period = 1. / std::min(fpsLimit, (s.card.hover || s.card.focus) ? active[level] : normal[level]);
            if (s.nextDue > 0 && now - s.nextDue < period * 2) {
                s.nextDue += period;
                if (s.nextDue <= now) s.nextDue += period;
            } else {
                // The synchronous edge already produced a frame; reserve a full period before its next one.
                auto tick = std::ceil((now - phaseOrigin) / period);
                s.nextDue = phaseOrigin + (tick + 1) * period;
            }
        }
        if (!images.empty()) publish(changed, std::move(images));
        poseSamples += jobs.size();
        poseMs += (gpuStart - begin) * 1000;
        if (!draws.empty() && !submitted && seen == revision && !stop) wait(seconds() + (rendererFailed ? .1 : .002));
        if (submitted) {
            ++batches;
            lastBatchMs = (end - begin) * 1000;
            gpuMs += (end - gpuStart) * 1000;
        }
    }
    lock.unlock(); // Futures may still own immutable assets from an old page.
    if (timer) CloseHandle(timer);
}
}
