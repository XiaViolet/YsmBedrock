#pragma once

#include "ui/UiScene.h"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ysm::uiframe {

class SceneGate {
    std::uint64_t revision_ = 0;
    bool lastHud_ = true;
    bool primed_ = false;
public:
    bool changed(std::uint64_t revision, bool hud) {
        bool result = !primed_ || hud || lastHud_ || revision != revision_;
        primed_ = true;
        revision_ = revision;
        lastHud_ = hud;
        return result;
    }

    void invalidate() { primed_ = false; }
};

inline bool hasTextItems(std::span<UiPaint const> paint) {
    for (auto const& item : paint)
        if (item.isAtlasItem()) return true;
    return false;
}

struct ImageSlot { std::size_t paint = 0; };
inline void collectImageSlots(std::span<UiPaint const> paint, std::vector<ImageSlot>& slots) {
    slots.clear();
    for (std::size_t index = 0; index < paint.size(); ++index)
        if (paint[index].isImage()) slots.push_back(ImageSlot{index});
}

struct Counters {
    std::uint64_t frames = 0;
    std::uint64_t sceneChanges = 0;
    std::uint64_t meshBuilds = 0;
    std::uint64_t meshCacheHits = 0;
    std::uint64_t atlasBuilds = 0;
    std::uint64_t atlasUploads = 0;
    std::uint64_t atlasCacheHits = 0;
    std::uint64_t imageUploads = 0;
    std::uint64_t imageCacheHits = 0;
    std::uint64_t imageDraws = 0;
    std::uint64_t textQuads = 0;

    std::uint64_t meshVertexCalls = 0;
    std::uint64_t meshColorCalls = 0;
    std::uint64_t paintScans = 0;
    std::uint64_t paintItemsScanned = 0;
    std::uint64_t cursorBuilds = 0;

    std::uint64_t previewSubmits = 0;
    std::uint64_t previewCompleted = 0;
    std::uint64_t previewCadenceSkips = 0;
    std::uint64_t previewStaticSkips = 0;
    std::uint64_t previewDigestSkips = 0;
    std::uint64_t previewNativeRetries = 0;
    std::uint64_t previewRecoveries = 0;
    std::uint64_t previewUploadCount = 0;
    std::uint64_t previewUploadBytes = 0;
    std::uint64_t previewUploadUs = 0;
    std::uint64_t previewDraws = 0;
    std::uint64_t previewFlushes = 0;
    std::uint64_t imageFlushes = 0;
    std::uint64_t previewKeyChanges = 0;
    std::uint64_t previewPoseChanges = 0;
    std::uint64_t previewSwitchBlankFrames = 0;
    std::uint64_t previewFirstFrameUs = 0;
    std::uint64_t previewFirstFrameMaxUs = 0;
    std::uint64_t previewFirstFrameSamples = 0;
    Counters minus(Counters const& before) const {
        Counters out;
        out.frames = frames - before.frames;
        out.sceneChanges = sceneChanges - before.sceneChanges;
        out.meshBuilds = meshBuilds - before.meshBuilds;
        out.meshCacheHits = meshCacheHits - before.meshCacheHits;
        out.atlasBuilds = atlasBuilds - before.atlasBuilds;
        out.atlasUploads = atlasUploads - before.atlasUploads;
        out.atlasCacheHits = atlasCacheHits - before.atlasCacheHits;
        out.imageUploads = imageUploads - before.imageUploads;
        out.imageCacheHits = imageCacheHits - before.imageCacheHits;
        out.imageDraws = imageDraws - before.imageDraws;
        out.textQuads = textQuads - before.textQuads;
        out.meshVertexCalls = meshVertexCalls - before.meshVertexCalls;
        out.meshColorCalls = meshColorCalls - before.meshColorCalls;
        out.paintScans = paintScans - before.paintScans;
        out.paintItemsScanned = paintItemsScanned - before.paintItemsScanned;
        out.cursorBuilds = cursorBuilds - before.cursorBuilds;
        out.previewSubmits = previewSubmits - before.previewSubmits;
        out.previewCompleted = previewCompleted - before.previewCompleted;
        out.previewCadenceSkips = previewCadenceSkips - before.previewCadenceSkips;
        out.previewStaticSkips = previewStaticSkips - before.previewStaticSkips;
        out.previewDigestSkips = previewDigestSkips - before.previewDigestSkips;
        out.previewNativeRetries = previewNativeRetries - before.previewNativeRetries;
        out.previewRecoveries = previewRecoveries - before.previewRecoveries;
        out.previewUploadCount = previewUploadCount - before.previewUploadCount;
        out.previewUploadBytes = previewUploadBytes - before.previewUploadBytes;
        out.previewUploadUs = previewUploadUs - before.previewUploadUs;
        out.previewDraws = previewDraws - before.previewDraws;
        out.previewFlushes = previewFlushes - before.previewFlushes;
        out.imageFlushes = imageFlushes - before.imageFlushes;
        out.previewKeyChanges = previewKeyChanges - before.previewKeyChanges;
        out.previewPoseChanges = previewPoseChanges - before.previewPoseChanges;
        out.previewSwitchBlankFrames = previewSwitchBlankFrames - before.previewSwitchBlankFrames;
        out.previewFirstFrameUs = previewFirstFrameUs - before.previewFirstFrameUs;
        out.previewFirstFrameMaxUs = previewFirstFrameMaxUs - before.previewFirstFrameMaxUs;
        out.previewFirstFrameSamples = previewFirstFrameSamples - before.previewFirstFrameSamples;
        return out;
    }
};

class FrameClock {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start_{};
    bool running_ = false;
    std::uint64_t lastUs_ = 0, windowSumUs_ = 0, windowMaxUs_ = 0, windowFrames_ = 0;
public:
    void begin() {
        start_ = Clock::now();
        running_ = true;
    }
    void end() {
        if (!running_) return;
        running_ = false;
        auto const us = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start_).count());
        lastUs_ = us;
        windowSumUs_ += us;
        if (us > windowMaxUs_) windowMaxUs_ = us;
        ++windowFrames_;
    }
    std::uint64_t lastUs() const { return lastUs_; }
    std::uint64_t windowFrames() const { return windowFrames_; }
    std::uint64_t windowAverageUs() const { return windowFrames_ ? windowSumUs_ / windowFrames_ : 0; }
    std::uint64_t windowMaxUs() const { return windowMaxUs_; }
    void resetWindow() { windowSumUs_ = windowMaxUs_ = windowFrames_ = 0; }
};

struct FrameTimerScope {
    FrameClock& clock;
    explicit FrameTimerScope(FrameClock& value) : clock(value) { clock.begin(); }
    ~FrameTimerScope() { clock.end(); }
    FrameTimerScope(FrameTimerScope const&) = delete;
    FrameTimerScope& operator=(FrameTimerScope const&) = delete;
};

class WriteThrottle {
    std::chrono::steady_clock::time_point next_{};
    bool primed_ = false;
public:
    bool due(std::chrono::steady_clock::time_point now) {
        if (primed_ && now < next_) return false;
        primed_ = true;
        next_ = now + std::chrono::seconds(1);
        return true;
    }
    void reset() { primed_ = false; }
};

struct PreviewWorkerStats {
    std::atomic<std::uint64_t> meshUs{0}, meshMaxUs{0}, meshLastUs{0}, meshSamples{0};
    std::atomic<std::uint64_t> offscreenUs{0}, offscreenMaxUs{0}, offscreenLastUs{0}, offscreenSamples{0};
    std::atomic<std::uint64_t> softwareUs{0}, softwareMaxUs{0}, softwareLastUs{0}, softwareSamples{0};
    std::atomic<std::uint64_t> busyUs{0}, busyMaxUs{0}, busyLastUs{0}, busySamples{0};
    std::atomic<std::uint64_t> jobs{0};
    void add(std::atomic<std::uint64_t>& sum, std::atomic<std::uint64_t>& max,
        std::atomic<std::uint64_t>& last, std::atomic<std::uint64_t>& samples, std::uint64_t us) {
        sum.fetch_add(us, std::memory_order_relaxed);
        last.store(us, std::memory_order_relaxed);
        samples.fetch_add(1, std::memory_order_relaxed);

        if (us > max.load(std::memory_order_relaxed)) max.store(us, std::memory_order_relaxed);
    }
    void mesh(std::uint64_t us) { add(meshUs, meshMaxUs, meshLastUs, meshSamples, us); }
    void offscreen(std::uint64_t us) { add(offscreenUs, offscreenMaxUs, offscreenLastUs, offscreenSamples, us); }
    void software(std::uint64_t us) { add(softwareUs, softwareMaxUs, softwareLastUs, softwareSamples, us); }
    void busy(std::uint64_t us) {
        add(busyUs, busyMaxUs, busyLastUs, busySamples, us);
        jobs.fetch_add(1, std::memory_order_relaxed);
    }
};

struct PreviewKey {
    ModelPreview const* renderer = nullptr;
    std::string clip;
    std::size_t textureIndex = 0;
    PreviewCamera camera;
    unsigned pixels = 0;
    bool native = false, live = false, library = false, animate = false;
    bool textureGroupMismatch = false;
    bool operator==(PreviewKey const&) const = default;
    bool sameIdentity(PreviewKey const& other) const {
        return renderer == other.renderer && clip == other.clip && textureIndex == other.textureIndex &&
            native == other.native && live == other.live && library == other.library && animate == other.animate;
    }
    bool sameView(PreviewKey const& other) const {
        return camera == other.camera && pixels == other.pixels &&
            textureGroupMismatch == other.textureGroupMismatch;
    }
};

struct PreviewSnapshot {
    std::uint64_t submits = 0, completed = 0, cadenceSkips = 0, staticSkips = 0, digestSkips = 0;
    std::uint64_t nativeRetries = 0, recoveries = 0;
    std::uint64_t uploadCount = 0, uploadBytes = 0, uploadUs = 0;
    std::uint64_t draws = 0, flushes = 0, imageFlushes = 0;
    std::uint64_t keyChanges = 0, poseChanges = 0, switchBlankFrames = 0;
    std::uint64_t firstFrameUs = 0, firstFrameMaxUs = 0, firstFrameSamples = 0;
    std::uint64_t meshUs = 0, meshMaxUs = 0, meshLastUs = 0, meshSamples = 0;
    std::uint64_t offscreenUs = 0, offscreenMaxUs = 0, offscreenLastUs = 0, offscreenSamples = 0;
    std::uint64_t softwareUs = 0, softwareMaxUs = 0, softwareLastUs = 0, softwareSamples = 0;
    std::uint64_t busyUs = 0, busyMaxUs = 0, busyLastUs = 0, busySamples = 0;
    std::string backend = "none";
    unsigned pixels = 0;
};

inline PreviewSnapshot previewSnapshot(Counters const& counters, PreviewWorkerStats const& worker,
    std::string backend, unsigned pixels) {
    PreviewSnapshot s;
    s.submits = counters.previewSubmits; s.completed = counters.previewCompleted;
    s.cadenceSkips = counters.previewCadenceSkips; s.staticSkips = counters.previewStaticSkips;
    s.digestSkips = counters.previewDigestSkips;
    s.nativeRetries = counters.previewNativeRetries; s.recoveries = counters.previewRecoveries;
    s.uploadCount = counters.previewUploadCount; s.uploadBytes = counters.previewUploadBytes;
    s.uploadUs = counters.previewUploadUs;
    s.draws = counters.previewDraws; s.flushes = counters.previewFlushes;
    s.imageFlushes = counters.imageFlushes;
    s.keyChanges = counters.previewKeyChanges; s.poseChanges = counters.previewPoseChanges;
    s.switchBlankFrames = counters.previewSwitchBlankFrames;
    s.firstFrameUs = counters.previewFirstFrameUs; s.firstFrameMaxUs = counters.previewFirstFrameMaxUs;
    s.firstFrameSamples = counters.previewFirstFrameSamples;
    s.meshUs = worker.meshUs.load(std::memory_order_relaxed);
    s.meshMaxUs = worker.meshMaxUs.load(std::memory_order_relaxed);
    s.meshLastUs = worker.meshLastUs.load(std::memory_order_relaxed);
    s.meshSamples = worker.meshSamples.load(std::memory_order_relaxed);
    s.offscreenUs = worker.offscreenUs.load(std::memory_order_relaxed);
    s.offscreenMaxUs = worker.offscreenMaxUs.load(std::memory_order_relaxed);
    s.offscreenLastUs = worker.offscreenLastUs.load(std::memory_order_relaxed);
    s.offscreenSamples = worker.offscreenSamples.load(std::memory_order_relaxed);
    s.softwareUs = worker.softwareUs.load(std::memory_order_relaxed);
    s.softwareMaxUs = worker.softwareMaxUs.load(std::memory_order_relaxed);
    s.softwareLastUs = worker.softwareLastUs.load(std::memory_order_relaxed);
    s.softwareSamples = worker.softwareSamples.load(std::memory_order_relaxed);
    s.busyUs = worker.busyUs.load(std::memory_order_relaxed);
    s.busyMaxUs = worker.busyMaxUs.load(std::memory_order_relaxed);
    s.busyLastUs = worker.busyLastUs.load(std::memory_order_relaxed);
    s.busySamples = worker.busySamples.load(std::memory_order_relaxed);
    s.backend = std::move(backend);
    s.pixels = pixels;
    return s;
}

inline PreviewSnapshot previewWindow(PreviewSnapshot const& now, PreviewSnapshot const& before) {
    PreviewSnapshot w;
    auto diff = [](std::uint64_t a, std::uint64_t b) { return a - b; };
    w.submits = diff(now.submits, before.submits);
    w.completed = diff(now.completed, before.completed);
    w.cadenceSkips = diff(now.cadenceSkips, before.cadenceSkips);
    w.staticSkips = diff(now.staticSkips, before.staticSkips);
    w.digestSkips = diff(now.digestSkips, before.digestSkips);
    w.nativeRetries = diff(now.nativeRetries, before.nativeRetries);
    w.recoveries = diff(now.recoveries, before.recoveries);
    w.uploadCount = diff(now.uploadCount, before.uploadCount);
    w.uploadBytes = diff(now.uploadBytes, before.uploadBytes);
    w.uploadUs = diff(now.uploadUs, before.uploadUs);
    w.draws = diff(now.draws, before.draws);
    w.flushes = diff(now.flushes, before.flushes);
    w.imageFlushes = diff(now.imageFlushes, before.imageFlushes);
    w.keyChanges = diff(now.keyChanges, before.keyChanges);
    w.poseChanges = diff(now.poseChanges, before.poseChanges);
    w.switchBlankFrames = diff(now.switchBlankFrames, before.switchBlankFrames);
    w.firstFrameSamples = diff(now.firstFrameSamples, before.firstFrameSamples);
    w.firstFrameUs = diff(now.firstFrameUs, before.firstFrameUs);
    w.meshUs = diff(now.meshUs, before.meshUs);
    w.meshSamples = diff(now.meshSamples, before.meshSamples);
    w.offscreenUs = diff(now.offscreenUs, before.offscreenUs);
    w.offscreenSamples = diff(now.offscreenSamples, before.offscreenSamples);
    w.softwareUs = diff(now.softwareUs, before.softwareUs);
    w.softwareSamples = diff(now.softwareSamples, before.softwareSamples);
    w.busyUs = diff(now.busyUs, before.busyUs);
    w.busySamples = diff(now.busySamples, before.busySamples);
    w.backend = now.backend;
    w.pixels = now.pixels;
    return w;
}

inline Json timingJson(std::uint64_t sum, std::uint64_t max, std::uint64_t last, std::uint64_t samples) {
    return Json{{"last", last}, {"avg", samples ? sum / samples : 0}, {"max", max}, {"samples", samples}};
}

inline Json previewJson(PreviewSnapshot const& s) {
    return Json{
        {"preview_submits", s.submits}, {"preview_completed", s.completed},
        {"preview_cadence_skips", s.cadenceSkips}, {"preview_static_skips", s.staticSkips},
        {"preview_digest_skips", s.digestSkips},
        {"preview_native_retries", s.nativeRetries}, {"preview_recoveries", s.recoveries},
        {"preview_upload_count", s.uploadCount}, {"preview_upload_bytes", s.uploadBytes},
        {"preview_upload_us", s.uploadUs},
        {"preview_draws", s.draws}, {"preview_flushes", s.flushes},
        {"image_flushes", s.imageFlushes},
        {"preview_mesh_us", timingJson(s.meshUs, s.meshMaxUs, s.meshLastUs, s.meshSamples)},
        {"preview_offscreen_us", timingJson(s.offscreenUs, s.offscreenMaxUs, s.offscreenLastUs, s.offscreenSamples)},
        {"preview_software_us", timingJson(s.softwareUs, s.softwareMaxUs, s.softwareLastUs, s.softwareSamples)},
        {"preview_worker_busy_us", timingJson(s.busyUs, s.busyMaxUs, s.busyLastUs, s.busySamples)},
        {"preview_backend", s.backend}, {"preview_pixels", s.pixels},
        {"preview_key_changes", s.keyChanges}, {"preview_pose_changes", s.poseChanges},
        {"preview_switch_blank_frames", s.switchBlankFrames},
        {"preview_first_frame_ms", s.firstFrameSamples ? static_cast<double>(s.firstFrameUs / s.firstFrameSamples) / 1000.0 : 0.0},
        {"preview_first_frame_max_ms", static_cast<double>(s.firstFrameMaxUs) / 1000.0},
    };
}

inline Json previewWindowJson(PreviewSnapshot const& s) {
    return Json{
        {"preview_submits", s.submits}, {"preview_completed", s.completed},
        {"preview_cadence_skips", s.cadenceSkips}, {"preview_static_skips", s.staticSkips},
        {"preview_digest_skips", s.digestSkips},
        {"preview_native_retries", s.nativeRetries}, {"preview_recoveries", s.recoveries},
        {"preview_upload_count", s.uploadCount}, {"preview_upload_bytes", s.uploadBytes},
        {"preview_upload_us", s.uploadUs},
        {"preview_draws", s.draws}, {"preview_flushes", s.flushes},
        {"image_flushes", s.imageFlushes},
        {"preview_mesh_us", s.meshUs}, {"preview_mesh_samples", s.meshSamples},
        {"preview_offscreen_us", s.offscreenUs}, {"preview_offscreen_samples", s.offscreenSamples},
        {"preview_software_us", s.softwareUs}, {"preview_software_samples", s.softwareSamples},
        {"preview_worker_busy_us", s.busyUs}, {"preview_worker_busy_samples", s.busySamples},
        {"preview_key_changes", s.keyChanges}, {"preview_pose_changes", s.poseChanges},
        {"preview_switch_blank_frames", s.switchBlankFrames},
    };
}

}
