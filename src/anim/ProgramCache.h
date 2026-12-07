#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace ysm::anim {

struct ProgramFingerprint {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    bool operator==(ProgramFingerprint const&) const = default;
};

struct ProgramFingerprintHash {
    std::size_t operator()(ProgramFingerprint const& value) const noexcept {

        return static_cast<std::size_t>(value.low ^ (value.high + 0x9e3779b97f4a7c15ULL
            + (value.low << 6) + (value.low >> 2)));
    }
};

namespace detail {

struct HashStream {
    std::uint64_t low = 0xcbf29ce484222325ULL;
    std::uint64_t high = 0x9e3779b97f4a7c15ULL;

    void tag(std::uint8_t value) noexcept {
        low = (low ^ (static_cast<std::uint64_t>(value) + 0x9e3779b97f4a7c15ULL)) * 0x100000001b3ULL;
        high = (high + value) * 0xbf58476d1ce4e5b9ULL;
        high = (high << 27) | (high >> 37);
    }
    void word(std::uint64_t value) noexcept {
        low = (low ^ value) * 0x100000001b3ULL;
        high = (high + value) * 0xbf58476d1ce4e5b9ULL;
        high = (high << 29) | (high >> 35);
    }
    void number(std::uint64_t value) noexcept {
        low = (low ^ ~value) * 0x100000001b3ULL;
        high = (high + ~value) * 0x94d049bb133111ebULL;
        high = (high << 31) | (high >> 33);
    }
    void bytes(std::string_view text) noexcept {
        std::size_t index = 0;
        std::size_t const size = text.size();
        for (; index + 8 <= size; index += 8) {
            std::uint64_t chunk = 0;
            std::memcpy(&chunk, text.data() + index, sizeof(chunk));
            word(chunk);
        }
        if (index < size) {
            std::uint64_t tail = 0;
            std::memcpy(&tail, text.data() + index, size - index);
            word(tail ^ (static_cast<std::uint64_t>(size - index) << 56));
        }
        number(size);
    }
    ProgramFingerprint finish() const noexcept {

        auto mix = [](std::uint64_t value) {
            value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
            value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
            return value ^ (value >> 31);
        };
        return {mix(low), mix(high ^ low)};
    }
};

enum NodeTag : std::uint8_t {
    TagNull = 1, TagFalse = 2, TagTrue = 3, TagInteger = 4, TagUnsigned = 5,
    TagFloat = 6, TagString = 7, TagArray = 8, TagObject = 9, TagOther = 10,
};

template<class Json>
void hashJson(HashStream& stream, Json const& value) {
    switch (value.type()) {
        case Json::value_t::null:
            stream.tag(TagNull);
            return;
        case Json::value_t::boolean:
            stream.tag(value.template get<bool>() ? TagTrue : TagFalse);
            return;
        case Json::value_t::number_unsigned:
            stream.tag(TagUnsigned);
            stream.number(value.template get<std::uint64_t>());
            return;
        case Json::value_t::number_integer:
            stream.tag(TagInteger);
            stream.number(static_cast<std::uint64_t>(value.template get<std::int64_t>()));
            return;
        case Json::value_t::number_float: {
            stream.tag(TagFloat);
            double number = value.template get<double>();

            if (number == 0) number = 0;
            stream.number(std::bit_cast<std::uint64_t>(number));
            return;
        }
        case Json::value_t::string: {
            stream.tag(TagString);
            auto const& text = value.template get_ref<std::string const&>();
            stream.bytes(text);
            return;
        }
        case Json::value_t::array: {
            stream.tag(TagArray);
            stream.number(value.size());
            for (auto const& element : value) hashJson(stream, element);
            return;
        }
        case Json::value_t::object: {
            stream.tag(TagObject);
            stream.number(value.size());
            for (auto const& [key, element] : value.items()) {
                stream.bytes(key);
                hashJson(stream, element);
            }
            return;
        }
        default:
            stream.tag(TagOther);
            return;
    }
}
}

template<class Json>
ProgramFingerprint programFingerprint(Json const& document, Json const& geometry) {
    detail::HashStream stream;
    detail::hashJson(stream, document);
    detail::hashJson(stream, geometry);
    return stream.finish();
}

class ProgramCache {
    using Entry = std::weak_ptr<void const>;
    using Table = std::unordered_map<ProgramFingerprint, Entry, ProgramFingerprintHash>;

    static constexpr std::size_t SweepThreshold = 64;

    static std::mutex& mutex() {
        static std::mutex instance;
        return instance;
    }
    static Table& table() {
        static Table instance;
        return instance;
    }
    static std::uint64_t& hits() {
        static std::uint64_t instance = 0;
        return instance;
    }
    static std::uint64_t& misses() {
        static std::uint64_t instance = 0;
        return instance;
    }
    static void sweep(Table& entries) {
        if (entries.size() < SweepThreshold) return;
        for (auto it = entries.begin(); it != entries.end();) {
            if (it->second.expired()) it = entries.erase(it);
            else ++it;
        }
    }

public:
    struct Stats {
        std::uint64_t hits = 0;
        std::uint64_t misses = 0;
        std::size_t entries = 0;
    };

    static bool enabled() { return true; }
    static Stats stats() {
        std::scoped_lock lock(mutex());
        return {hits(), misses(), table().size()};
    }

    static void clear() {
        std::scoped_lock lock(mutex());
        table().clear();
        hits() = 0;
        misses() = 0;
    }

    template<class T, class Factory>
    static std::shared_ptr<T const> acquire(ProgramFingerprint const& key, Factory&& factory) {
        {
            std::scoped_lock lock(mutex());
            auto& entries = table();
            if (auto found = entries.find(key); found != entries.end()) {
                if (auto value = found->second.lock()) {
                    ++hits();
                    return std::static_pointer_cast<T const>(value);
                }
                entries.erase(found);
            }
        }
        ++misses();

        std::shared_ptr<T const> created = factory();
        {
            std::scoped_lock lock(mutex());
            auto& entries = table();
            if (auto found = entries.find(key); found != entries.end()) {
                if (auto value = found->second.lock()) {
                    ++hits();
                    return std::static_pointer_cast<T const>(value);
                }
                found->second = created;
            } else {
                entries.emplace(key, created);
            }
            sweep(entries);
        }
        return created;
    }
};

}
