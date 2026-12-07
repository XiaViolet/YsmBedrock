#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace ysm {
inline constexpr std::string_view roamingPrefix = "variable.roaming.";
enum class RoamingRole { Producer, Consumer };
enum class RoamingLimit { WireCompatible, LocalOnly };
using RoamingPayload = std::map<std::string, float>;

class MolangRoamingState {
    std::set<std::string> layout;
    RoamingRole ownerRole;
    RoamingLimit ownerLimit;
    RoamingPayload values;
    std::set<std::string> dirty;
    void requireRole(RoamingRole role) const;
    void validate(RoamingPayload const& payload) const;
public:
    MolangRoamingState(std::set<std::string> fields, RoamingRole role, RoamingLimit limit = RoamingLimit::WireCompatible);
    static void validateLayout(std::set<std::string> const& fields, RoamingLimit limit = RoamingLimit::WireCompatible);
    std::set<std::string> const& fields() const { return layout; }
    RoamingRole role() const { return ownerRole; }
    RoamingLimit limit() const { return ownerLimit; }
    RoamingPayload const& namedValues() const { return values; }
    float read(std::string const& name) const;
    void write(std::string const& name, float value);
    bool hasDelta() const;
    RoamingPayload snapshot() const;

    void initializeProducer(RoamingPayload const& payload);
    RoamingPayload full();
    RoamingPayload delta();
    void applyFull(RoamingPayload const& payload);
    void applyPatch(RoamingPayload const& payload);
    static void validateNamedPayload(RoamingPayload const& payload, RoamingLimit limit = RoamingLimit::WireCompatible);
};

void connectRoamingArm(MolangRoamingState const& body, MolangRoamingState& arm);
std::optional<RoamingPayload> projectRoamingArm(MolangRoamingState& body, MolangRoamingState& arm);
}
