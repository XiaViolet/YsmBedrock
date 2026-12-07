#pragma once

#include "ModPaths.h"
#include "ModelTypes.h"
#include "ll/api/mod/NativeMod.h"
#include <filesystem>
#include <fstream>
#include <functional>
#include <string_view>
#include <utility>

namespace ysm::report {

struct WarningChannel {
    std::filesystem::path root;
    std::function<void(std::string_view)> log;
};
inline WarningChannel& warningChannel() {
    static WarningChannel channel;
    return channel;
}

class Writer {
public:
    explicit Writer(std::filesystem::path modDir = {}) : root(std::move(modDir)) {}

    void attach(std::filesystem::path modDir) {
        root = std::move(modDir);
        auto& channel = warningChannel();
        channel.root = root;
        if (auto mod = ll::mod::NativeMod::current())
            channel.log = [logger = &mod->getLogger()](std::string_view line) { logger->warn("{}", line); };
    }
    bool ready() const { return !root.empty(); }

    bool write(std::string_view name, Json const& value) const {
        if (!ready()) return false;

        std::string const text = value.dump(2, ' ', false, Json::error_handler_t::replace);
        auto directory = paths::diagnostics(root);
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        std::ofstream out(directory / name, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << text;
        return static_cast<bool>(out);
    }

private:
    std::filesystem::path root;
};
}
