#include "ModelPack.h"
#include <atomic>
#include <future>
#include "ModelResourceLimits.h"
#include "DefaultAnimations.h"
#include "ContentHash.h"
#include "TextureGroupRules.h"
#include "Molang.h"
#include "LegacyBundle.h"
#include "JavaVanillaInputs.h"
#include "ModelWarningSink.h"
#include <algorithm>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <cmath>
#include <cctype>
#include <charconv>
#include <functional>
#include <future>
#include <thread>
#include <optional>
#include <sstream>
#include <system_error>
#include <miniz.h>
#include <nlohmann/detail/output/serializer.hpp>

namespace ysm {
namespace loadprofile {
namespace {

struct ProfileState {
    std::mutex mutex;
    std::map<std::string, double> phases;
    std::map<std::string, std::string> texts;
    Json history = Json::array();
    std::filesystem::path directory;
    std::filesystem::path output;
    bool enabled = false;
    bool applyOpen = false;
    bool applyWritten = false;
    std::chrono::steady_clock::time_point applyStarted{};
    std::chrono::steady_clock::time_point worldEntryAt{};
};
ProfileState& state() {
    static ProfileState instance;
    return instance;
}
std::string flatKey(std::string_view section, std::string_view key) {
    std::string result(section);
    result.push_back('.');
    result.append(key);
    return result;
}
Json nestedLocked(ProfileState& data) {
    Json report = Json::object();
    report["generated_unix_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    auto insert = [&report](std::string const& key, Json value) {
        auto dot = key.find('.');
        if (dot == std::string::npos) return;
        report[key.substr(0, dot)][key.substr(dot + 1)] = std::move(value);
    };
    for (auto const& [key, value] : data.phases) insert(key, value);
    for (auto const& [key, value] : data.texts) insert(key, value);
    report["history"] = data.history;
    return report;
}
void writeLocked(ProfileState& data) {
    if (!data.enabled || data.output.empty() || data.applyWritten) return;
    data.applyWritten = true;
    std::ofstream stream(data.output, std::ios::binary | std::ios::trunc);
    if (stream) stream << nestedLocked(data).dump(2);
}
void closeApplyLocked(ProfileState& data, double firstFrameMs) {
    if (!data.applyOpen) return;
    data.applyOpen = false;
    auto now = std::chrono::steady_clock::now();
    if (firstFrameMs >= 0) data.phases["world_entry.first_frame_ms"] = firstFrameMs;
    if (data.worldEntryAt.time_since_epoch().count() != 0)
        data.phases["world_entry.entry_to_first_frame_ms"] =
            std::chrono::duration<double, std::milli>(now - data.worldEntryAt).count();
    data.worldEntryAt = {};

    if (auto total = data.phases.find("apply.total_ms"); total != data.phases.end())
        data.phases["world_entry.apply_ms"] = total->second;

    Json sample = Json::object();
    sample["at_unix_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    auto append = [&sample](std::string const& key, Json value) {
        if (!key.starts_with("world_entry.") && !key.starts_with("apply.")) return;
        auto dot = key.find('.');
        sample[key.substr(0, dot)][key.substr(dot + 1)] = std::move(value);
    };
    for (auto const& [key, value] : data.phases) append(key, value);
    for (auto const& [key, value] : data.texts) append(key, value);
    data.history.push_back(std::move(sample));
    while (data.history.size() > 8) data.history.erase(data.history.begin());
    writeLocked(data);
}
void eraseSection(ProfileState& data, std::string_view prefix) {
    std::erase_if(data.phases, [prefix](auto const& entry) { return entry.first.starts_with(prefix); });
    std::erase_if(data.texts, [prefix](auto const& entry) { return entry.first.starts_with(prefix); });
}
}
Scope::Scope(std::string_view section, std::string_view key)
    : section_(section), key_(key), started_(std::chrono::steady_clock::now()) {}
Scope::~Scope() {
    auto milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started_).count();
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    data.phases[flatKey(section_, key_)] += milliseconds;
}
void configure(std::filesystem::path const& diagnosticsDir, bool enabled) {
    auto& data = state();
    std::scoped_lock lock(data.mutex);

    if (data.enabled == enabled && data.directory == diagnosticsDir) return;
    data.enabled = enabled;
    data.directory = diagnosticsDir;
    data.output = enabled ? diagnosticsDir / "model-load.json" : std::filesystem::path{};
}
bool enabled() {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    return data.enabled;
}
void setValue(std::string_view section, std::string_view key, double value) {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    data.phases[flatKey(section, key)] = value;
}
void setText(std::string_view section, std::string_view key, std::string value) {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    data.texts[flatKey(section, key)] = std::move(value);
}
void markWorldEntry() {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    eraseSection(data, "world_entry.");
    data.worldEntryAt = std::chrono::steady_clock::now();
}
void beginApplyCycle() {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    eraseSection(data, "apply.");
    data.applyOpen = true;
    data.applyWritten = false;
    data.applyStarted = std::chrono::steady_clock::now();
}
void finishApplyCycle() {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    if (!data.applyOpen) return;
    closeApplyLocked(data, std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - data.applyStarted).count());
}
void pollApplyCycle() {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    if (!data.applyOpen) return;
    if (std::chrono::steady_clock::now() - data.applyStarted < std::chrono::seconds(5)) return;
    closeApplyLocked(data, -1);
}
Json report() {
    auto& data = state();
    std::scoped_lock lock(data.mutex);
    return nestedLocked(data);
}
}

static Json parseDocumentBytes(std::vector<unsigned char> bytes, bool cbor) {
    [[maybe_unused]] auto scope = loadprofile::Scope("pack", "json_parse_ms");
    if (cbor) return Json::from_cbor(bytes);
    return Json::parse(bytes.begin(), bytes.end(), nullptr, true, true);
}
namespace {

std::atomic<bool> backgroundParsing{false};
}
void setBackgroundParsingAllowed(bool allowed) { backgroundParsing.store(allowed, std::memory_order_relaxed); }
bool backgroundParsingAllowed() { return backgroundParsing.load(std::memory_order_relaxed); }

static std::future<Json> launchDocumentParse(std::vector<unsigned char> bytes, bool cbor) {
    if (!backgroundParsingAllowed()) {
        std::promise<Json> promise;
        try {
            promise.set_value(parseDocumentBytes(std::move(bytes), cbor));
        } catch (...) {
            promise.set_exception(std::current_exception());
        }
        return promise.get_future();
    }
    return std::async(std::launch::async, [bytes = std::move(bytes), cbor]() mutable {
        return parseDocumentBytes(std::move(bytes), cbor);
    });
}

static void reserveObject(Json& object, std::size_t size) {
    if (object.is_object()) object.get_ref<Json::object_t&>().reserve(size);
}

static constexpr std::size_t MaxTotal = 256 * 1024 * 1024;

static constexpr std::size_t MaxLoadedModel = 512 * 1024 * 1024;

static constexpr char const* PlayerAnimationGroups[]{
    "fp_arm", "slashblade", "carryon", "tlm", "irons_spell_books", "immersive_melodies",
    "extra", "tac", "main", "swem", "arm", "parcool",
};

static std::filesystem::path utf8Path(std::string const& text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<char8_t const*>(text.data()), text.size()));
}

static std::string safeRelative(std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name.front() == '/' || name.find(':') != name.npos || name.find('\0') != name.npos)
        throw std::runtime_error("Invalid resource path");
    for (auto const& part : utf8Path(name))
        if (part == "..") throw std::runtime_error("Resource path escapes model package");
    return name;
}

bool ModelPack::isSourceDirectory(std::filesystem::path const& path) {
    return std::filesystem::is_regular_file(path / "ysm.json")
        || (std::filesystem::is_regular_file(path / "main.json") && std::filesystem::is_regular_file(path / "arm.json"));
}

namespace {
constexpr std::uint32_t legacyCacheMagic = 0x59334D56u;
constexpr std::uint32_t legacyCacheVersion = 3;
constexpr std::uint64_t legacyCacheLimit = 256u << 20;

constexpr std::uint64_t legacyCacheWriteLimit = 64u << 20;
constexpr std::size_t legacyCacheFiles = 8;
std::filesystem::path legacyCacheDirectory(std::filesystem::path const& source) {
    auto directory = source.parent_path();
    for (int depth = 0; depth < 2 && !directory.empty(); ++depth) {
        auto name = directory.filename().wstring();
        if (_wcsicmp(name.c_str(), L"models") == 0) return directory.parent_path() / L"cache" / L"model-load";
        directory = directory.parent_path();
    }
    return {};
}
std::shared_ptr<LegacyFiles const> readLegacyCache(std::filesystem::path const& file, std::uint64_t expectedBytes) {
    std::error_code error;
    auto size = std::filesystem::file_size(file, error);
    if (error || size < 20 || size > legacyCacheLimit || size != expectedBytes) return {};
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return {};
    auto readExact = [&stream](void* target, std::size_t bytes) {
        return static_cast<bool>(stream.read(static_cast<char*>(target), static_cast<std::streamsize>(bytes)));
    };
    std::uint32_t magic = 0, version = 0, count = 0;
    std::uint64_t total = 0;
    if (!readExact(&magic, sizeof magic) || !readExact(&version, sizeof version) || !readExact(&total, sizeof total)
        || !readExact(&count, sizeof count)) return {};
    if (magic != legacyCacheMagic || version != legacyCacheVersion || count == 0 || count > 8192
        || total > legacyCacheLimit) return {};
    auto files = std::make_shared<LegacyFiles>();
    std::uint64_t body = 20;
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint32_t nameSize = 0;
        std::uint64_t dataSize = 0;
        if (!readExact(&nameSize, sizeof nameSize) || nameSize == 0 || nameSize > 2048) return {};
        std::string name(nameSize, '\0');
        if (!readExact(name.data(), nameSize) || !readExact(&dataSize, sizeof dataSize) || dataSize > (64u << 20)) return {};
        body += 4 + nameSize + 8 + dataSize;
        if (body > size) return {};
        std::vector<unsigned char> bytes(static_cast<std::size_t>(dataSize));
        if (dataSize && !readExact(bytes.data(), bytes.size())) return {};
        if (!files->emplace(std::move(name), std::move(bytes)).second) return {};
    }
    if (body != size) return {};
    return files;
}
void writeLegacyCache(std::filesystem::path const& file, LegacyFiles const& files) {
    std::error_code error;
    auto temporary = file;
    temporary += L"." + std::to_wstring(std::hash<std::thread::id>{}(std::this_thread::get_id())) + L".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) return;
        std::uint64_t total = 0;
        for (auto const& entry : files) total += entry.second.size();
        std::uint32_t magic = legacyCacheMagic, version = legacyCacheVersion,
            count = static_cast<std::uint32_t>(files.size());
        stream.write(reinterpret_cast<char const*>(&magic), sizeof magic);
        stream.write(reinterpret_cast<char const*>(&version), sizeof version);
        stream.write(reinterpret_cast<char const*>(&total), sizeof total);
        stream.write(reinterpret_cast<char const*>(&count), sizeof count);
        for (auto const& [name, bytes] : files) {
            auto nameSize = static_cast<std::uint32_t>(name.size());
            auto dataSize = static_cast<std::uint64_t>(bytes.size());
            stream.write(reinterpret_cast<char const*>(&nameSize), sizeof nameSize);
            stream.write(name.data(), static_cast<std::streamsize>(name.size()));
            stream.write(reinterpret_cast<char const*>(&dataSize), sizeof dataSize);
            stream.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        stream.flush();
        if (!stream) { std::filesystem::remove(temporary, error); return; }
    }
    std::filesystem::rename(temporary, file, error);
    if (error) std::filesystem::remove(temporary, error);
}

void pruneLegacyCache(std::filesystem::path const& directory) {
    std::error_code error;
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> entries;
    for (auto const& entry : std::filesystem::directory_iterator(directory, error)) {
        if (error) return;
        auto name = entry.path().filename().wstring();
        if (name.ends_with(L".tmp") || !entry.is_regular_file(error)) continue;
        entries.emplace_back(entry.last_write_time(error), entry.path());
    }
    if (entries.size() <= legacyCacheFiles) return;
    std::sort(entries.begin(), entries.end());
    for (std::size_t index = 0; index + legacyCacheFiles < entries.size(); ++index)
        std::filesystem::remove(entries[index].second, error);
}
}

class Source {
    mz_zip_archive zip{};
    bool archive = false;
    std::optional<LegacyBundle> legacy;
    std::shared_ptr<LegacyFiles const> decodedV3;
    std::filesystem::path directory;
    std::string prefix;
    std::size_t total = 0;
    std::size_t resourceTotal = 0;
    std::map<std::string, std::shared_ptr<TextureImage const>> images;
    std::map<std::string, std::string> resourceHashes;
    std::map<std::string, mz_uint> zipFiles;
    std::string archiveHash;
    bool roomInput = false;
    std::size_t roomJsonNodes{}, roomBones{}, roomPrimitives{};
    int zipIndex(std::string const& name) {
        auto path = prefix + name;
        if (auto found = zipFiles.find(path); found != zipFiles.end()) return static_cast<int>(found->second);

        return mz_zip_reader_locate_file(&zip, path.c_str(), nullptr, 0);
    }
    std::filesystem::path directoryPath(std::string const& name) const {
        auto path = std::filesystem::weakly_canonical(directory / utf8Path(name));
        auto relative = path.lexically_relative(directory);
        if (relative.empty() || *relative.begin() == "..") throw std::runtime_error("Resource escapes model directory");
        return path;
    }
    void selectRoot(std::vector<std::string> const& paths) {
        std::set<std::string> members(paths.begin(), paths.end());
        std::vector<std::string> candidates;
        std::vector<std::string> rawRoots;
        for (auto const& name : paths) {
            if (name == "ysm.json" || name.ends_with("/ysm.json")) candidates.push_back(name);
            if (name == "main.json" || name.ends_with("/main.json")) {
                auto parent = name.substr(0, name.size() - 9);
                if (members.contains(parent + "arm.json")) rawRoots.push_back(name);
            }
        }
        if (candidates.empty()) candidates = std::move(rawRoots);
        if (candidates.size() > 1 || (candidates.empty() && std::any_of(paths.begin(), paths.end(), [](auto path) {
            for (auto& c : path) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return path.ends_with(".ysm") || path.ends_with(".zip");
        }))) throw std::runtime_error("检测到模型合集压缩包，请先解压到 models 目录下的文件夹。 Collection ZIP detected; extract it into a folder inside models/.");
        if (candidates.size() != 1) throw std::runtime_error("Expected exactly one source model in archive (ysm.json or main.json and arm.json)");
        safeRelative(candidates.front());
        auto slash = candidates.front().find_last_of('/');
        if (slash != std::string::npos) prefix = candidates.front().substr(0, slash + 1);
    }
public:
    explicit Source(std::filesystem::path const& path, bool room = false) : roomInput(room) {
        if (std::filesystem::is_directory(path)) {
            directory = std::filesystem::weakly_canonical(path);
            if (!ModelPack::isSourceDirectory(directory)) {
                std::vector<std::filesystem::path> candidates;
                for (auto item = std::filesystem::recursive_directory_iterator(directory);
                    item != std::filesystem::recursive_directory_iterator(); ++item) {
                    if (!item->is_directory() || item->is_symlink() || !ModelPack::isSourceDirectory(item->path())) continue;
                    candidates.push_back(item->path());
                    item.disable_recursion_pending();
                }
                if (candidates.size() != 1) throw std::runtime_error("Expected exactly one source model (ysm.json or main.json and arm.json)");
                directory = candidates.front();
            }
        } else if (_wcsicmp(path.extension().c_str(), L".ysm") == 0) {
            if (isLegacyV3(path)) {

                auto& hash = archiveHash;
                std::filesystem::path cacheDirectory, cacheFile;
                std::uint64_t expectedBytes = 0;
                try {
                    hash = contentFileSha256(path, 69206016u);
                    cacheDirectory = legacyCacheDirectory(path);
                    if (!cacheDirectory.empty() && !hash.empty()) {
                        auto file = cacheDirectory / utf8Path(hash + ".v3");
                        std::error_code error;
                        auto size = std::filesystem::file_size(file, error);
                        if (!error && size >= 20) { cacheFile = std::move(file); expectedBytes = size; }
                    }
                } catch (std::exception const&) { cacheDirectory.clear(); }
                if (!cacheFile.empty()) {
                    [[maybe_unused]] auto scope = loadprofile::Scope("pack", "v3_cache_ms");
                    decodedV3 = readLegacyCache(cacheFile, expectedBytes);
                    if (decodedV3) loadprofile::setValue("pack", "v3_cache_hit", 1.);
                }
                if (!decodedV3) {
                    [[maybe_unused]] auto scope = loadprofile::Scope("pack", "v3_decode_ms");
                    decodedV3 = readLegacyV3(path);
                    std::uint64_t decodedBytes = 0;
                    for (auto const& entry : *decodedV3) decodedBytes += entry.second.size();
                    loadprofile::setValue("pack", "v3_decoded_bytes", static_cast<double>(decodedBytes));
                    if (!cacheDirectory.empty() && !hash.empty() && decodedBytes + 4096 < legacyCacheWriteLimit) {
                        [[maybe_unused]] auto writeScope = loadprofile::Scope("pack", "v3_cache_write_ms");
                        std::error_code error;
                        std::filesystem::create_directories(cacheDirectory, error);
                        if (!error) {
                            writeLegacyCache(cacheDirectory / utf8Path(hash + ".v3"), *decodedV3);
                            pruneLegacyCache(cacheDirectory);
                        }
                    }
                }
                if (!decodedV3->contains("ysm.json")) throw std::runtime_error("Incomplete YSM v3 player model");
            } else {
                legacy.emplace(path);
                selectRoot(legacy->paths());
            }
        } else {

            FILE* file = nullptr;
            if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || !file)
                throw std::runtime_error("Cannot open model archive");
            if (!mz_zip_reader_init_cfile(&zip, file, 0, 0)) {
                fclose(file);
                throw std::runtime_error("Invalid ZIP model archive");
            }
            archive = true;
            try {
                std::vector<std::string> paths;
                if (room && mz_zip_reader_get_num_files(&zip) > 4096) throw std::runtime_error("Room ZIP has too many entries");
                std::uint64_t expanded{};
                std::set<std::filesystem::path> seen;
                for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
                    mz_zip_archive_file_stat info{};
                    if (room) {
                        auto size = mz_zip_reader_get_filename(&zip, i, nullptr, 0);
                        if (!mz_zip_reader_file_stat(&zip, i, &info) || size < 2 || size > 1025
                            || info.m_is_encrypted || info.m_uncomp_size > MaxModelResourceFile
                            || info.m_uncomp_size > MaxTotal - expanded)
                            throw std::runtime_error("Invalid or oversized room ZIP entry");
                        expanded += info.m_uncomp_size;
                        std::string name(size, '\0');
                        if (mz_zip_reader_get_filename(&zip, i, name.data(), size) != size)
                            throw std::runtime_error("Cannot read room ZIP entry");
                        name.pop_back();
                        name = safeRelative(std::move(name));
                        std::ranges::transform(name, name.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
                        auto pathName = utf8Path(name).lexically_normal();
                        if (!seen.insert(pathName).second)
                            throw std::runtime_error("Duplicate room ZIP entry");
                        static std::set<std::wstring> const programs{L".exe", L".dll", L".bat", L".cmd", L".sys", L".ps1",
                            L".com", L".lnk", L".msi", L".vbs", L".scr", L".js", L".jar", L".mcaddon", L".mcpack"};
                        if (!info.m_is_directory && programs.contains(pathName.extension().wstring()))
                            throw std::runtime_error("Program or add-on inside room ZIP");
                    }
                    if (mz_zip_reader_file_stat(&zip, i, &info) && !info.m_is_directory) {
                        paths.emplace_back(info.m_filename);
                        if (paths.back().size() + 1 == sizeof(info.m_filename)) {
                            auto size = mz_zip_reader_get_filename(&zip, i, nullptr, 0);
                            if (!size) throw std::runtime_error("Cannot read ZIP member name");
                            paths.back().resize(size);
                            if (mz_zip_reader_get_filename(&zip, i, paths.back().data(), size) != size)
                                throw std::runtime_error("Cannot read ZIP member name");
                            paths.back().pop_back();
                        }
                        zipFiles.emplace(paths.back(), i);
                    }
                }
                selectRoot(paths);
            } catch (...) {
                mz_zip_reader_end(&zip);
                fclose(file);
                archive = false;
                throw;
            }
        }
    }
    ~Source() {
        if (archive) {
            auto* file = mz_zip_get_cfile(&zip);
            mz_zip_reader_end(&zip);
            if (file) fclose(file);
        }
    }
    Source(Source const&) = delete;
    Source& operator=(Source const&) = delete;
    std::vector<unsigned char> read(std::string const& input) {
        [[maybe_unused]] auto scope = loadprofile::Scope("pack", "unpack_ms");
        auto name = safeRelative(input);
        std::vector<unsigned char> bytes;
        if (decodedV3) {
            auto entry = decodedV3->find(name);
            if (entry == decodedV3->end()) throw std::runtime_error("Missing resource: " + name);
            bytes = entry->second;
        } else if (legacy) bytes = legacy->read(prefix + name, MaxModelResourceFile);
        else if (archive) {
            auto index = zipIndex(name);
            if (index < 0) throw std::runtime_error("Missing resource: " + name);
            mz_zip_archive_file_stat info{};
            if (!mz_zip_reader_file_stat(&zip, index, &info) || info.m_uncomp_size > MaxModelResourceFile)
                throw std::runtime_error("Resource too large or unreadable: " + name);
            bytes.resize(static_cast<std::size_t>(info.m_uncomp_size));
            if (!mz_zip_reader_extract_to_mem(&zip, index, bytes.data(), bytes.size(), 0))
                throw std::runtime_error("Cannot extract resource: " + name);
        } else {
            std::ifstream stream(directoryPath(name), std::ios::binary | std::ios::ate);
            if (!stream) throw std::runtime_error("Missing resource: " + name);
            auto size = stream.tellg();
            if (size < 0 || size > static_cast<std::streamoff>(MaxModelResourceFile)) throw std::runtime_error("Invalid resource size");
            bytes.resize(static_cast<std::size_t>(size));
            stream.seekg(0);
            if (!stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size()))
                throw std::runtime_error("Cannot read resource: " + name);
        }
        if (bytes.size() > MaxTotal - resourceTotal || bytes.size() > MaxLoadedModel - total)
            throw std::runtime_error("Model package exceeds memory limit");
        resourceTotal += bytes.size();
        total += bytes.size();
        auto normalized = utf8Path(name).lexically_normal().generic_u8string();
        std::string resource(reinterpret_cast<char const*>(normalized.data()), normalized.size());
        auto digest = contentSha256(bytes);
        auto [found, inserted] = resourceHashes.emplace(resource, digest);
        if (!inserted && found->second != digest) throw std::runtime_error("Source resource changed while loading: " + resource);
        return bytes;
    }
    bool contains(std::string const& input) {
        auto name = safeRelative(input);
        if (decodedV3) return decodedV3->contains(name);
        if (legacy) return legacy->contains(prefix + name);
        if (archive) {
            auto index = zipIndex(name);
            return index >= 0 && !mz_zip_reader_is_file_a_directory(&zip, index);
        }
        return std::filesystem::is_regular_file(directoryPath(name));
    }
    std::string const& fileHash() const { return archiveHash; }
    bool packedV3() const { return static_cast<bool>(decodedV3); }

    std::vector<unsigned char> document(std::string const& name) { return read(name); }
    std::uint64_t totalBytes() const { return total; }
    void recordDirectoryMembers(std::map<std::string, std::filesystem::path>& out) const {
        out.clear();
        if (directory.empty()) return;
        for (auto const& [name, digest] : resourceHashes) out.emplace(name, directoryPath(name));
    }
    std::string localContentKey() const {

        std::string payload = "YsmBedrock.SourceContent.1\n";
        for (auto const& [name, digest] : resourceHashes)
            payload += std::to_string(name.size()) + ":" + name + ":" + digest + "\n";
        return "local1_" + contentSha256(std::span<unsigned char const>(
            reinterpret_cast<unsigned char const*>(payload.data()), payload.size()));
    }
    Json json(std::string const& path) {
        [[maybe_unused]] auto scope = loadprofile::Scope("pack", "json_parse_ms");
        auto bytes = read(path);
        if (decodedV3) return Json::from_cbor(bytes);
        if (roomInput) return Json::parse(bytes.begin(), bytes.end(), [&](int depth, Json::parse_event_t event, Json& value) {
            using Event = Json::parse_event_t;
            if (depth > 128) throw std::runtime_error("Room model JSON exceeds complexity limit (depth): " + path);
            if (value.is_string() && value.get_ref<std::string const&>().size() > (1u << 20))
                throw std::runtime_error("Room model JSON exceeds string length limit: " + path);

            if ((event == Event::array_start || event == Event::object_start || event == Event::value)
                && ++roomJsonNodes > 6'000'000)
                throw std::runtime_error("Room model JSON exceeds complexity limit (node count): " + path);
            return true;
        }, true, true);
        return Json::parse(bytes.begin(), bytes.end(), nullptr, true, true);
    }
    Json geometry(std::string const& path) {
        auto document = json(path);
        if (roomInput) {
            for (auto const& model : document.at("minecraft:geometry")) {
                auto const& bones = model.at("bones");
                roomBones += bones.size();
                if (roomBones > 32768) throw std::runtime_error("Room model exceeds bone limit");
                std::map<std::string, std::string> parents;
                for (auto const& bone : bones) {
                    auto const& name = bone.at("name").get_ref<std::string const&>();
                    if (name.size() > 512) throw std::runtime_error("Room model bone name exceeds limit");
                    parents.emplace(name, bone.value("parent", ""));
                    if (auto cubes = bone.find("cubes"); cubes != bone.end()) roomPrimitives += cubes->size();
                    if (auto mesh = bone.find("poly_mesh"); mesh != bone.end())
                        for (auto key : {"positions", "normals", "uvs", "polys"})
                            if (auto member = mesh->find(key); member != mesh->end()) roomPrimitives += member->size();
                    if (roomPrimitives > 1000000) throw std::runtime_error("Room model exceeds geometry limit");
                }
                for (auto const& [name, parent] : parents) {
                    auto next = parents.find(parent);
                    for (unsigned depth = 1; next != parents.end() && !next->first.empty(); ++depth) {
                        if (depth > 256) throw std::runtime_error("Room model bone hierarchy too deep");
                        next = parents.find(next->second);
                    }
                }
            }
        }
        if (decodedV3) {

            for (auto& model : document.at("minecraft:geometry")) {
                for (auto& bone : model.at("bones")) {
                    auto mesh = bone.find("poly_mesh");
                    if (mesh == bone.end()) continue;
                    for (auto& uv : mesh->at("uvs"))
                        uv[1] = 1.0 - uv.at(1).get<double>();
                }
            }
        }
        return document;
    }
    std::shared_ptr<TextureImage const> image(std::string const& path, bool keepEncoded = true) {
        [[maybe_unused]] auto scope = loadprofile::Scope("pack", "texture_decode_ms");
        auto normalized = utf8Path(safeRelative(path)).lexically_normal().generic_u8string();
        std::string name(reinterpret_cast<char const*>(normalized.data()), normalized.size());
        if (auto found = images.find(name); found != images.end()) return found->second;
        auto bytes = read(name);
        TextureImage texture;
        if (decodedV3 && name.ends_with(".ysmrgba")) {
            if (bytes.size() < 8) throw std::runtime_error("Truncated YSM v3 image");
            auto read32 = [&](std::size_t at) {
                std::uint32_t result = 0;
                for (unsigned i = 0; i < 4; ++i) result |= std::uint32_t(bytes[at + i]) << (8 * i);
                return result;
            };
            texture.path = name;
            texture.width = read32(0);
            texture.height = read32(4);
            auto rgbaSize = std::uint64_t(texture.width) * texture.height * 4;
            if (!texture.width || !texture.height || texture.width > 4096 || texture.height > 4096
                || rgbaSize != bytes.size() - 8 || rgbaSize > MaxLoadedModel - total)
                throw std::runtime_error("Invalid YSM v3 image dimensions");
            texture.rgba.assign(bytes.begin() + 8, bytes.end());
            texture.format = "RGBA";
        } else texture = decodeTexture(name, std::move(bytes), MaxLoadedModel - total);
        if (!keepEncoded) std::vector<unsigned char>().swap(texture.encoded);
        auto image = std::make_shared<TextureImage const>(std::move(texture));
        total += image->rgba.size();
        images.emplace(name, image);
        return image;
    }
    std::string const& digestOf(std::string const& path) const {
        auto key = utf8Path(path).lexically_normal().generic_u8string();
        return resourceHashes.at(std::string(reinterpret_cast<char const*>(key.data()), key.size()));
    }
    std::vector<std::string> filesIn(std::string folder, std::string_view suffix, bool recursive = true) {
        if (!folder.empty()) folder = safeRelative(std::move(folder));
        while (folder.ends_with('/')) folder.pop_back();
        auto start = folder.empty() ? std::string{} : folder + "/";
        std::vector<std::string> candidates;
        auto append = [&](std::string name) {
            if (!recursive && name.find('/', start.size()) != std::string::npos) return;
            if (!suffix.empty()) {
                if (name.size() < suffix.size() || !std::equal(suffix.rbegin(), suffix.rend(), name.rbegin(),
                    [](char a, unsigned char b) { return a == std::tolower(b); })) return;
            }
            if (candidates.size() >= 4096) throw std::runtime_error("Too many resource files in " + folder);
            candidates.push_back(safeRelative(std::move(name)));
        };
        if (decodedV3) {
            for (auto const& [name, bytes] : *decodedV3)
                if (name.starts_with(start)) append(name);
        } else if (legacy) {
            for (auto const& name : legacy->paths())
                if (name.starts_with(prefix + start)) append(name.substr(prefix.size()));
        } else if (archive) {
            for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
                mz_zip_archive_file_stat info{};
                if (!mz_zip_reader_file_stat(&zip, i, &info) || info.m_is_directory) continue;
                std::string name = info.m_filename;
                if (name.starts_with(prefix + start)) append(name.substr(prefix.size()));
            }
        } else {
            auto root = std::filesystem::weakly_canonical(directory / utf8Path(folder));
            auto relative = root.lexically_relative(directory);
            if (relative.empty() || *relative.begin() == "..") throw std::runtime_error("Resource directory escapes model package");
            if (!std::filesystem::exists(root)) return {};
            if (!std::filesystem::is_directory(root)) throw std::runtime_error("Invalid resource directory: " + folder);
            auto appendFile = [&](auto const& file) {
                if (!file.is_regular_file()) return;
                auto name = file.path().lexically_relative(directory).generic_u8string();
                append(std::string(reinterpret_cast<char const*>(name.data()), name.size()));
            };
            if (recursive) for (auto const& file : std::filesystem::recursive_directory_iterator(root)) appendFile(file);
            else for (auto const& file : std::filesystem::directory_iterator(root)) appendFile(file);
        }
        struct Directory { std::vector<std::string> files; std::set<std::string> children; };
        std::map<std::string, Directory> tree;
        for (auto const& path : candidates) {
            auto relative = path.substr(start.size());
            auto parent = std::string{};
            std::size_t offset = 0;
            while (true) {
                auto separator = relative.find('/', offset);
                if (separator == std::string::npos) { tree[parent].files.push_back(path); break; }
                auto child = relative.substr(0, separator);
                tree[parent].children.insert(child);
                parent = child;
                offset = separator + 1;
            }
        }
        std::vector<std::string> result;
        std::function<void(std::string const&, unsigned)> visit = [&](auto const& directoryName, unsigned depth) {
            if (depth > 128) throw std::runtime_error("Resource directory nesting limit exceeded");
            auto& current = tree[directoryName];
            std::sort(current.files.begin(), current.files.end());
            result.insert(result.end(), current.files.begin(), current.files.end());
            for (auto const& child : current.children) visit(child, depth + 1);
        };
        visit("", 0);
        return result;
    }
};

static std::optional<std::string> javaString(Json const& value);
static std::optional<double> javaNumber(Json const& value);

static void normalizeGeometry(Json& document, std::vector<std::string>& warnings) {
    auto& geometry = document.at("minecraft:geometry").at(0);
    auto description = geometry.find("description");
    if (description == geometry.end()) return;
    if (description->is_null()) {
        *description = Json::object();
        warnings.push_back("Geometry description is null; treated as empty");
        return;
    }
    if (!description->is_object()) return;
    for (auto key : {"texture_width", "texture_height"}) {
        auto found = description->find(key);
        if (found == description->end()) continue;
        if (found->is_null()) {
            *found = 0;
            warnings.push_back(std::string(key) + " is null; using the Java default 0");
            continue;
        }
        auto number = javaNumber(*found);
        if (!number) continue;
        if (!found->is_number()) {
            *found = *number;
            warnings.push_back(std::string(key) + " was a string number; normalized");
        }
    }
}

static void auditRelativePivots(Json const& document, std::vector<std::string>* warnings) {
    auto const& bones = document.at("minecraft:geometry").at(0).at("bones");
    std::map<std::string, Json const*> byName;
    for (auto const& bone : bones) byName[bone.value("name", std::string{})] = &bone;
    auto boundsCenter = [](Json const& bone, std::array<double, 3>& center) {
        auto low = std::array<double, 3>{1e9, 1e9, 1e9}, high = std::array<double, 3>{-1e9, -1e9, -1e9};
        bool any = false;
        auto take = [&](double x, double y, double z) {
            any = true;
            low = {std::min(low[0], x), std::min(low[1], y), std::min(low[2], z)};
            high = {std::max(high[0], x), std::max(high[1], y), std::max(high[2], z)};
        };
        if (auto mesh = bone.find("poly_mesh"); mesh != bone.end() && mesh->is_object()) {

            if (auto positions = mesh->find("positions"); positions != mesh->end()) {
                for (auto const& point : *positions) {
                    if (!point.is_array() || point.size() != 3) continue;
                    take(point[0].get<double>(), point[1].get<double>(), point[2].get<double>());
                }
            }
        }
        if (auto cubes = bone.find("cubes"); cubes != bone.end() && cubes->is_array()) {
            for (auto const& cube : *cubes) {
                auto origin = cube.value("origin", std::vector<double>{0, 0, 0});
                auto size = cube.value("size", std::vector<double>{0, 0, 0});
                if (origin.size() != 3 || size.size() != 3) continue;
                take(origin[0], origin[1], origin[2]);
                take(origin[0] + size[0], origin[1] + size[1], origin[2] + size[2]);
            }
        }
        if (!any) return false;
        for (int axis = 0; axis < 3; ++axis) center[axis] = (low[axis] + high[axis]) / 2;
        return true;
    };
    std::size_t suspicious = 0;
    for (auto const& bone : bones) {
        auto pivot = bone.value("pivot", std::vector<double>{0, 0, 0});
        if (pivot.size() != 3) continue;
        auto parent = bone.value("parent", std::string{});
        if (parent.empty() || !byName.contains(parent)) continue;
        std::array<double, 3> center{};
        if (!boundsCenter(bone, center)) continue;
        auto distance = [](std::array<double, 3> const& a, std::array<double, 3> const& b) {
            return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        };
        std::array<double, 3> absolute{pivot[0], pivot[1], pivot[2]};
        auto parentPivot = byName.at(parent)->value("pivot", std::vector<double>{0, 0, 0});
        if (parentPivot.size() != 3) continue;
        std::array<double, 3> relative{pivot[0] + parentPivot[0], pivot[1] + parentPivot[1], pivot[2] + parentPivot[2]};
        constexpr double FarEnough = 10, GoodEnough = 5;
        if (distance(absolute, center) > FarEnough && distance(relative, center) < GoodEnough) ++suspicious;
    }

    if (suspicious && warnings)
        warnings->push_back("Audit: " + std::to_string(suspicious) + " bones look parent-relative (kept as authored)");
}

static void auditCrossSideMeshes(Json const& document, std::vector<std::string>* warnings) {
    auto const& bones = document.at("minecraft:geometry").at(0).at("bones");

    std::set<std::string> names;
    for (auto const& bone : bones) names.insert(bone.value("name", std::string{}));
    std::size_t suspicious = 0;
    for (auto const& bone : bones) {
        auto name = bone.value("name", std::string{});
        if (!name.starts_with("Right") || !names.contains("Left" + name.substr(5))) continue;
        auto mesh = bone.find("poly_mesh");
        if (mesh == bone.end() || !mesh->is_object()) continue;
        auto positions = mesh->find("positions");
        auto polys = mesh->find("polys");
        if (positions == mesh->end() || !positions->is_array() || polys == mesh->end() || !polys->is_array()) continue;
        auto pivot = bone.value("pivot", std::vector<double>{0, 0, 0});
        if (pivot.size() != 3) continue;
        double low = 1e9, high = -1e9;
        for (auto const& point : *positions) {
            if (!point.is_array() || point.size() != 3) continue;
            low = std::min(low, point[0].get<double>());
            high = std::max(high, point[0].get<double>());
        }
        if (low > high) continue;
        auto center = (low + high) / 2;
        constexpr double MinOffset = 1.0, FarEnough = 5.0;
        if (std::abs(pivot[0]) <= MinOffset || std::abs(center) <= MinOffset) continue;
        if (pivot[0] * center > 0 || std::abs(pivot[0] - center) < FarEnough) continue;
        ++suspicious;
    }

    if (suspicious && warnings)
        warnings->push_back("Audit: " + std::to_string(suspicious) + " right-side meshes lie on the opposite side (kept)");
}

static void validateGeometryInto(Json const& document, std::size_t& boneCount, std::size_t& cubeCount,
    std::vector<std::string>* warnings) {
    auto const& geometry = document.at("minecraft:geometry").at(0);
    auto description = geometry.value("description", Json::object());
    if (!description.is_object()) throw std::runtime_error("Invalid geometry description");
    for (auto key : {"texture_width", "texture_height"}) {
        auto value = description.value(key, Json(64));
        if (value.is_null()) continue;

        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < 0)
            throw std::runtime_error("Invalid geometry texture dimensions");
    }
    auto const& bones = geometry.at("bones");
    std::map<std::string, std::string> parents;
    for (auto const& bone : bones) {
        auto name = bone.at("name").get<std::string>();

        if (parents.contains(name)) throw std::runtime_error("Duplicate bone: " + name);
        if (name.empty() && warnings) warnings->push_back("Empty bone name accepted (unique)");
        parents[name] = bone.value("parent", "");
        if (auto cubes = bone.find("cubes"); cubes != bone.end()) cubeCount += cubes->size();
    }
    for (auto const& [name, parent] : parents) {
        std::set<std::string> visited;
        auto current = name;
        while (!current.empty()) {
            if (!visited.insert(current).second) throw std::runtime_error("Bone hierarchy cycle: " + name);
            auto found = parents.find(current);
            if (found == parents.end()) throw std::runtime_error("Missing parent bone: " + current);
            current = found->second;
        }
    }
    boneCount += bones.size();
}

void validateGeometry(Json const& document, std::size_t& boneCount, std::size_t& cubeCount) {
    validateGeometryInto(document, boneCount, cubeCount, nullptr);
}

static std::size_t geometryFaceCount(Json const& document) {
    std::size_t faces = 0;
    for (auto const& bone : document.at("minecraft:geometry").at(0).at("bones")) {

        if (auto mesh = bone.find("poly_mesh"); mesh != bone.end() && mesh->is_object()) {
            if (auto polys = mesh->find("polys"); polys != mesh->end() && polys->is_array()) faces += polys->size();
            continue;
        }
        auto cubes = bone.find("cubes");
        if (cubes == bone.end() || !cubes->is_array()) continue;
        for (auto const& cube : *cubes) {
            if (!cube.is_object()) continue;
            auto uv = cube.find("uv");
            if (uv == cube.end() || uv->is_null()) continue;
            if (uv->is_array()) {
                if (uv->size() >= 2) faces += 6;
                continue;
            }
            if (!uv->is_object()) continue;
            for (auto const& entry : uv->items()) {
                auto const& face = entry.value();
                if (!face.is_object()) continue;
                auto coordinates = face.find("uv");
                auto size = face.find("uv_size");
                if (coordinates != face.end() && coordinates->is_array() && coordinates->size() >= 2
                    && size != face.end() && size->is_array() && size->size() >= 2)
                    ++faces;
            }
        }
    }
    return faces;
}

static Json legacyManifest(Source& source) {
    Json animations = Json::object();
    for (auto group : PlayerAnimationGroups) {
        auto filename = std::string(group) + ".animation.json";
        if (source.contains(filename)) animations[group] = std::move(filename);
    }
    Json textures = Json::array();
    bool arrowTexture = false;
    for (auto const& path : source.filesIn("", ".png", false)) {
        if (path == "arrow.png") arrowTexture = true;
        else textures.push_back(path);
    }
    Json player = {{"model", {{"main", "main.json"}, {"arm", "arm.json"}}},
        {"animation", std::move(animations)}, {"texture", std::move(textures)}};
    Json files = {{"player", std::move(player)}};
    if (source.contains("arrow.json") != arrowTexture) throw std::runtime_error("Legacy arrow model requires arrow.json and arrow.png");
    if (arrowTexture) {
        Json arrow = {{"match", {"minecraft:arrow"}}, {"model", "arrow.json"}, {"texture", "arrow.png"}};
        if (source.contains("arrow.animation.json")) arrow["animation"] = "arrow.animation.json";
        files["arrow"] = std::move(arrow);
    }
    Json metadata = Json::object();
    Json properties = Json::object();
    if (source.contains("info.json")) {
        auto info = source.json("info.json");
        if (!info.is_null() && !info.is_object()) throw std::runtime_error("Invalid legacy info.json");
        if (info.is_object()) {
            for (auto field : {"name", "tips"}) if (info.contains(field) && info[field].is_string()) metadata[field] = info[field];
            auto license = info.find("license");
            metadata["license"] = {{"type", license != info.end() && license->is_string() ? *license : Json("All Rights Reserved")}};
            auto authors = info.value("authors", Json::array());
            if (authors.is_array()) for (auto const& author : authors) if (author.is_string())
                metadata["authors"].push_back({{"name", author}});
            auto names = info.value("extra_animation_names", Json::array());
            if (names.is_array()) for (std::size_t i = 0; i < names.size(); ++i) if (names[i].is_string())
                properties["extra_animation"]["extra" + std::to_string(i)] = names[i];
            if (info.contains("free") && info["free"].is_boolean()) properties["free"] = info["free"];
        }
    }
    return {{"spec", 2}, {"metadata", std::move(metadata)}, {"properties", std::move(properties)}, {"files", std::move(files)}};
}

static bool javaBoolean(Json const& value, char const* key) {
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_string()) {
        auto lowered = value.get<std::string>();
        for (auto& c : lowered) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return lowered == "true";
    }
    throw std::runtime_error(std::string("Invalid model ") + key);
}

static std::optional<std::string> javaString(Json const& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_number() || value.is_boolean()) return value.dump();
    return std::nullopt;
}

static std::optional<double> javaNumber(Json const& value) {
    if (value.is_number()) return value.get<double>();
    if (!value.is_string()) return std::nullopt;
    auto text = value.get<std::string>();
    auto begin = text.find_first_not_of(" \t\r\n");
    auto end = text.find_last_not_of(" \t\r\n");
    if (begin == std::string::npos) return std::nullopt;
    double parsed{};
    auto result = std::from_chars(text.data() + begin, text.data() + end + 1, parsed);
    if (result.ec != std::errc{} || result.ptr != text.data() + end + 1) return std::nullopt;
    return parsed;
}
static Json readManifest(Source& source, std::vector<std::string>* warnings = nullptr) {
    auto descriptor = source.contains("ysm.json") ? source.json("ysm.json") : legacyManifest(source);
    if (!descriptor.is_object()) throw std::runtime_error("Invalid model manifest");

    if (!descriptor.contains("spec")) descriptor["spec"] = 2;
    for (auto field : {"metadata", "properties"}) {
        if (!descriptor.contains(field) || descriptor[field].is_null()) descriptor[field] = Json::object();
        if (!descriptor[field].is_object()) throw std::runtime_error(std::string("Invalid model ") + field);
    }
    auto& properties = descriptor.at("properties");

    for (auto field : {"extra_animation_buttons", "extra_animation_classify"}) {
        auto found = properties.find(field);
        if (found == properties.end()) continue;
        if (found->is_null()) { *found = Json::array(); continue; }
        if (!found->is_array()) throw std::runtime_error(std::string("Invalid model ") + field);
        Json kept = Json::array();
        for (auto& element : *found) {
            if (element.is_null()) continue;
            if (!element.is_object()) throw std::runtime_error(std::string("Invalid model ") + field + " entry");
            kept.push_back(std::move(element));
        }
        *found = std::move(kept);
    }
    if (auto wheel = properties.find("extra_animation");
        wheel != properties.end() && !wheel->is_null() && !wheel->is_object())
        throw std::runtime_error("Invalid model extra_animation");

    if (auto wheel = properties.find("extra_animation"); wheel != properties.end() && wheel->is_object()) {
        for (auto& [key, value] : wheel->items()) {
            if (value.is_null()) {
                value = "";
                if (warnings) warnings->push_back("extra_animation." + key + " is null; treated as empty");
                continue;
            }
            auto text = javaString(value);
            if (!text) throw std::runtime_error("Invalid model extra_animation");
            if (!value.is_string()) {
                if (warnings) warnings->push_back("extra_animation." + key + " was not a string; normalized");
                value = *text;
            }
        }
    }

    for (auto field : {"render_layers_first", "free", "all_cutout", "disable_preview_rotation",
             "gui_no_lighting", "merge_multiline_expr"}) {
        auto found = properties.find(field);
        if (found != properties.end() && !found->is_null()) *found = javaBoolean(*found, field);
    }
    if (!source.packedV3()) {

        Json origin;
        for (auto const& [key, value] : properties.items())
            if (key == "origin_ver" || key == "originVer") origin = value;
        if (origin.is_null()) properties.erase("originVer");
        else properties["originVer"] = std::move(origin);
    }
    return descriptor;
}

static Json readModelLanguages(Source& source, Json const& descriptor, std::vector<std::string>* warnings = nullptr) {
    Json languages = Json::object();
    auto folder = std::string("lang");
    auto files = descriptor.find("files");
    if (files != descriptor.end() && files->is_object()) {
        auto path = files->find("language_path");
        if (path != files->end() && path->is_string()) {
            auto const& configured = path->get_ref<std::string const&>();
            if (configured.find_first_not_of(" \t\r\n") != configured.npos) folder = configured;
        }
    }
    std::replace(folder.begin(), folder.end(), '\\', '/');
    folder.erase(0, std::min(folder.size(), folder.find_first_not_of('/')));
    while (folder.ends_with('/')) folder.pop_back();
    auto report = [&](std::string const& path, std::exception const& error) {
        if (warnings && warnings->size() < 128) warnings->push_back("Language file " + path + ": " + error.what());
    };
    try {
        auto prefixSize = folder.empty() ? 0 : folder.size() + 1;
        for (auto const& path : source.filesIn(folder, ".json")) {
            try {
                auto strings = source.json(path);
                if (!strings.is_object()) throw std::runtime_error("Expected an object of translation keys");
                Json entries = Json::object();
                for (auto const& [key, value] : strings.items()) if (value.is_string()) entries[key] = value;
                auto locale = path.substr(prefixSize);
                locale.resize(locale.size() - 5);
                languages[modelLocale(std::move(locale))] = std::move(entries);
            } catch (std::exception const& error) { report(path, error); }
        }
    } catch (std::exception const& error) { report(folder, error); }
    return languages;
}

std::string modelLocale(std::string locale) {
    for (auto& c : locale) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c == '-') c = '_';
    }
    return locale;
}

Json modelLanguage(Json const& languages, std::string_view locale) {
    Json result = Json::object();
    if (!languages.is_object()) return result;
    auto merge = [&](std::string_view code) {
        auto it = languages.find(code);
        if (it != languages.end() && it->is_object()) for (auto const& [key, value] : it->items())
            if (value.is_string() && !value.get_ref<std::string const&>().empty()) result[key] = value;
    };
    auto normalized = modelLocale(std::string(locale));
    merge("zh_tw");
    merge("zh_cn");
    merge("en");
    merge("en_gb");
    merge("en_us");
    if(normalized.starts_with("zh")) merge(normalized=="zh_tw"||normalized=="zh_hk"?"zh_tw":"zh_cn");
    merge(normalized);
    return result;
}

static Json catalogTranslations(Json const& languages) {
    Json result = Json::object();
    for (auto const& [locale, strings] : languages.items()) {
        Json fields = Json::object();
        for (auto const& [key, value] : strings.items())
            if (key == "metadata.name" || key == "metadata.tips" || key.starts_with("metadata.authors.")) fields[key] = value;
        result[locale] = std::move(fields);
    }
    return result;
}

Json ModelPack::uiInfo(std::filesystem::path const& source) {
    [[maybe_unused]] auto scope = loadprofile::Scope("ui_info", "total_ms");
    Source input(source);
    auto manifest = readManifest(input);

    auto reference = [&](char const* key) -> Json {
        auto const& properties = manifest.at("properties");
        auto found = properties.find(key);
        if (found == properties.end() || !found->is_string()) return nullptr;
        auto const& path = found->get_ref<std::string const&>();
        if (path.find_first_not_of(" \t\r\n\f\v") == path.npos || !input.contains(path)) return nullptr;
        return path;
    };
    auto const textures = manifest.value("files", Json::object()).value("player", Json::object()).value("texture", Json::array());
    Json info = {{"texture_count", textures.is_array() || textures.is_object() ? textures.size() : 1},
        {"metadata", manifest.at("metadata")}, {"languages", catalogTranslations(readModelLanguages(input, manifest))},
        {"thumbnail", reference("thumbnail")}, {"icon", reference("icon")}};
    auto path = source.generic_u8string();
    info["source"] = std::string(path.begin(), path.end());
    info["source_spec"] = manifest.at("spec");
    for (auto key : {"export", "version", "hash"}) if (manifest.contains(key)) info[key] = manifest.at(key);
    if (!input.fileHash().empty()) info["hash"] = input.fileHash();
    auto const& player = manifest.at("files").at("player");
    auto main = player.at("model").at("main").get<std::string>();
    if (input.contains(main)) {
        auto geometry = input.json(main);
        auto const& bones = geometry.at("minecraft:geometry").at(0).at("bones");
        std::size_t cubes = 0;
        for (auto const& bone : bones)
            if (auto it = bone.find("cubes"); it != bone.end() && it->is_array()) cubes += it->size();
        info["stats"] = {{"bones", bones.size()}, {"cubes", cubes}, {"faces", geometryFaceCount(geometry)}};
    }
    return info;
}

Json ModelPack::catalogLanguages() const { return catalogTranslations(languages); }

static bool restoreExportedArrowTexture(Json& descriptor) {
    auto& files = descriptor.at("files");
    auto projectiles = files.find("projectiles");
    if (projectiles == files.end() || !projectiles->is_object()) return false;
    auto arrow = projectiles->find("arrow");
    if (arrow == projectiles->end() || !arrow->is_object() || arrow->contains("texture") || arrow->contains("match") ||
        arrow->value("model", Json()) != "models/arrow.json") return false;
    auto& variants = files.at("player").at("texture");
    if (!variants.is_array() || variants.size() < 2 ||
        descriptor.at("properties").value("default_texture", Json()) == "_ARROW_") return false;
    auto isArrowTexture = [](Json const& variant) {
        return variant.is_object() && variant.value("uv", Json()) == "textures/_ARROW_.png";
    };
    auto found = variants.end();
    for (auto it = variants.begin(); it != variants.end(); ++it) {
        if (!isArrowTexture(*it)) continue;
        if (found != variants.end()) return false;
        found = it;
    }
    if (found == variants.end()) return false;
    (*arrow)["texture"] = *found;
    variants.erase(found);
    return true;
}

static Json normalizeAnimationDocument(Json document, std::string const& label, std::vector<std::string>& warnings) {
    if (!document.is_object()) {
        warnings.push_back("Animation file " + label + " is not an object; treated as empty");
        return Json{{"animations", Json::object()}};
    }
    auto found = document.find("animations");
    if (found == document.end() || !found->is_object()) {
        warnings.push_back("Animation file " + label + " has no animations object; treated as empty");
        document["animations"] = Json::object();
        return document;
    }
    Json kept = Json::object();
    reserveObject(kept, found->size());
    for (auto& [name, value] : found->items()) {
        if (!value.is_object()) {
            warnings.push_back("Animation " + label + "/" + name + " is not an object; skipped");
            continue;
        }
        kept[name] = std::move(value);
    }
    document["animations"] = std::move(kept);
    return document;
}

static Json normalizeControllerDocument(Json document, std::string const& label, std::vector<std::string>& warnings) {
    if (!document.is_object()) throw std::runtime_error("Invalid animation controller document");
    auto found = document.find("animation_controllers");
    if (found == document.end() || found->is_null()) {
        warnings.push_back("Controller file " + label + " has no animation_controllers object; treated as empty");
        document["animation_controllers"] = Json::object();
        return document;
    }
    if (!found->is_object()) throw std::runtime_error("Invalid animation controller document");
    return document;
}

ModelPack ModelPack::load(std::filesystem::path const& source) {
    auto pack = loadImpl(source, false, nullptr);

    modelwarnings::record(source, pack.warnings);
    return pack;
}
void ModelPack::relocatedTo(std::filesystem::path const& source) {
    if (voiceSource) *voiceSource = std::filesystem::absolute(source);
}

ModelPack ModelPack::loadRoom(std::filesystem::path const& source,
    std::map<std::string, std::filesystem::path>* directoryMembers) {
    return loadImpl(source, true, directoryMembers);
}

ModelPack ModelPack::loadCatalogCard(std::filesystem::path const& source, bool withArtwork,
    std::string const& roomDigest, std::uint64_t roomSize) {
    bool room = !roomDigest.empty();
    // A partial resource set cannot reproduce localContentKey. Bind room cards to the verified transfer bytes.
    if (room && (std::filesystem::file_size(source) != roomSize || contentFileSha256(source, roomSize) != roomDigest))
        throw std::runtime_error("Room card archive changed");
    return loadImpl(source, room, nullptr, withArtwork ? LoadPurpose::CardWithArtwork : LoadPurpose::Card);
}

ModelPack ModelPack::loadImpl(std::filesystem::path const& source, bool roomInput,
    std::map<std::string, std::filesystem::path>* directoryMembers, LoadPurpose purpose) {
    bool const card = purpose != LoadPurpose::Full;
    auto totalStarted = std::chrono::steady_clock::now();
    auto mark = [](char const* key, std::chrono::steady_clock::time_point started) {
        loadprofile::setValue("pack", key,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    };
    Source input(source, roomInput);
    mark("archive_open_ms", totalStarted);
    ModelPack result;
    result.catalogCard = card;
    result.packedV3Geometry = input.packedV3();
    auto sectionStarted = std::chrono::steady_clock::now();
    result.descriptor = readManifest(input, &result.warnings);
    mark("manifest_ms", sectionStarted);
    if (result.descriptor.at("spec") != 2) throw std::runtime_error("Only YSM spec 2 source packages are supported");
    if (restoreExportedArrowTexture(result.descriptor))
        result.warnings.push_back("Recovered arrow texture from YSMParser player texture list: textures/_ARROW_.png");
    auto& properties = result.descriptor.at("properties");
    if (result.packedV3Geometry) {
        result.legacyOriginVersion = static_cast<std::uint32_t>(std::stoul(properties.at("originVer").get<std::string>()));
        if (auto skipped = result.descriptor.find("legacy_v3_skipped_replacements"); skipped != result.descriptor.end())
            for (auto const& [kind, count] : skipped->items())
                result.warnings.push_back("Skipped " + count.dump() + " incomplete legacy replacement entries: " + kind);
    }
    auto& wheel = properties["extra_animation"];
    if (wheel.is_null() || (wheel.is_object() && wheel.empty())) {
        wheel = Json::object();
        for (int i = 0; i < 8; ++i) wheel["extra" + std::to_string(i)] = "";
    }
    auto const& player = result.descriptor.at("files").at("player");
    sectionStarted = std::chrono::steady_clock::now();
    auto const cborDocuments = input.packedV3();
    std::future<Json> mainGeometryJob, armGeometryJob;
    std::map<std::string, std::future<Json>> pendingAnimationParses;
    double animationLaunchMs = 0;
    std::chrono::steady_clock::time_point animationLaunchedAt{};
    {
        [[maybe_unused]] auto scope = loadprofile::Scope("pack", "geometry_parse_ms");
        if (roomInput || card) {
            result.mainGeometry = input.geometry(player.at("model").at("main"));
            if (!card) result.armGeometry = input.geometry(player.at("model").at("arm"));
        } else {

            mainGeometryJob = launchDocumentParse(input.document(player.at("model").at("main").get<std::string>()), cborDocuments);
            armGeometryJob = launchDocumentParse(input.document(player.at("model").at("arm").get<std::string>()), cborDocuments);
            auto animationStarted = std::chrono::steady_clock::now();
            auto animationFiles = player.value("animation", Json::object());
            if (animationFiles.is_object()) {
                for (auto const& [group, path] : animationFiles.items()) {
                    if (path.is_null()) continue;
                    auto name = javaString(path);
                    if (!name) continue;
                    if (std::ranges::find(PlayerAnimationGroups, group) == std::end(PlayerAnimationGroups)) continue;
                    pendingAnimationParses.emplace(group, launchDocumentParse(input.document(*name), cborDocuments));
                }
            }
            animationLaunchMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - animationStarted).count();
            animationLaunchedAt = std::chrono::steady_clock::now();
            result.mainGeometry = mainGeometryJob.get();
            result.armGeometry = armGeometryJob.get();
            if (cborDocuments) {

                auto flipMeshV = [](Json& document) {
                    for (auto& model : document.at("minecraft:geometry"))
                        for (auto& bone : model.at("bones")) {
                            auto mesh = bone.find("poly_mesh");
                            if (mesh == bone.end()) continue;
                            for (auto& uv : mesh->at("uvs")) uv[1] = 1.0 - uv.at(1).get<double>();
                        }
                };
                flipMeshV(result.mainGeometry);
                flipMeshV(result.armGeometry);
            }
        }
    }
    loadprofile::setValue("pack", "anim_parse_launch_ms", animationLaunchMs);
    auto geometryPostStarted = std::chrono::steady_clock::now();
    normalizeGeometry(result.mainGeometry, result.warnings);
    if (!card) normalizeGeometry(result.armGeometry, result.warnings);
    auto stem = source.stem().u8string();
    result.id = std::string(reinterpret_cast<char const*>(stem.data()), stem.size());

    auditRelativePivots(result.mainGeometry, &result.warnings);
    auditCrossSideMeshes(result.mainGeometry, &result.warnings);
    if (result.armGeometry.contains("minecraft:geometry")) {
        auditRelativePivots(result.armGeometry, &result.warnings);
        auditCrossSideMeshes(result.armGeometry, &result.warnings);
    }
    validateGeometryInto(result.mainGeometry, result.boneCount, result.cubeCount, &result.warnings);
    result.faceCount = geometryFaceCount(result.mainGeometry);
    std::size_t armBones = 0, armCubes = 0;
    if (!card) validateGeometryInto(result.armGeometry, armBones, armCubes, &result.warnings);
    mark("geometry_post_ms", geometryPostStarted);
    mark("geometry_ms", sectionStarted);
    auto const geometryDescription = result.mainGeometry.at("minecraft:geometry").front().value("description", Json::object());

    auto scale = [&](char const* name, char const* legacyName) {
        auto found = properties.find(name);
        auto value = found == properties.end() || found->is_null() ? Json(0.7) : *found;
        auto number = javaNumber(value);
        if ((!number || *number == 0.7) && geometryDescription.is_object() && geometryDescription.contains(legacyName)) {
            value = geometryDescription.at(legacyName);
            number = javaNumber(value);
        }
        if (!number) throw std::runtime_error("Invalid model scale");
        if (!std::isfinite(*number)) {
            result.warnings.push_back(std::string("Non-finite ") + name + "; using 0.7");
            return 0.7;
        }

        if (*number <= 0 || *number > 16) throw std::runtime_error("Invalid model scale");
        return *number;
    };
    result.widthScale = scale("width_scale", "ysm_width_scale");
    result.heightScale = scale("height_scale", "ysm_height_scale");
    auto const& textures = player.at("texture");
    sectionStarted = std::chrono::steady_clock::now();
    if (!textures.is_array() || textures.empty()) throw std::runtime_error("Missing player texture");
    auto blank = [](std::string const& value) { return value.find_first_not_of(" \t\r\n\f\v") == value.npos; };
    auto texturePath = [&](Json const& item) {
        if (!item.is_string() && !item.is_object()) throw std::runtime_error("Expected string or object for player texture");
        auto uvValue = item.is_string() ? item : item.value("uv", Json(""));
        auto uv = javaString(uvValue).value_or(std::string{});
        if (blank(uv)) throw std::runtime_error("Missing texture uv");
        return uv;
    };
    auto readTexture = [&](Json const& item, std::string const& fixedName) {
        auto uv = texturePath(item);
        ModelTexture texture;
        texture.uv = input.image(uv, !card);
        if (card) texture.uv = fitRgbaImage(texture.uv, 1024, 1024);

        texture.name = fixedName.empty() ? textureRules::textureGroupName(uv) : fixedName;
        if (texture.name.empty()) throw std::runtime_error("Empty texture group name: " + uv);
        if (card) return texture;
        auto channel = [&](char const* name) -> std::shared_ptr<TextureImage const> {
            if (!item.is_object() || !item.contains(name) || item[name].is_null()) return {};

            auto path = javaString(item[name]);
            if (!path) throw std::runtime_error(std::string("Invalid texture ") + name);
            return blank(*path) ? nullptr : input.image(*path);
        };
        texture.normal = channel("normal");
        texture.specular = channel("specular");
        return texture;
    };

    std::vector<ModelTexture> declaredTextures;
    std::vector<std::string> declaredNames;
    for (auto const& item : textures) {
        declaredNames.push_back(textureRules::textureGroupName(texturePath(item)));
        if (!card) declaredTextures.push_back(readTexture(item, ""));
    }
    std::vector<std::string> mergedNames;
    auto groups = textureRules::mergeTextureGroups(declaredNames);
    for (auto const& group : groups) {
        mergedNames.push_back(group.name);
        if (!card) result.textures.push_back(std::move(declaredTextures[group.finalIndex]));
    }

    auto wantedValue = properties.value("default_texture", Json(""));
    if (!wantedValue.is_string() && !wantedValue.is_null())
        result.warnings.push_back("default_texture was not a string; normalized");
    auto wanted = javaString(wantedValue).value_or(std::string{});
    auto selection = textureRules::chooseDefaultTexture(mergedNames, wanted);
    if (selection.configured && !selection.configuredMatched)
        result.warnings.push_back("Default texture not found; using " + mergedNames.at(selection.index) + ": " + wanted);
    if (card) {
        auto const& group = groups.at(selection.index);
        result.textures.push_back(readTexture(textures.at(group.finalIndex), group.name));
    } else result.selectedTexture = selection.index;
    mark("textures_ms", sectionStarted);
    result.animations = Json::object();
    sectionStarted = std::chrono::steady_clock::now();
    auto animations = player.value("animation", Json::object());
    if (!animations.is_object() && !animations.is_null()) throw std::runtime_error("Invalid player animation file map");
    reserveObject(result.animations, animations.size());
    double animationNormalizeMs = 0, animationWaitMs = 0;
    for (auto const& [group, path] : animations.items()) {
        if (card && group != "main" && group != "extra") continue;
        if (path.is_null()) continue;
        auto name = javaString(path);
        if (!name) throw std::runtime_error("Invalid player animation file map");
        if (std::ranges::find(PlayerAnimationGroups, group) == std::end(PlayerAnimationGroups)) {

            if (!input.contains(*name))
                result.warnings.push_back("Unknown animation group " + group + " references a missing file: " + *name);
            continue;
        }
        auto parseStarted = std::chrono::steady_clock::now();
        Json document;
        if (auto found = pendingAnimationParses.find(group); found != pendingAnimationParses.end() && found->second.valid())
            document = found->second.get();
        else document = input.json(*name);
        auto parsedAt = std::chrono::steady_clock::now();
        animationWaitMs += std::chrono::duration<double, std::milli>(parsedAt - parseStarted).count();
        auto normalizeStarted = parsedAt;
        document = normalizeAnimationDocument(std::move(document), group, result.warnings);
        auto normalizedAt = std::chrono::steady_clock::now();
        animationNormalizeMs += std::chrono::duration<double, std::milli>(normalizedAt - normalizeStarted).count();
        result.animationCount += document.at("animations").size();
        result.animations[group] = std::move(document);
        if (group != "main" && group != "arm" && group != "fp_arm" && group != "extra")
            result.warnings.push_back("Java mod animation group not connected: " + group);
    }
    loadprofile::setValue("pack", "anim_parse_wait_ms", animationWaitMs);
    if (animationLaunchedAt.time_since_epoch().count() != 0)
        loadprofile::setValue("pack", "anim_parse_span_ms", std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - animationLaunchedAt).count());
    loadprofile::setValue("pack", "anim_file_normalize_ms", animationNormalizeMs);
    if (!result.animations.contains("main")) result.animations["main"] = {{"animations", Json::object()}};
    mark("animations_ms", sectionStarted);
    sectionStarted = std::chrono::steady_clock::now();
    auto controllerFiles = player.value("animation_controllers", Json::array());
    if (controllerFiles.is_null()) controllerFiles = Json::array();
    if (!controllerFiles.is_array()) throw std::runtime_error("Invalid animation controller file list");
    for (auto const& path : controllerFiles) {
        auto file = javaString(path);
        if (!file) throw std::runtime_error("Invalid animation controller file list");
        auto document = normalizeControllerDocument(input.json(*file), *file, result.warnings);

        for (auto const& [name, definition] : document.at("animation_controllers").items())
            result.controllers["animation_controllers"][name] = definition;
    }
    mark("controllers_ms", sectionStarted);
    result.controllers["ysm_legacy_molang"] = true;
    sectionStarted = std::chrono::steady_clock::now();
    auto readTargets = [&](ReplacedModelKind kind, char const* section, bool legacyArrow = false) {
        if (card) return;
        auto const& files = result.descriptor.at("files");
        auto entries = files.value(section, Json());
        if (entries.is_null()) return;
        Json list = Json::array();
        if (legacyArrow) list.push_back(entries);
        else if (entries.is_array()) list = std::move(entries);
        else if (entries.is_object()) {
            for (auto const& [id, entry] : entries.items()) {
                auto selected = entry;
                if (!selected.is_null()) {
                    if (!selected.is_object()) throw std::runtime_error("Invalid replaced model entry");
                    if (!selected.contains("match") || selected["match"].is_null()) selected["match"] = Json::array();
                    if (!selected["match"].is_array()) throw std::runtime_error("Invalid replaced model match list");
                    selected["match"].push_back(id);
                }
                list.push_back(std::move(selected));
            }
        } else throw std::runtime_error("Invalid replaced model list");
        if (list.size() > 512 || result.targets.size() + list.size() > 1024)
            throw std::runtime_error("Too many replaced model targets");
        std::size_t offset = 0;
        if (legacyArrow) {
            auto declared = files.value("projectiles", Json());
            if (declared.is_array() || declared.is_object()) offset = declared.size();
        }
        for (std::size_t i = 0; i < list.size(); ++i) {
            auto const& entry = list[i];
            if (entry.is_null()) continue;
            if (!entry.is_object()) throw std::runtime_error("Invalid replaced model entry");
            auto matches = entry.value("match", Json::array());
            if (legacyArrow && !entry.contains("match")) {
                matches = Json::array({"minecraft:arrow"});
                result.warnings.push_back("Legacy arrow without match uses minecraft:arrow");
            }
            if (matches.is_null() || (matches.is_array() && matches.empty())) continue;
            if (!matches.is_array() || matches.size() > 4096) throw std::runtime_error("Invalid replaced model match list");
            ReplacedModelTarget target;
            target.kind = kind;
            target.packedV3Geometry = input.packedV3();
            target.id = std::string(replacedModelKindName(kind)) + "/" + std::to_string(10000 + offset + i).substr(1);
            for (auto const& match : matches) {

                auto value = javaString(match);
                if (!value) throw std::runtime_error("Invalid replaced model match");
                target.matches.push_back(std::move(*value));
            }
            target.geometry = input.geometry(entry.at("model").get<std::string>());
            normalizeGeometry(target.geometry, result.warnings);
            validateGeometryInto(target.geometry, target.boneCount, target.cubeCount, &result.warnings);
            auto resource = [&](char const* name) {
                auto found = entry.find(name);
                if (found == entry.end() || found->is_null()) return std::string{};
                if (!found->is_string()) throw std::runtime_error(std::string("Invalid replaced model ") + name);
                auto value = found->get<std::string>();
                return blank(value) ? std::string{} : value;
            };
            if (auto path = resource("animation"); !path.empty())
                target.animations = normalizeAnimationDocument(input.json(path), target.id + "/animation", result.warnings);
            if (auto path = resource("controller"); !path.empty())
                target.controllers = normalizeControllerDocument(input.json(path), target.id + "/controller", result.warnings);
            target.controllers["ysm_legacy_molang"] = true;
            auto const& animations = target.animations.at("animations");
            auto const& controllers = target.controllers.at("animation_controllers");
            bool arrowEntry = kind == ReplacedModelKind::Vehicle && (animations.contains("air") || animations.contains("fire"))
                && std::all_of(target.matches.begin(), target.matches.end(), [](auto const& match) {
                    auto id = canonicalRegistryId(match);
                    return id == "minecraft:arrow" || id == "minecraft:spectral_arrow" || javaEntityId(id) == "minecraft:trident";
                })
                && controllers.empty();
            if (arrowEntry) {

                target.kind = ReplacedModelKind::Projectile;
                target.id = "projectile/" + std::to_string(11000 + i).substr(1);
                result.warnings.push_back("Recovered projectile from vehicle model entry: " + target.matches.front());
            }
            if (!entry.contains("texture"))
                throw std::runtime_error("Missing texture for " + target.id + " (" + target.matches.front() + ")");
            target.texture = readTexture(entry.at("texture"), "default");
            result.targets.push_back(std::move(target));
        }
    };
    readTargets(ReplacedModelKind::Projectile, "projectiles");
    readTargets(ReplacedModelKind::Projectile, "arrow", true);
    readTargets(ReplacedModelKind::Vehicle, "vehicles");
    auto hasPbr = [](ModelTexture const& t) { return t.normal || t.specular; };
    if (std::ranges::any_of(result.textures, hasPbr) || std::ranges::any_of(result.targets, hasPbr, &ReplacedModelTarget::texture)) {

        std::string propertiesText;
        if (input.contains("texture.properties")) {
            auto bytes = input.read("texture.properties");
            propertiesText.assign(bytes.begin(), bytes.end());
        }
        auto declaration = textureRules::parsePbrEncodingDeclaration(propertiesText);
        result.pbrEncoding = declaration.encoding;
        if (!declaration.declared)
            result.warnings.push_back("PBR encoding not declared; using oldPBR for Bedrock MER (texture.properties missing)");
        else if (declaration.unrecognizedVersion)
            result.warnings.push_back("Unrecognized PBR version " + declaration.declaredFormat + "; using labPBR 1.3 mapping");
    }
    mark("targets_ms", sectionStarted);
    sectionStarted = std::chrono::steady_clock::now();
    auto configuredFunctions = result.descriptor.at("files").value("function_path", Json());
    auto functionPath = javaString(configuredFunctions).value_or(std::string{});
    if (blank(functionPath)) functionPath = "functions";
    while (functionPath.ends_with('/') || functionPath.ends_with('\\')) functionPath.pop_back();
    std::replace(functionPath.begin(), functionPath.end(), '\\', '/');
    auto normalizedFunctions = utf8Path(safeRelative(functionPath)).lexically_normal().generic_u8string();
    functionPath.assign(reinterpret_cast<char const*>(normalizedFunctions.data()), normalizedFunctions.size());
    if (functionPath == ".") functionPath.clear();
    std::size_t functionBytes = 0;
    for (auto const& path : input.filesIn(functionPath, ".molang")) {
        auto bytes = input.read(path);
        functionBytes += bytes.size();
        if (functionBytes > 16 * 1024 * 1024) throw std::runtime_error("Molang function library budget exceeded");
        auto name = path.substr(functionPath.empty() ? 0 : functionPath.size() + 1);
        name.resize(name.size() - 7);
        if (result.functions.contains(name)) throw std::runtime_error("Duplicate Molang function file: " + name);
        result.functions[name] = std::string(bytes.begin(), bytes.end());
    }
    mark("functions_ms", sectionStarted);
    sectionStarted = std::chrono::steady_clock::now();
    auto readDecoration = [&](char const* key, std::string fallback = {}) -> std::shared_ptr<TextureImage const> {
        auto found = properties.find(key);
        try {
            if (found != properties.end() && found->is_string() && !blank(found->get_ref<std::string const&>()))
                fallback = found->get<std::string>();
            else if (!fallback.empty() && input.contains("textures/" + fallback))
                fallback = "textures/" + fallback;
            if (blank(fallback) || !input.contains(fallback)) return {};
            return input.image(fallback);
        }
        catch (std::exception const& error) { result.warnings.push_back(std::string(key) + ": " + error.what()); }
        return {};
    };
    auto readCardArtwork = [&] {
        result.previewBackground = readDecoration("gui_background", "gui/background.png");
        result.previewForeground = readDecoration("gui_foreground", "gui/foreground.png");
    };
    if (card) {
        if (purpose == LoadPurpose::CardWithArtwork) readCardArtwork();
        return result;
    }
    auto soundPath = [](Json const& section) {
        auto it = section.find("sound_path");
        if (it == section.end()) return std::string{};
        auto path = javaString(*it).value_or(std::string{});
        return path.find_first_not_of(" \t\r\n") == path.npos ? std::string{} : path;
    };
    auto folder = soundPath(result.descriptor.at("files"));
    if (folder.empty()) folder = soundPath(player);
    if (folder.empty()) folder = "sounds";
    auto normalized = utf8Path(safeRelative(folder)).lexically_normal().generic_u8string();
    folder.assign(reinterpret_cast<char const*>(normalized.data()), normalized.size());
    while (folder.ends_with('/')) folder.pop_back();
    if (folder == ".") folder.clear();
    std::map<std::string, std::shared_ptr<ModelAudio const>> byDigest;
    std::size_t decodedSoundBytes = 0;
    for (auto const& path : input.filesIn(folder, "")) {
        auto bytes = input.read(path);
        auto const& digest = input.digestOf(path);
        auto& clip = byDigest[digest];
        if (!clip) {
            std::optional<AudioInfo> info;
            try { info = inspectAudio(bytes); }
            catch (std::runtime_error const& error) {
                result.warnings.push_back("Skipped corrupt sound " + path + ": " + error.what());
                continue;
            }
            if (!info) { result.warnings.push_back("Unknown audio: " + path); continue; }
            auto audio = std::make_shared<ModelAudio>();
            audio->info = *info;
            audio->encodedSize = bytes.size();
            if (info->opus) (void)opusWaveSize(*info, MaxTotal);
            if (info->frames >= 5ull * info->rate) {

                if (!result.voiceSource) result.voiceSource = std::make_shared<std::filesystem::path>(std::filesystem::absolute(source));
                audio->readEncoded = [origin = result.voiceSource, path, digest, roomInput] {
                    Source reader(*origin, roomInput);
                    auto data = reader.read(path);
                    if (reader.digestOf(path) != digest) throw std::runtime_error("Model voice changed after import");
                    return data;
                };
            } else {
                audio->encoded = std::move(bytes);
                if (info->opus) {
                    auto budget = MaxTotal - decodedSoundBytes;
                    (void)opusWaveSize(*info, budget);
                    try { audio->wave = decodeOpusWave(*audio, budget); }
                    catch (std::runtime_error const& error) {
                        result.warnings.push_back("Skipped corrupt sound " + path + ": " + error.what());
                        continue;
                    }
                    decodedSoundBytes += audio->wave.size();
                }
            }
            clip = std::move(audio);
        }
        auto name = path.substr(folder.empty() ? 0 : folder.size()+1);
        auto dot = name.find_last_of("/.");
        if (dot != name.npos && name[dot] == '.') name.resize(dot);
        if (!result.sounds.emplace(name, clip).second) throw std::runtime_error("Duplicate raw sound name: " + name);
    }
    result.localContentKey = input.localContentKey();
    mark("sounds_ms", sectionStarted);
    sectionStarted = std::chrono::steady_clock::now();

    readCardArtwork();

    for (auto const& author : result.descriptor.at("metadata").value("authors", Json::array())) {
        std::shared_ptr<TextureImage const> avatar;
        if (author.is_object()) {
            auto path = author.find("avatar");
            if (path != author.end() && path->is_string() && !blank(path->get_ref<std::string const&>())) {
                try {
                    auto const& name = path->get_ref<std::string const&>();
                    if (input.contains(name)) avatar = input.image(name);
                }
                catch (std::exception const& error) { result.warnings.push_back(std::string("author avatar: ") + error.what()); }
            }
        }
        result.authorAvatars.push_back(std::move(avatar));
    }
    result.thumbnail = readDecoration("thumbnail");
    result.icon = readDecoration("icon");
    mark("decorations_ms", sectionStarted);
    sectionStarted = std::chrono::steady_clock::now();

    result.languages = readModelLanguages(input, result.descriptor, &result.warnings);
    mark("languages_ms", sectionStarted);
    sectionStarted = std::chrono::steady_clock::now();
    auto visualScanStarted = std::chrono::steady_clock::now();
    auto visualCalls = [&](auto&& self, Json const& value) -> void {
        if (result.boneTransparency) return;
        if (value.is_string()) {

            auto const& text = value.get_ref<std::string const&>();
            if (text.find("ysm.bone_") == std::string::npos) return;
            try {
                MolangProgram program(text, MolangDialect::Legacy);
                result.individualBoneMaterials |= program.hasBoneVisualActions();
                result.boneTransparency = program.hasBoneTransparency();
            } catch (std::exception const&) {   }
        }
        if (value.is_structured()) for (auto const& item : value) self(self, item);
    };
    for (auto const* file : {&result.animations, &result.controllers, &result.functions})
        visualCalls(visualCalls, *file);
    for (auto const* geometry : {&result.mainGeometry, &result.armGeometry})
        for (auto const& bone : geometry->at("minecraft:geometry").at(0).at("bones"))
            if (bone.at("name").get<std::string>().starts_with("ysmGlow")) result.individualBoneMaterials = true;
    for (auto& target : result.targets) {
        auto inspect = [&](auto&& self, Json const& value) -> void {
            if (value.is_string()) try {
                auto const& text = value.get_ref<std::string const&>();
                if (text.find("ysm.bone_") == std::string::npos) return;
                MolangProgram program(text, MolangDialect::Legacy);
                target.individualBoneMaterials |= program.hasBoneVisualActions();
                target.boneTransparency |= program.hasBoneTransparency();
            } catch (std::exception const&) {   }
            if (value.is_structured()) for (auto const& item : value) self(self, item);
        };
        for (auto const* value : {&target.animations, &target.controllers, &result.functions}) inspect(inspect, *value);
        for (auto const& bone : target.geometry.at("minecraft:geometry").at(0).at("bones"))
            target.individualBoneMaterials |= bone.at("name").get<std::string>().starts_with("ysmGlow");
    }
    mark("visual_scan_ms", visualScanStarted);
    auto hashStarted = std::chrono::steady_clock::now();
    result.geometryHash = result.hashRenderGeometry();
    mark("render_geometry_hash_ms", hashStarted);
    mark("audit_ms", sectionStarted);
    loadprofile::setValue("pack", "source_bytes", static_cast<double>(input.totalBytes()));
    if (directoryMembers) input.recordDirectoryMembers(*directoryMembers);
    mark("total_ms", totalStarted);
    return result;
}

Json ModelPack::bodyAnimations() const {
    Json result = Json::object();

    for (auto const& [key, value] : animations.at("main").items()) {
        if (key == "animations") result[key] = Json::object();
        else result[key] = value;
    }
    result["ysm_merge_multiline_expr"] = descriptor.at("properties").value("merge_multiline_expr", false);
    result["ysm_legacy_molang"] = true;
    if (legacyOriginVersion)
        result["ysm_binary_container_version"] = descriptor.value("ysm_binary_container_version", 0u);
    result["ysm_origin_version"] = legacyOriginVersion ? Json(*legacyOriginVersion)
        : Json(descriptor.at("properties").value("originVer", ""));
    result["ysm_functions"] = functions;
    auto& body = result["animations"];

    std::size_t clipCount = 0;
    for (std::string_view group : PlayerAnimationGroups) {
        if (group == "fp_arm") continue;
        auto document = animations.find(group);
        if (document == animations.end()) continue;
        clipCount += document->at("animations").size();
    }
    reserveObject(body, clipCount + 512);
    for (std::string_view group : PlayerAnimationGroups) {
        if (group == "fp_arm") continue;
        auto document = animations.find(group);
        if (document == animations.end()) continue;
        for (auto const& [name, clip] : document->at("animations").items()) body[name] = clip;
    }
    return withDefaultAnimations(std::move(result), false, mainGeometry);
}
Json ModelPack::firstPersonAnimations() const {
    auto result = animations.value("fp_arm", Json{{"animations", Json::object()}});
    result["ysm_merge_multiline_expr"] = descriptor.at("properties").value("merge_multiline_expr", false);
    result["ysm_legacy_molang"] = true;
    result["ysm_origin_version"] = descriptor.at("properties").value("originVer", "");
    result["ysm_functions"] = functions;
    return withDefaultAnimations(std::move(result), true);
}

Json ModelPack::renderGeometry() const {
    auto result = mainGeometry;
    auto& bones = result.at("minecraft:geometry").at(0).at("bones");
    std::set<std::string> names;
    for (auto const& bone : bones) names.insert(bone.at("name").get<std::string>());
    std::string root = "__ysm_bedrock_scale_root";
    while (names.contains(root)) root += "_";
    for (auto& bone : bones) if (!bone.contains("parent")) bone["parent"] = root;
    bones.push_back(Json{{"name", root}, {"pivot", {0, 0, 0}}});
    return result;
}

struct HashOutput final : nlohmann::detail::output_adapter_protocol<char> {
    std::uint64_t hash;
    explicit HashOutput(std::uint64_t seed) : hash(seed) {}
    void write_character(char c) override {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    void write_characters(char const* text, std::size_t length) override {
        for (std::size_t index = 0; index < length; ++index) write_character(text[index]);
    }
};
std::uint64_t hashSerialized(Json const& document, std::uint64_t seed) {
    auto protocol = std::make_shared<HashOutput>(seed);
    nlohmann::detail::serializer<Json> writer(protocol, ' ', nlohmann::detail::error_handler_t::strict);
    writer.dump(document, false, false, 0);
    return protocol->hash;
}

std::uint64_t ModelPack::hashRenderGeometry() {

    std::uint64_t hash = 14695981039346656037ull;
    auto& bones = mainGeometry.at("minecraft:geometry").at(0).at("bones");
    std::set<std::string> names;
    for (auto const& bone : bones) names.insert(bone.at("name").get<std::string>());
    std::string root = "__ysm_bedrock_scale_root";
    while (names.contains(root)) root += "_";
    std::vector<std::size_t> patched;
    for (std::size_t index = 0; index < bones.size(); ++index) {
        if (bones[index].contains("parent")) continue;
        bones[index]["parent"] = root;
        patched.push_back(index);
    }
    bones.push_back(Json{{"name", root}, {"pivot", {0, 0, 0}}});
    auto restore = [&] {
        bones.erase(bones.end() - 1);
        for (auto index : patched) bones[index].erase("parent");
    };
    try {
        hash = hashSerialized(mainGeometry, hash);
        hash = hashSerialized(armGeometry, hash);
    } catch (...) {
        restore();
        throw;
    }
    restore();
    return hash;
}

std::string ModelPack::renderKey() const {

    auto hash = geometryHash;
    for (unsigned char byte : currentTexture().uv->encoded) { hash ^= byte; hash *= 1099511628211ull; }
    if (currentTexture().normal || currentTexture().specular) {
        auto mix = [&](unsigned char byte) { hash ^= byte; hash *= 1099511628211ull; };
        mix(static_cast<unsigned char>(pbrEncoding));
        for (auto const& image : {currentTexture().normal, currentTexture().specular}) {
            auto length = image ? static_cast<uint64_t>(image->encoded.size()) : 0;
            for (unsigned shift = 0; shift < 64; shift += 8) mix(static_cast<unsigned char>(length >> shift));
            if (image) for (auto byte : image->encoded) mix(byte);
        }
    }
    return (legacyOriginVersion ? "v9_" : "v8_") + std::to_string(hash)
        + (individualBoneMaterials ? "_vis" : "") + (boneTransparency ? "_opacity" : "");
}

Json ModelPack::summary() const {
    auto images = Json::array();
    auto image = [](std::shared_ptr<TextureImage const> const& data) -> Json {
        if (!data) return nullptr;
        return {{"path", data->path}, {"width", data->width}, {"height", data->height},
            {"encoded_bytes", data->encoded.size()}, {"rgba_bytes", data->rgba.size()}, {"format", data->format}};
    };
    for (auto const& texture : textures) {
        Json variant = {{"name", texture.name}, {"uv", image(texture.uv)},
            {"normal", image(texture.normal)}, {"specular", image(texture.specular)}};
        if (texture.normal) variant["normal"]["bedrock_first_pixel"] =
            convertPbrTexel(texture.normal->rgba.data(), pbrEncoding, PbrLayer::Normal);
        if (texture.specular) variant["specular"]["mers_first_pixel"] =
            convertPbrTexel(texture.specular->rgba.data(), pbrEncoding, PbrLayer::Material);
        images.push_back(std::move(variant));
    }
    Json audio = Json::object();
    for (auto const& [name, clip] : sounds) {
        auto const& info = clip->info;
        audio[name] = {{"codec", info.opus ? "opus" : "vorbis"}, {"channels", info.channels},
            {"sample_rate", info.rate}, {"frames", info.frames}, {"pre_skip", info.preSkip},
            {"output_gain", info.gain}, {"encoded_bytes", clip->encodedSize}, {"resident_encoded_bytes", clip->encoded.size()},
            {"decoded_wave_bytes", clip->wave.size()}, {"deferred", bool(clip->readEncoded)}};
    }
    auto replacements = Json::array();
    for (auto const& target : targets) replacements.push_back(target.summary());
    return Json{{"name", descriptor.value("metadata", Json::object()).value("name", "Unnamed")}, {"sounds", std::move(audio)},
        {"replaced_targets", std::move(replacements)},
        {"spec", 2}, {"width_scale", widthScale}, {"height_scale", heightScale},
        {"main_bones", boneCount}, {"main_cubes", cubeCount}, {"main_faces", faceCount},
        {"render_layers_first", descriptor.value("properties", Json::object()).value("render_layers_first", false)},
        {"thumbnail", image(thumbnail)}, {"icon", image(icon)},
        {"animation_clips", animationCount}, {"animation_controllers", controllers.at("animation_controllers").size()}, {"functions", functions.size()},
        {"texture_bytes", currentTexture().uv->encoded.size()}, {"texture_count", textures.size()},
        {"selected_texture", currentTexture().name}, {"textures", std::move(images)}, {"render_key", renderKey()},
        {"local_content_key", localContentKey},
        {"pbr_encoding", pbrEncoding == PbrEncoding::LabPbr13 ? "lab-pbr/1.3" : "oldPBR"},
        {"individual_bone_materials", individualBoneMaterials},
        {"warnings", warnings}};
}
bool ModelPack::selectTexture(std::string const& name) {
    for (std::size_t i = 0; i < textures.size(); ++i) if (textures[i].name == name) { selectedTexture = i; return true; }
    return false;
}
}
