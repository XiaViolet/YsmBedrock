#pragma once

#include "UiCardAnimator.h"
#include "ModelPack.h"
#include "ModelPreview.h"
#include "PreviewDepthRenderer.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <fstream>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ysm {
namespace cardart {

inline constexpr unsigned width = 104;
inline constexpr unsigned height = 180;
inline constexpr unsigned contentHeight = 140;
inline constexpr std::size_t bytes = static_cast<std::size_t>(width) * height * 4;

inline constexpr std::size_t maxEntries = 64;
inline constexpr std::size_t byteBudget = 24u << 20;

inline constexpr std::size_t loadSlots = 3;

inline std::filesystem::path pathOf(std::string const& text) {
    auto const* data = reinterpret_cast<char8_t const*>(text.data());
    return std::filesystem::path(std::u8string(data, text.size()));
}

// Full-resolution decoration is kept by the large preview. The ten visible thumbnails must fit the card cache.
inline std::shared_ptr<TextureImage const> decoration(std::shared_ptr<TextureImage const> source) {
    if (!source || !source->width || !source->height ||
        source->rgba.size() != std::size_t(source->width) * source->height * 4) return {};
    auto sw = source->width, sh = source->height;
    double scale = std::min({1., double(2 * width) / sw, double(2 * height) / sh});
    auto w = std::max(1u, unsigned(std::lround(sw * scale)));
    auto h = std::max(1u, unsigned(std::lround(sh * scale)));
    if (w == sw && h == sh && source->encoded.empty()) return source;
    TextureImage item{source->path, w, h, {}, {}, "RGBA"};
    if (w == sw && h == sh) {
        item.rgba = source->rgba;
        return std::make_shared<TextureImage const>(std::move(item));
    }
    item.rgba.resize(std::size_t(w) * h * 4);
    // Integrate each texel's covered area in premultiplied alpha so transparent borders cannot tint fine lettering.
    for (unsigned y = 0; y < h; ++y) {
        auto top = y * sh, bottom = top + sh;
        for (unsigned x = 0; x < w; ++x) {
            auto left = x * sw, right = left + sw;
            std::uint64_t alpha = 0, rgb[3]{};
            for (auto sy = top / h; sy * h < bottom; ++sy) {
                auto dy = std::min(bottom, (sy + 1) * h) - std::max(top, sy * h);
                for (auto sx = left / w; sx * w < right; ++sx) {
                    auto dx = std::min(right, (sx + 1) * w) - std::max(left, sx * w);
                    auto pixel = &source->rgba[(std::size_t(sy) * sw + sx) * 4];
                    auto weight = std::uint64_t(dx) * dy * pixel[3];
                    alpha += weight;
                    for (int c = 0; c < 3; ++c) rgb[c] += weight * pixel[c];
                }
            }
            auto pixel = &item.rgba[(std::size_t(y) * w + x) * 4];
            auto area = std::uint64_t(sw) * sh;
            pixel[3] = static_cast<unsigned char>((alpha + area / 2) / area);
            if (alpha) for (int c = 0; c < 3; ++c) pixel[c] = static_cast<unsigned char>((rgb[c] + alpha / 2) / alpha);
        }
    }
    return std::make_shared<TextureImage const>(std::move(item));
}

inline std::shared_ptr<TextureImage const> render(ModelPack const& pack, PreviewDepthRenderer& renderer,
                                                 std::string* note = nullptr) {
    try {
        if (!pack.textures.empty() && pack.mainGeometry.contains("minecraft:geometry")) {
            ModelPreview preview(pack);
            auto frame = render(preview, renderer, pack.selectedTexture, 0., false, {}, pack.librarySource);
            if (frame) return frame;
        }
        if (note) *note = "package has no renderable model";
    } catch (std::exception const& error) {
        if (note) *note = error.what();
    }
    return {};
}
}

struct PackText { std::string name, description; };
struct PackInfo {
    std::shared_ptr<TextureImage const> cover;
    PackText base;
    std::shared_ptr<Json const> languages;
    PackText localized(std::string const& locale) const {
        if (!languages) return base;
        auto lang = languages->find(modelLocale(locale));
        if (lang == languages->end()) lang = languages->find("en_us");
        if (lang == languages->end() || !lang->is_object()) return base;
        auto text = [&](char const* key, std::string const& fallback) {
            auto it = lang->find(key);
            return it != lang->end() && it->is_string() ? it->get<std::string>() : fallback;
        };
        return {text("name", base.name), text("description", base.description)};
    }
    std::uint64_t lastUse = 0;
};

inline constexpr std::uint64_t cardCacheVersion = 5;
inline std::uint64_t cardCacheKey(std::string const& source, std::uint64_t mtime, std::uint64_t size) {
    std::uint64_t hash = 1469598103934665603ull;
    hash ^= cardCacheVersion; hash *= 1099511628211ull;
    for (unsigned char c : source) { hash ^= c; hash *= 1099511628211ull; }
    hash ^= mtime; hash *= 1099511628211ull;
    hash ^= size;  hash *= 1099511628211ull;
    return hash;
}

struct CachedCard {
    std::shared_ptr<TextureImage const> image, cover, foreground;
};

inline bool readCachedTexture(std::ifstream& stream, std::shared_ptr<TextureImage const>& out,
                              std::string source = {}) {
    std::uint32_t width = 0, height = 0;
    stream.read(reinterpret_cast<char*>(&width), 4);
    stream.read(reinterpret_cast<char*>(&height), 4);
    if (!stream || width == 0 || height == 0 || width > 4096 || height > 4096) return false;
    auto expected = static_cast<std::uint64_t>(width) * height * 4;
    std::vector<unsigned char> bytes(static_cast<std::size_t>(expected));
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) return false;
    out = std::make_shared<TextureImage const>(TextureImage{
        std::move(source), width, height, {}, std::move(bytes), "RGBA"});
    return true;
}

inline CachedCard readCardCache(std::filesystem::path const& file, std::string const& source) {
    CachedCard result;
    std::error_code code;
    auto size = std::filesystem::file_size(file, code);
    if (code || size < 12) return result;
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return result;
    if (!readCachedTexture(stream, result.image, source) || result.image->width != cardart::width ||
        result.image->height != cardart::height) return {};

    auto const flags = stream.get();
    if (flags < 0 || flags > 3) return {};
    if ((flags & 1) && !readCachedTexture(stream, result.cover)) return {};
    if ((flags & 2) && !readCachedTexture(stream, result.foreground)) return {};
    return result;
}

inline void writeCachedTexture(std::ofstream& stream, TextureImage const* image) {
    if (!image) return;
    stream.write(reinterpret_cast<char const*>(&image->width), 4);
    stream.write(reinterpret_cast<char const*>(&image->height), 4);
    stream.write(reinterpret_cast<char const*>(image->rgba.data()), static_cast<std::streamsize>(image->rgba.size()));
}

inline void writeCardCache(std::filesystem::path const& file, TextureImage const& image,
                           TextureImage const* cover, TextureImage const* foreground) {
    std::error_code code;
    std::filesystem::create_directories(file.parent_path(), code);
    auto temporary = file;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) return;
        writeCachedTexture(stream, &image);
        stream.put(static_cast<char>((cover ? 1 : 0) | (foreground ? 2 : 0)));
        writeCachedTexture(stream, cover);
        writeCachedTexture(stream, foreground);
        if (!stream) return;
    }
    std::filesystem::rename(temporary, file, code);
}

class UiCatalogWorker {
public:
    struct Failure {
        std::string source, error;
        bool loadFailed = false;
    };
    struct Stats {
        std::size_t entries = 0, bytes = 0, pending = 0;
        std::uint64_t rendered = 0;
    };
    static UiCatalogWorker& instance() {
        static UiCatalogWorker worker;
        return worker;
    }
    UiCatalogWorker(UiCatalogWorker const&) = delete;
    UiCatalogWorker& operator=(UiCatalogWorker const&) = delete;
    ~UiCatalogWorker() {
        {
            std::scoped_lock lock(mutex);
            stopping = true;
            queue.clear();
        }
        wake.notify_all();
        if (thread.joinable()) thread.join();
    }

    void configure(std::filesystem::path root, std::filesystem::path cache = {}) {
        auto normalized = root.lexically_normal();
        std::scoped_lock lock(mutex);
        if (normalized == library && cache == cacheRoot) return;
        cacheRoot = std::move(cache);
        library = std::move(normalized);
        entries.clear();
        packInfos.clear();
        packMetadataCache.clear();
        metadataQueue.clear();
        folders.clear();
        queue.clear();
        requested.clear();
        loading.clear();
        usedBytes = 0;
        ++epoch;
        ++generation;
    }

    void prewarm(std::vector<std::string> const& sources) {
        bool spawn = false;
        {
            std::scoped_lock lock(mutex);
            if (library.empty()) return;
            for (auto const& source : sources) enqueue(source, false);
            spawn = !queue.empty() && !started;
            started = started || spawn;
        }
        if (spawn) thread = std::thread([this] { run(); });
        wake.notify_all();
    }

    void request(std::vector<std::string> const& sources) {

        configureOfflineIfRequested();
        if (offlineSync) { renderOffline(sources); return; }
        bool spawn = false;
        {
            std::scoped_lock lock(mutex);
            if (library.empty()) {
                requested = sources;
                return;
            }
            bool const pageChanged = sources != requested;
            requested = sources;
            for (auto const& source : sources) enqueue(source, true);
            if (pageChanged) {

                std::stable_partition(queue.begin(), queue.end(), [&](auto const& source) {
                    return std::find(requested.begin(), requested.end(), source) != requested.end();
                });
            }
            spawn = !queue.empty() && !started;
            started = started || spawn;
        }
        if (spawn) thread = std::thread([this] { run(); });
        wake.notify_all();
    }

    std::shared_ptr<TextureImage const> art(std::string const& source) {
        std::scoped_lock lock(mutex);
        auto found = entries.find(source);
        if (found == entries.end() || !found->second.image) return {};
        found->second.lastUse = ++clock;
        return found->second.image;
    }

    std::shared_ptr<TextureImage const> cover(std::string const& source) {
        return decoration(source, true);
    }

    std::shared_ptr<TextureImage const> foreground(std::string const& source) {
        return decoration(source, false);
    }

    void animate(std::vector<UiCardAnimator::Card> const& cards, int quality, int fps = 60) {
        std::vector<UiCardAnimator::Card> ready;
        std::filesystem::path root;
        {
            std::scoped_lock lock(mutex);
            // A live menu has an attached model library. Standalone layout replays use deterministic first frames.
            if (offlineSync || library.empty()) return;
            root = library;
            for (auto const& card : cards) {
                auto entry = entries.find(card.source);
                if (card.tiles || !card.roomFile.empty()) ready.push_back(card);
                else if (entry != entries.end() && entry->second.image) {
                    ready.push_back(card);
                    auto const& stamp = entry->second.stamp;
                    ready.back().stamp = static_cast<std::uint64_t>(stamp.modified.time_since_epoch().count()) ^ stamp.size;
                }
            }
        }
        UiCardAnimator::instance().show(ready, quality, root, fps);
    }

    std::string loadError(std::string const& source) {
        std::scoped_lock lock(mutex);
        auto found = entries.find(source);
        return found != entries.end() && found->second.loadFailed ? found->second.error : std::string{};
    }

    PackInfo packMetadata(std::string const& path) {
        configureOfflineIfRequested();
        std::scoped_lock lock(mutex);
        if (library.empty()) return {};
        auto [it, inserted] = packMetadataCache.try_emplace(path);
        if (inserted) {
            if (offlineSync) it->second = readPackMetadata(library / cardart::pathOf(path) / "ysm-pack.json");
            else {
                metadataQueue.push_back(path);
                if (!started) { started = true; thread = std::thread([this] { run(); }); }
                wake.notify_one();
            }
        }
        return it->second;
    }

    PackInfo packInfo(std::string const& path) {
        configureOfflineIfRequested();
        std::unique_lock lock(mutex);
        if (auto found = packInfos.find(path); found != packInfos.end()) {
            found->second.lastUse = ++clock;
            return found->second;
        }
        if (library.empty()) return {};
        if (packInfos.size() >= cardart::maxEntries) {
            auto oldest = std::min_element(packInfos.begin(), packInfos.end(), [](auto const& a, auto const& b) {
                return a.second.lastUse < b.second.lastUse;
            });
            std::erase(folders, oldest->first);
            packInfos.erase(oldest);
        }
        auto& entry = packInfos[path];
        if (offlineSync) entry = readFolder(library / cardart::pathOf(path));
        else {
            folders.push_back(path);
            if (!started) { started = true; thread = std::thread([this] { run(); }); }
            wake.notify_one();
        }
        entry.lastUse = ++clock;
        return entry;
    }

    std::uint64_t version() {
        std::scoped_lock lock(mutex);
        return generation;
    }

    std::vector<Failure> takeFailures() {
        std::scoped_lock lock(mutex);
        return std::exchange(failures, {});
    }
    Stats stats() {
        std::scoped_lock lock(mutex);
        return {entries.size(), usedBytes, queue.size(), rendered};
    }

private:
    struct Stamp {
        std::filesystem::file_time_type modified{};
        std::uintmax_t size = 0;
        bool operator==(Stamp const&) const = default;
    };
    struct Entry {
        Stamp stamp{};
        std::shared_ptr<TextureImage const> image;
        std::shared_ptr<TextureImage const> cover;
        std::shared_ptr<TextureImage const> foreground;
        std::string error;
        bool loadFailed = false;
        std::size_t bytes = 0;
        std::uint64_t lastUse = 0;
    };

    struct Loaded {
        std::string source;
        Stamp stamp{};
        std::shared_ptr<ModelPack> pack;
        std::shared_ptr<TextureImage const> cached;
        std::shared_ptr<TextureImage const> cover, foreground;
        std::string error;
        bool loadFailed = false;
        std::uint64_t epoch = 0;
    };
    UiCatalogWorker() = default;
    static std::size_t decorationBytes(std::shared_ptr<TextureImage const> const& image) {
        return image ? image->rgba.size() : 0;
    }
    static std::optional<Stamp> stampOf(std::filesystem::path const& path) {
        std::error_code error;
        auto modified = std::filesystem::last_write_time(path, error);
        if (error) return {};
        auto size = std::filesystem::file_size(path, error);
        if (error) return {};
        return Stamp{modified, size};
    }

    static std::shared_ptr<TextureImage const> loadDecorationFile(std::filesystem::path const& file) {
        std::error_code code;
        auto size = std::filesystem::file_size(file, code);
        if (code || size == 0 || size > (4u << 20)) return {};
        std::ifstream stream(file, std::ios::binary);
        if (!stream) return {};
        std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
        stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!stream) return {};
        try {
            auto name = file.filename().u8string();
            return std::make_shared<TextureImage const>(decodeTexture(
                std::string(reinterpret_cast<char const*>(name.data()), name.size()), std::move(bytes), 16u << 20));
        } catch (std::exception const&) {
            return {};
        }
    }

    static PackInfo readFolder(std::filesystem::path const& root) {
        auto info = readPackMetadata(root / "ysm-pack.json");
        info.cover = cardart::decoration(loadDecorationFile(root / "ysm-pack.png"));
        return info;
    }
    static PackInfo readPackMetadata(std::filesystem::path const& file) {
        PackInfo info;
        std::error_code code;
        auto size = std::filesystem::file_size(file, code);
        if (code || size == 0 || size > (1u << 20)) return info;
        std::ifstream stream(file, std::ios::binary);
        if (!stream) return info;
        std::string text(static_cast<std::size_t>(size), '\0');
        stream.read(text.data(), static_cast<std::streamsize>(text.size()));
        if (!stream) return info;
        try {
            auto document = Json::parse(text);
            info.base.name = document.value("name", std::string{});
            info.base.description = document.value("description", std::string{});
            if (auto lang = document.find("lang"); lang != document.end() && lang->is_object())
                info.languages = std::make_shared<Json const>(std::move(*lang));
        } catch (std::exception const&) {
        }
        return info;
    }
    std::shared_ptr<TextureImage const> decoration(std::string const& source, bool background) {
        std::scoped_lock lock(mutex);
        auto found = entries.find(source);
        if (found == entries.end()) return {};
        found->second.lastUse = ++clock;
        return background ? found->second.cover : found->second.foreground;
    }
    void enqueue(std::string const& source, bool touch) {
        if (source.empty() || source.starts_with("server:") || source == active) return;
        if (std::find(loading.begin(), loading.end(), source) != loading.end()) return;
        if (std::find(queue.begin(), queue.end(), source) != queue.end()) return;
        auto found = entries.find(source);
        if (found != entries.end()) {
            if (touch) { found->second.lastUse = ++clock; return; }
            auto stamp = stampOf(library / cardart::pathOf(source));
            if (!stamp || found->second.stamp == *stamp) {
                return;
            }
        }
        queue.push_back(source);
    }
    void run();
    void trim();

    void configureOfflineIfRequested() {
        if (offlineChecked) return;
        offlineChecked = true;
        char* raw = nullptr;
        std::size_t length = 0;
        if (_dupenv_s(&raw, &length, "YSM_CARDART_OFFLINE_ROOT") != 0 || !raw || !length) {
            std::free(raw);
            return;
        }
        std::string root(raw);
        std::free(raw);
        std::error_code code;
        auto path = std::filesystem::path(std::u8string(reinterpret_cast<char8_t const*>(root.data()), root.size()));
        if (!std::filesystem::is_directory(path, code)) return;
        std::scoped_lock lock(mutex);
        library = path.lexically_normal();
        cacheRoot.clear();
        entries.clear();
        packInfos.clear();
        packMetadataCache.clear();
        metadataQueue.clear();
        folders.clear();
        queue.clear();
        requested.clear();
        loading.clear();
        usedBytes = 0;
        ++epoch;
        ++generation;
        offlineSync = true;
    }

    void renderOffline(std::vector<std::string> const& sources) {
        if (!offlineRenderer) offlineRenderer = std::make_unique<PreviewDepthRenderer>();
        for (auto const& source : sources) {
            {
                std::scoped_lock lock(mutex);
                if (entries.contains(source)) continue;
            }
            auto path = library / cardart::pathOf(source);
            std::shared_ptr<TextureImage const> image, cover, foreground;
            std::string error;
            bool loadFailed = false;
            try {
                auto pack = ModelPack::loadCatalogCard(path, true);
                pack.librarySource = source;
                cover = pack.previewBackground;
                foreground = pack.previewForeground;
                std::string note;
                image = cardart::render(pack, *offlineRenderer, &note);
                if (!note.empty()) error = std::move(note);
                if (!image) loadFailed = true;
            } catch (std::exception const& failure) {
                loadFailed = true;
                error = failure.what();
            }
            std::scoped_lock lock(mutex);
            auto& entry = entries[source];
            usedBytes -= entry.bytes;
            entry.stamp = stampOf(path).value_or(Stamp{});
            entry.bytes = (image ? cardart::bytes : 0) + decorationBytes(cover) + decorationBytes(foreground);
            entry.image = std::move(image);
            entry.cover = std::move(cover);
            entry.foreground = std::move(foreground);
            entry.error = error;
            entry.loadFailed = loadFailed;
            entry.lastUse = ++clock;
            usedBytes += entry.bytes;
            ++generation;
            ++rendered;
            if (!entry.error.empty() && failures.size() < 64) failures.push_back({source, entry.error, loadFailed});
        }
    }

    std::mutex mutex;
    std::condition_variable wake;
    std::thread thread;
    std::filesystem::path library, cacheRoot;
    std::vector<std::string> requested;
    std::deque<std::string> queue, folders;
    std::vector<std::string> loading;
    std::map<std::string, Entry> entries;

    std::map<std::string, PackInfo> packInfos, packMetadataCache;
    std::deque<std::string> metadataQueue;
    std::vector<Failure> failures;
    std::string active;
    std::size_t usedBytes = 0;
    std::uint64_t clock = 0, rendered = 0, epoch = 0, generation = 0;
    bool started = false, stopping = false;

    bool offlineChecked = false, offlineSync = false;
    std::unique_ptr<PreviewDepthRenderer> offlineRenderer;
};

inline void UiCatalogWorker::run() {

    std::unique_ptr<PreviewDepthRenderer> renderer;

    std::deque<std::future<Loaded>> inflight;
    for (;;) {
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [this, &inflight] { return stopping || !metadataQueue.empty() || !folders.empty() || !queue.empty() || !inflight.empty(); });
            if (stopping) return;
            if (!metadataQueue.empty()) {
                auto path = std::move(metadataQueue.front());
                metadataQueue.pop_front();
                auto file = library / cardart::pathOf(path) / "ysm-pack.json";
                auto current = epoch;
                lock.unlock();
                auto info = readPackMetadata(file);
                lock.lock();
                if (current == epoch) { packMetadataCache[path] = std::move(info); ++generation; }
                continue;
            }
            if (!folders.empty()) {
                auto key = std::move(folders.front()); folders.pop_front();
                auto root = library / cardart::pathOf(key);
                auto current = epoch;
                lock.unlock();
                auto info = readFolder(root);
                lock.lock();
                if (current == epoch && packInfos.contains(key)) {
                    info.lastUse = packInfos.at(key).lastUse;
                    packInfos[key] = std::move(info);
                    ++generation;
                }
                continue;
            }
            while (inflight.size() < cardart::loadSlots && !queue.empty()) {
                auto source = std::move(queue.front());
                queue.pop_front();
                auto path = library / cardart::pathOf(source);
                auto runEpoch = epoch;
                auto cacheDir = cacheRoot;
                loading.push_back(source);
                try {
                    inflight.push_back(std::async(std::launch::async,
                        [source, path = std::move(path), runEpoch, cacheDir]() -> Loaded {
                            Loaded result;
                            result.source = source;
                            result.epoch = runEpoch;
                            auto stamp = stampOf(path);
                            result.stamp = stamp.value_or(Stamp{});
                            if (stamp && !cacheDir.empty()) {
                                auto ticks = static_cast<std::uint64_t>(stamp->modified.time_since_epoch().count());
                                auto key = cardCacheKey(source, ticks, stamp->size);
                                auto file = cacheDir / (std::to_string(key) + ".cg");
                                if (auto cached = readCardCache(file, source); cached.image) {
                                    result.cached = std::move(cached.image);
                                    result.cover = std::move(cached.cover);
                                    result.foreground = std::move(cached.foreground);
                                    return result;
                                }
                            }
                            try {
                                result.pack = std::make_shared<ModelPack>(ModelPack::loadCatalogCard(path, true));
                            } catch (std::exception const& failure) {
                                result.loadFailed = true;
                                result.error = failure.what();
                            }
                            return result;
                        }));
                } catch (std::exception const& failure) {

                    loading.pop_back();
                    queue.push_front(std::move(source));
                    failures.push_back({queue.front(), failure.what(), false});
                    break;
                }
            }
        }

        if (inflight.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        auto future = std::move(inflight.front());
        inflight.pop_front();
        auto loaded = future.get();
        std::shared_ptr<TextureImage const> image, cover = std::move(loaded.cover);
        std::shared_ptr<TextureImage const> foreground = std::move(loaded.foreground);
        std::string error = std::move(loaded.error);
        bool const loadFailed = loaded.loadFailed;
        std::filesystem::path outputCache;
        {
            std::scoped_lock lock(mutex);

            if (stopping || loaded.epoch != epoch) continue;
            auto found = std::find(loading.begin(), loading.end(), loaded.source);
            if (found != loading.end()) loading.erase(found);
            active = loaded.source;
            outputCache = cacheRoot;
        }
        if (loaded.cached) {
            image = loaded.cached;
        } else if (loaded.pack) {
            try {
                loaded.pack->librarySource = loaded.source;

                cover = cardart::decoration(loaded.pack->previewBackground);
                foreground = cardart::decoration(loaded.pack->previewForeground);
                std::string note;
                if (!renderer) renderer = std::make_unique<PreviewDepthRenderer>();
                image = cardart::render(*loaded.pack, *renderer, &note);
                if (image) {
                    if (!outputCache.empty()) {
                        auto ticks = static_cast<std::uint64_t>(loaded.stamp.modified.time_since_epoch().count());
                        auto key = cardCacheKey(loaded.source, ticks, loaded.stamp.size);
                        writeCardCache(outputCache / (std::to_string(key) + ".cg"), *image, cover.get(),
                                       foreground.get());
                    }
                }
                if (!note.empty()) error = std::move(note);
            } catch (std::exception const& failure) {
                error = failure.what();
            }
            loaded.pack.reset();
        }
        std::scoped_lock lock(mutex);
        active.clear();
        if (stopping || epoch != loaded.epoch) continue;
        auto& entry = entries[loaded.source];
        usedBytes -= entry.bytes;
        entry.stamp = loaded.stamp;
        entry.bytes = (image ? cardart::bytes : 0) + decorationBytes(cover) + decorationBytes(foreground);
        entry.image = std::move(image);
        entry.cover = std::move(cover);
        entry.foreground = std::move(foreground);
        entry.error = error;
        entry.loadFailed = loadFailed;
        entry.lastUse = ++clock;
        usedBytes += entry.bytes;
        if (!entry.error.empty() && failures.size() < 64)
            failures.push_back({loaded.source, entry.error, loadFailed});
        if (std::find(requested.begin(), requested.end(), loaded.source) != requested.end()) ++generation;
        ++rendered;
        trim();
    }
}

inline void UiCatalogWorker::trim() {

    while (entries.size() > cardart::maxEntries || usedBytes > cardart::byteBudget) {
        auto victim = entries.end();
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (it->first == active) continue;
            if (std::find(requested.begin(), requested.end(), it->first) != requested.end()) continue;
            if (victim == entries.end() || it->second.lastUse < victim->second.lastUse) victim = it;
        }
        if (victim == entries.end()) return;
        usedBytes -= victim->second.bytes;
        entries.erase(victim);
    }
}

inline UiCatalogWorker& uiCatalogWorker() { return UiCatalogWorker::instance(); }
}
