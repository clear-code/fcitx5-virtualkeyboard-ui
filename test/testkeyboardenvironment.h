/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef VIRTUALKEYBOARD_TEST_ENVIRONMENT_H
#define VIRTUALKEYBOARD_TEST_ENVIRONMENT_H
#include <fcitx-utils/log.h>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Construct before any Instance/StandardPath::global(). One environment per
// process: global path caches intentionally cannot be reset between cases.
class KeyboardTestEnvironment {
public:
    KeyboardTestEnvironment() {
        char pattern[] = "/tmp/opencode/keyboard-connection.XXXXXX";
        const char *directory = ::mkdtemp(pattern);
        FCITX_ASSERT(directory);
        root = directory;
        for (const auto *name : {"HOME", "XDG_CONFIG_HOME", "XDG_CONFIG_DIRS",
                 "XDG_DATA_HOME", "XDG_DATA_DIRS", "FCITX_CONFIG_HOME", "FCITX_CONFIG_DIRS",
                 "FCITX_DATA_HOME", "FCITX_DATA_DIRS", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR",
                 "FCITX_ADDON_DIRS", "TMPDIR"}) {
            const auto path = root + "/" + name;
            std::filesystem::create_directories(path);
            set(name, path);
        }
        set("SKIP_FCITX_PATH", "1");
        set("SKIP_FCITX_USER_PATH", "0");
    }
    ~KeyboardTestEnvironment() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
        FCITX_ASSERT(!error);
        for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) {
            if (it->second) ::setenv(it->first.c_str(), it->second->c_str(), 1);
            else ::unsetenv(it->first.c_str());
        }
    }
    std::string data() const { return root + "/FCITX_DATA_HOME"; }
    std::string root;
private:
    void set(const std::string &name, const std::string &value) {
        const char *old = std::getenv(name.c_str());
        saved_.push_back({name, old ? std::optional<std::string>(old) : std::nullopt});
        FCITX_ASSERT(::setenv(name.c_str(), value.c_str(), 1) == 0);
    }
    std::vector<std::pair<std::string, std::optional<std::string>>> saved_;
};
#endif
