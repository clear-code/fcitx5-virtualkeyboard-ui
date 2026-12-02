/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboardselection.h"
#include <fcitx-utils/log.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

using fcitx::InputMethodGroupItem;
using fcitx::RawConfig;
using fcitx::StandardPath;
using namespace fcitx::virtualkeyboardui;
namespace fs = std::filesystem;

namespace {

class Environment {
public:
    void set(const std::string &name, const std::string &value) {
        const char *old = std::getenv(name.c_str());
        saved_.push_back({name, old ? std::optional<std::string>(old) : std::nullopt});
        FCITX_ASSERT(::setenv(name.c_str(), value.c_str(), 1) == 0);
    }
    ~Environment() {
        for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) {
            if (it->second) ::setenv(it->first.c_str(), it->second->c_str(), 1);
            else ::unsetenv(it->first.c_str());
        }
    }
private:
    std::vector<std::pair<std::string, std::optional<std::string>>> saved_;
};

class Tree {
public:
    Tree() {
        char pattern[] = "/tmp/opencode/keyboard-selection.XXXXXX";
        auto *path = ::mkdtemp(pattern);
        FCITX_ASSERT(path);
        root = path;
        user = root + "/user";
        system = root + "/system";
        second = root + "/second";
        for (const auto &name : {"HOME", "XDG_CONFIG_HOME", "XDG_CONFIG_DIRS",
                 "XDG_DATA_HOME", "XDG_DATA_DIRS", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR",
                 "FCITX_CONFIG_HOME", "FCITX_CONFIG_DIRS", "FCITX_ADDON_DIRS", "TMPDIR"}) {
            const auto directory = root + "/" + name;
            fs::create_directories(directory);
            environment_.set(name, directory);
        }
        for (const auto &directory : {user, system, second}) fs::create_directories(directory);
        environment_.set("FCITX_DATA_HOME", user);
        environment_.set("FCITX_DATA_DIRS", system + ":" + second);
    }
    ~Tree() {
        // Only this mkdtemp-owned tree is removed, never a host/prefix directory.
        std::error_code error;
        fs::remove_all(root, error);
        FCITX_ASSERT(!error);
    }
    void write(const std::string &path, const std::string &contents) {
        FCITX_ASSERT(path.compare(0, root.size() + 1, root + "/") == 0);
        fs::create_directories(fs::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(contents.data(), contents.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    std::string json(const std::string &base, const std::string &name = "layout.json") {
        const auto path = base + "/virtualkeyboardui/" + name;
        write(path, "deliberately NOT JSON\n");
        return path;
    }
    void config(const std::string &base, const std::string &contents) {
        write(base + "/virtualkeyboardui/layouts.conf", contents);
    }
    std::string root, user, system, second;
private:
    Environment environment_;
};

InputMethodGroupItem im(const std::string &name, const std::string &layout = {}) {
    InputMethodGroupItem item(name);
    item.setLayout(layout);
    return item;
}

RawConfig binding(const std::string &name = "anthy", const std::string &layout = "layout.json") {
    RawConfig config;
    config.setValueByPath("Group/Name", name);
    config.setValueByPath("Group/Layout", layout);
    return config;
}

bool issue(const std::vector<LayoutDiagnostic> &diagnostics, LayoutIssue expected) {
    return std::any_of(diagnostics.begin(), diagnostics.end(),
        [=](const LayoutDiagnostic &diagnostic) { return diagnostic.issue == expected; });
}

void empty(const LayoutCandidates &result) {
    FCITX_ASSERT(result.groupSettings.empty() && result.explicitLayouts.empty());
}

void candidate(const LayoutCandidate &actual, const std::string &name,
               const std::string &path) {
    FCITX_ASSERT(actual.groupName == "Group");
    FCITX_ASSERT(actual.inputMethodName == name);
    FCITX_ASSERT(actual.canonicalPath == fs::canonical(path).string());
}

int cases = 0;
template <typename Test>
void test(Test body) {
    Tree tree; // Environment set BEFORE every StandardPath construction.
    StandardPath paths(true, false); // Exclude compiled-in Fcitx prefix.
    FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) == tree.user);
    FCITX_ASSERT((paths.directories(StandardPath::Type::PkgData) ==
                  std::vector<std::string>{tree.system, tree.second}));
    size_t directories = 0;
    paths.scanDirectories(StandardPath::Type::PkgData, [&](const std::string &path, bool user) {
        FCITX_ASSERT(path.compare(0, tree.root.size() + 1, tree.root + "/") == 0);
        FCITX_ASSERT(user == (directories == 0));
        ++directories;
        return true;
    });
    FCITX_ASSERT(directories == 3);
    body(tree, paths);
    ++cases;
}

} // namespace

int main() {
    test([](auto &, const auto &paths) {
        auto config = readLayoutConfiguration(paths);
        FCITX_ASSERT(config.sourcePath.empty());
        FCITX_ASSERT(issue(config.diagnostics, LayoutIssue::ConfigMissing));
        auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy")});
        empty(result);
        FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::GroupMissing));
    });
    test([](auto &tree, const auto &paths) {
        tree.write(tree.user + "/addon/virtualkeyboardui.conf", "[Group]\nName=anthy\nLayout=layout.json\n");
        tree.json(tree.user);
        auto config = readLayoutConfiguration(paths);
        FCITX_ASSERT(issue(config.diagnostics, LayoutIssue::ConfigMissing));
        empty(collectLayoutCandidates(config.config, paths, "Group", {im("anthy")}));
    });
    test([](auto &tree, const auto &paths) {
        tree.config(tree.system, "[Group]\nName=anthy\nLayout=layout.json\n");
        const auto path = tree.json(tree.system);
        auto config = readLayoutConfiguration(paths);
        FCITX_ASSERT(config.diagnostics.empty());
        FCITX_ASSERT(config.sourcePath == tree.system + "/virtualkeyboardui/layouts.conf");
        auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy")});
        FCITX_ASSERT(result.groupSettings.size() == 1 && result.diagnostics.empty());
        candidate(result.groupSettings[0], "anthy", path);
    });
    // User file wins as a whole: no merging of missing system sections.
    test([](auto &tree, const auto &paths) {
        tree.config(tree.system, "[Group]\nName=anthy\nLayout=system.json\n");
        tree.config(tree.user, "[Other]\nName=anthy\nLayout=user.json\n");
        tree.json(tree.system, "system.json");
        auto config = readLayoutConfiguration(paths);
        FCITX_ASSERT(config.sourcePath == tree.user + "/virtualkeyboardui/layouts.conf");
        auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy")});
        empty(result);
        FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::GroupMissing));
    });
    for (const std::string contents : {"", "not an ini binding\n", "[Group]\nName=anthy\n"}) {
        test([&](auto &tree, const auto &paths) {
            tree.config(tree.system, "[Group]\nName=anthy\nLayout=layout.json\n");
            tree.config(tree.user, contents);
            tree.json(tree.system);
            auto config = readLayoutConfiguration(paths);
            FCITX_ASSERT(config.sourcePath == tree.user + "/virtualkeyboardui/layouts.conf");
            auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy")});
            empty(result);
            FCITX_ASSERT(!result.diagnostics.empty());
        });
    }
    test([](auto &tree, const auto &paths) {
        tree.config(tree.system, "[Group]\nName=anthy\nLayout=layout.json\n");
        tree.config(tree.user, std::string("[Group]\nName=anthy\0suffix\n", 25));
        auto config = readLayoutConfiguration(paths);
        FCITX_ASSERT(issue(config.diagnostics, LayoutIssue::ConfigContainsNul));
        empty(collectLayoutCandidates(config.config, paths, "Group", {im("anthy")}));
    });
    for (bool fifo : {false, true}) {
        test([=](auto &tree, const auto &paths) {
            tree.config(tree.system, "[Group]\nName=anthy\nLayout=layout.json\n");
            fs::create_directories(tree.user + "/virtualkeyboardui");
            const auto path = tree.user + "/virtualkeyboardui/layouts.conf";
            if (fifo) FCITX_ASSERT(::mkfifo(path.c_str(), 0600) == 0);
            else fs::create_directory(path);
            auto config = readLayoutConfiguration(paths);
            FCITX_ASSERT(issue(config.diagnostics, LayoutIssue::ConfigNotRegular));
            FCITX_ASSERT(config.sourcePath == path);
        });
    }
    test([](auto &tree, const auto &paths) {
        tree.config(tree.system, "[Group]\nName=anthy\nLayout=first.json\n");
        tree.config(tree.second, "[Group]\nName=keyboard-us\nLayout=second.json\n");
        auto config = readLayoutConfiguration(paths);
        FCITX_ASSERT(*config.config.valueByPath("Group/Name") == "anthy");
    });
    // RawConfig has no typed JSON null. Missing yields nullptr; an existing
    // empty node yields an empty string. Exercise those real API states only.
    for (const char *field : {"Name", "Layout"}) {
        for (int variant = 0; variant < 4; ++variant) {
            test([=](auto &tree, const auto &paths) {
                tree.json(tree.user);
                auto config = binding();
                const auto key = std::string("Group/") + field;
                if (variant == 0) config.remove(key);
                if (variant == 1) config.setValueByPath(key, "");
                if (variant == 2) config.setValueByPath(key, " \t");
                if (variant == 3) config.setValueByPath(key, std::string("anthy\0suffix", 12));
                auto result = collectLayoutCandidates(config, paths, "Group", {im("anthy")});
                empty(result);
                const bool name = std::string(field) == "Name";
                const auto expected = variant == 0 ? (name ? LayoutIssue::NameMissing : LayoutIssue::LayoutMissing)
                    : variant == 3 ? LayoutIssue::InvalidString
                    : (name ? LayoutIssue::NameEmpty : LayoutIssue::LayoutEmpty);
                FCITX_ASSERT(issue(result.diagnostics, expected));
            });
        }
    }
    test([](auto &tree, const auto &paths) {
        tree.json(tree.user);
        auto config = binding("null"); // Literal string, NOT a null value.
        auto result = collectLayoutCandidates(config, paths, "Group", {im("anthy")});
        empty(result);
        FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::NameMismatch));
    });
    test([](auto &tree, const auto &paths) {
        tree.json(tree.user);
        auto config = binding();
        empty(collectLayoutCandidates(config, paths, "Other", {im("anthy")}));
    });
    // Only one Name/Layout binding is representable per group. These tests
    // cover each partition; they do NOT claim a two-binding priority test.
    for (const char *name : {"anthy", "keyboard-us"}) {
        test([=](auto &tree, const auto &paths) {
            const auto path = tree.json(tree.user);
            auto result = collectLayoutCandidates(binding(name), paths, "Group",
                {im("keyboard-us"), im("anthy"), im(name)});
            FCITX_ASSERT(result.groupSettings.size() == 1); // Stable deduplication.
            candidate(result.groupSettings[0], name, path);
        });
    }
    test([](auto &tree, const auto &paths) {
        tree.config(tree.user, "[Group]\nName=anthy\nLayout=layout.json\nName=keyboard-us\n");
        tree.json(tree.user);
        auto config = readLayoutConfiguration(paths);
        auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy"), im("keyboard-us")});
        FCITX_ASSERT(result.groupSettings.size() == 1);
        FCITX_ASSERT(result.groupSettings[0].inputMethodName == "keyboard-us"); // RawConfig last value.
    });
    test([](auto &tree, const auto &paths) {
        const auto path = tree.json(tree.user);
        auto result = collectLayoutCandidates(binding(), paths, "Group",
            {im("keyboard-us", path), im("anthy", path), im("pinyin", path), im("anthy", path)});
        FCITX_ASSERT(result.groupSettings.empty()); // Reference: item Layout must be empty.
        FCITX_ASSERT(result.explicitLayouts.size() == 3);
        candidate(result.explicitLayouts[0], "keyboard-us", path);
        candidate(result.explicitLayouts[1], "anthy", path);
        candidate(result.explicitLayouts[2], "pinyin", path);
    });
    test([](auto &tree, const auto &paths) {
        const auto path = tree.json(tree.user);
        auto result = collectLayoutCandidates(binding(), paths, "Group", {im("anthy"), im("anthy", path)});
        FCITX_ASSERT(result.groupSettings.size() == 1 && result.explicitLayouts.size() == 1);
        candidate(result.groupSettings[0], "anthy", path);
        candidate(result.explicitLayouts[0], "anthy", path); // No cross-tier deduplication.
    });
    test([](auto &tree, const auto &paths) {
        const auto path = tree.json(tree.user);
        auto config = readLayoutConfiguration(paths); // Missing config does not block explicit Layout.
        FCITX_ASSERT(issue(config.diagnostics, LayoutIssue::ConfigMissing));
        auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy", path)});
        FCITX_ASSERT(result.groupSettings.empty() && result.explicitLayouts.size() == 1);
        candidate(result.explicitLayouts[0], "anthy", path);
    });
    test([](auto &tree, const auto &paths) {
        const auto path = tree.json(tree.user);
        auto result = collectLayoutCandidates(RawConfig(), paths, "Group",
            {im("", path), im("missing", "missing.json"), im("anthy", path)});
        FCITX_ASSERT(result.explicitLayouts.size() == 1);
        FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::InvalidImeName));
        FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::PathMissing));
        candidate(result.explicitLayouts[0], "anthy", path); // Earlier failures do not abort the list.
    });
    for (bool absolute : {false, true}) {
        test([=](auto &tree, const auto &paths) {
            const auto path = tree.json(absolute ? tree.root + "/absolute" : tree.user);
            auto result = collectLayoutCandidates(binding("anthy", absolute ? path : "layout.json"),
                                                  paths, "Group", {im("anthy")});
            FCITX_ASSERT(result.groupSettings.size() == 1);
            candidate(result.groupSettings[0], "anthy", path);
        });
    }
    test([](auto &tree, const auto &paths) {
        tree.config(tree.system, "[Group]\nName=anthy\nLayout=layout.json\n");
        tree.write(tree.json(tree.system), "[]\n");
        const auto path = tree.json(tree.user); // Invalid JSON deliberately shadows system.
        auto config = readLayoutConfiguration(paths);
        auto result = collectLayoutCandidates(config.config, paths, "Group", {im("anthy")});
        FCITX_ASSERT(result.groupSettings.size() == 1 && result.diagnostics.empty());
        candidate(result.groupSettings[0], "anthy", path); // Independent of config location.
    });
    for (int kind = 0; kind < 4; ++kind) {
        test([=](auto &tree, const auto &paths) {
            fs::create_directories(tree.user + "/virtualkeyboardui");
            const auto path = tree.user + "/virtualkeyboardui/layout.json";
            if (kind == 1) fs::create_directory(path);
            if (kind == 2) fs::create_symlink(tree.root + "/missing-target", path);
            if (kind == 3) FCITX_ASSERT(::mkfifo(path.c_str(), 0600) == 0);
            if (kind != 0) tree.json(tree.system); // Invalid user entry must not fall through.
            auto result = collectLayoutCandidates(binding(), paths, "Group", {im("anthy")});
            empty(result);
            FCITX_ASSERT(issue(result.diagnostics, kind == 0 ? LayoutIssue::PathMissing :
                kind == 2 ? LayoutIssue::PathResolveError : LayoutIssue::PathNotRegular));
        });
    }
    test([](auto &tree, const auto &paths) {
        const auto target = tree.json(tree.root + "/target");
        fs::create_directories(tree.user + "/virtualkeyboardui");
        const auto first = tree.user + "/virtualkeyboardui/first.json";
        const auto second = tree.user + "/virtualkeyboardui/second.json";
        fs::create_symlink(target, first);
        fs::create_symlink(target, second);
        RawConfig config;
        auto result = collectLayoutCandidates(config, paths, "Group",
            {im("anthy", "first.json"), im("anthy", "second.json"), im("pinyin", "second.json")});
        FCITX_ASSERT(result.explicitLayouts.size() == 2);
        candidate(result.explicitLayouts[0], "anthy", target);
        candidate(result.explicitLayouts[1], "pinyin", target);
    });
    test([](auto &tree, const auto &paths) {
        const auto first = tree.json(tree.root + "/one");
        const auto second = tree.json(tree.root + "/two");
        fs::create_directories(tree.user + "/virtualkeyboardui");
        const auto link = tree.user + "/virtualkeyboardui/layout.json";
        fs::create_symlink(first, link);
        auto before = collectLayoutCandidates(binding(), paths, "Group", {im("anthy")});
        fs::remove(link);
        fs::create_symlink(second, link);
        auto after = collectLayoutCandidates(binding(), paths, "Group", {im("anthy")});
        FCITX_ASSERT(before.groupSettings.size() == 1 && after.groupSettings.size() == 1);
        candidate(before.groupSettings[0], "anthy", first);
        candidate(after.groupSettings[0], "anthy", second);
        FCITX_ASSERT(before.groupSettings[0].canonicalPath != after.groupSettings[0].canonicalPath);
    });
    for (const std::string name : {"../outside.json", "./layout.json", "not-existing/../layout.json"}) {
        test([&](auto &tree, const auto &paths) {
            tree.json(tree.user);
            tree.write(tree.user + "/outside.json", "not JSON");
            auto result = collectLayoutCandidates(binding("anthy", name), paths, "Group", {im("anthy")});
            FCITX_ASSERT(result.groupSettings.size() == 1);
            const auto expected = name == "../outside.json" ? tree.user + "/outside.json"
                : tree.user + "/virtualkeyboardui/layout.json";
            candidate(result.groupSettings[0], "anthy", expected);
        });
    }
    for (const auto &name : std::initializer_list<std::string>{"", " \t", std::string("Group\0suffix", 12)}) {
        test([&](auto &tree, const auto &paths) {
            tree.json(tree.user);
            auto result = collectLayoutCandidates(binding(), paths, name, {im("anthy", "layout.json")});
            empty(result);
            FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::InvalidGroupName));
        });
    }
    for (const auto &name : std::initializer_list<std::string>{"", " \t", std::string("anthy\0suffix", 12)}) {
        test([&](auto &tree, const auto &paths) {
            tree.json(tree.user);
            auto result = collectLayoutCandidates(binding(), paths, "Group", {im(name, "layout.json")});
            empty(result);
            FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::InvalidImeName));
        });
    }
    test([](auto &tree, const auto &paths) {
        tree.json(tree.user);
        const auto path = std::string("layout.json\0suffix.json", 23);
        auto result = collectLayoutCandidates(RawConfig(), paths, "Group", {im("anthy", path)});
        empty(result);
        FCITX_ASSERT(issue(result.diagnostics, LayoutIssue::InvalidString));
    });
    for (const std::string name : {"layout.txt", "layout.JSON", " \t"}) {
        test([&](auto &tree, const auto &paths) {
            tree.json(tree.user, name);
            auto result = collectLayoutCandidates(RawConfig(), paths, "Group", {im("anthy", name)});
            empty(result);
            FCITX_ASSERT(issue(result.diagnostics, name == " \t" ? LayoutIssue::LayoutEmpty : LayoutIssue::NotJsonName));
        });
    }
    test([](auto &tree, const auto &paths) {
        const auto path = tree.json(tree.user, "layout with spaces.json");
        auto result = collectLayoutCandidates(binding("anthy", "layout with spaces.json"), paths, "Group", {im("anthy")});
        FCITX_ASSERT(result.groupSettings.size() == 1);
        candidate(result.groupSettings[0], "anthy", path);
    });

    std::cout << "Keyboard selection preparation: " << cases << " cases passed\n";
    return 0;
}
