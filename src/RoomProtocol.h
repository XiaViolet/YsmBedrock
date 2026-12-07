#pragma once
#include "ModelRelay.h"
#include <memory>
#include <set>

namespace ysm {

struct RoomWire {
    std::string peer;
    std::vector<unsigned char> bytes;
    bool control = true;
    std::string assetKey, assetDigest;
    std::size_t modelBytes{};
};
enum class RoomPriority { Visible, Current, Selected, Background };
struct RoomRules {
    bool autoReceiveCurrent = true;
    std::set<std::string> deniedKeys;
    bool sharedOnly = false;
    static constexpr int defaultBytesPerSecond = 1024 * 1024;
    std::size_t bytesPerSecond = defaultBytesPerSecond;
    std::set<std::string> sessionDenied;
};
struct RoomFiles {
    std::function<bool(RelayAsset const&)> has;
    std::function<std::vector<unsigned char>(RelayAsset const&, std::size_t, std::size_t)> read;
    std::function<void(RelayAsset const&, std::size_t, std::span<unsigned char const>)> append;
    std::function<void(RelayAsset const&)> finish;
    std::function<void(RelayAsset const&)> cancel;

    std::function<int(RelayAsset const&)> pollFinish;
    std::function<void(RelayAsset const&)> pause;
    std::function<bool(RelayAsset const&)> reserve;
};
struct RoomProgress {
    std::size_t received{}, total{}, upstream{};
    std::uint64_t bytesPerSecond{}, upstreamBytesPerSecond{};
};
struct RoomPeerRate {std::uint64_t upload{},download{};};
using RoomPeerRates=std::map<std::string,RoomPeerRate>;
struct RoomDisplay {
    std::string stream, stage;
    bool operator==(RoomDisplay const&) const = default;
};
using RoomDisplays = std::map<std::string,RoomDisplay>;
struct RoomOffer { std::string peer; RelayAsset asset; };
class RoomProtocol {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    static constexpr std::size_t chunkSize = 16 * 1024, maxWire = 64 * 1024;

    RoomProtocol(bool host, std::string self, std::string freshToken, RoomFiles files);
    ~RoomProtocol();
    RoomProtocol(RoomProtocol const&) = delete;

    void joined(std::string const& confirmedPeer);
    void left(std::string const& confirmedPeer);
    void receive(std::string const& confirmedPeer, std::span<unsigned char const> bytes, std::uint64_t nowMs);
    std::vector<RoomWire> tick(std::uint64_t nowMs);
    void setRules(RoomRules rules);

    void share(std::vector<RelayAsset> assets);
    std::vector<RoomOffer> offers() const;

    std::map<std::string,std::string> deniedModels() const;
    bool acceptOffer(std::string const& peer, std::string const& contentKey);

    void publish(std::optional<RelayAsset> asset, RelayPose pose);
    void serverArrow(std::string const& shooter,std::int64_t entity,bool crossbow);
    void setVisible(std::set<std::string> peerIds);
    void select(std::string contentKey);
    void retry(std::string const& subject, std::string const& stream);
    bool canRetryUpload() const;
    void retryUpload();
    std::map<std::string,RoomProgress> progress() const;
    std::uint64_t downloadBytesPerSecond() const;

    void updateRates(std::map<std::string,std::uint64_t> const& downToPeer,std::uint64_t ownUpload,std::uint64_t nowMs);
    RoomPeerRates peerRates() const;
    void reportDisplays(RoomDisplays const& displays);
    std::map<std::string,RoomDisplays> observers() const;
    RelayFrame const& frame() const;
    RoomPriority priority(std::string const& contentKey) const;

    std::map<std::string,std::string> const& statuses() const;

    std::map<std::string,std::string> const& peerStates() const;
    bool maySendChunk(std::string const& peer,std::string const& key,std::string const& digest) const;
    std::string const& session() const;
    bool connected() const;
};
}
