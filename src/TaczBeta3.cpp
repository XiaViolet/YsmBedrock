#include <windows.h>
#include <string>
#include <string_view>

// Keep the incompatible beta.3 value types distinct from the beta.2 SDK types.
#define tacz ysm_tacz_beta3_sdk
#include <tacz/api/TimelessAPI.h>
#undef tacz

namespace ysm::tacz {
std::string readBeta3GunType(FARPROC lookup, std::string_view id) {
    namespace api = ysm_tacz_beta3_sdk::api;
    auto location = api::ResourceLocation::parse(id);
    if (!location) return {};
    auto getIndex = reinterpret_cast<decltype(&api::TimelessAPI::getCommonGunIndex)>(lookup);
    auto index = getIndex(*location);
    return index ? std::move(index->type) : std::string{};
}
}
