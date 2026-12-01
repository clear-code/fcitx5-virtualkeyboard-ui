/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboardselection.h"
#include <fcitx-config/iniparser.h>
#include <fcitx-utils/fs.h>
#include <fcitx-utils/stringutils.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <memory>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace fcitx::classicui {
namespace {

constexpr const char *configName = "virtualkeyboardui/layouts.conf";

struct FileCloser {
    void operator()(FILE *file) const { std::fclose(file); }
};

bool hasNul(const std::string &value) {
    return value.find('\0') != std::string::npos;
}

bool blank(const std::string &value) {
    return value.find_first_not_of(" \t\r\n") == std::string::npos;
}

std::optional<std::string> resolveLayout(
    const StandardPath &paths, const std::string &layout,
    std::vector<LayoutDiagnostic> &diagnostics) {
    if (hasNul(layout)) {
        diagnostics.push_back({LayoutIssue::InvalidString, "Layout"});
        return std::nullopt;
    }
    if (blank(layout)) {
        diagnostics.push_back({LayoutIssue::LayoutEmpty, "Layout"});
        return std::nullopt;
    }
    if (!stringutils::endsWith(layout, ".json")) {
        diagnostics.push_back({LayoutIssue::NotJsonName, layout});
        return std::nullopt;
    }

    std::string selected;
    int lookupError = 0;
    const auto inspect = [&](const std::string &path) {
        struct stat info;
        if (::lstat(path.c_str(), &info) == 0) {
            selected = path;
            return false;
        }
        const int error = errno;
        if (error != ENOENT && error != ENOTDIR) {
            selected = path;
            lookupError = error;
            return false;
        }
        return true;
    };
    if (layout.front() == '/') {
        inspect(layout);
    } else {
        paths.scanDirectories(StandardPath::Type::PkgData,
            [&](const std::string &directory, bool) {
                // Match old StandardPath's constructPath: lexical cleanPath
                // before filesystem lookup. '..' is not a confinement boundary.
                return inspect(fs::cleanPath(stringutils::joinPath(
                    directory, stringutils::joinPath("virtualkeyboardui", layout))));
            });
    }
    if (selected.empty()) {
        diagnostics.push_back({LayoutIssue::PathMissing, layout, ENOENT});
        return std::nullopt;
    }
    if (lookupError) {
        diagnostics.push_back({LayoutIssue::PathResolveError, selected, lookupError});
        return std::nullopt;
    }
    // First existing entry shadows lower-priority entries, even for a broken
    // symlink or directory. Never turn an invalid user override into a system
    // candidate. JSON parsing itself is explicitly NOT performed here.
    std::unique_ptr<char, decltype(&std::free)> canonical(
        ::realpath(selected.c_str(), nullptr), &std::free);
    if (!canonical) {
        diagnostics.push_back({LayoutIssue::PathResolveError, selected, errno});
        return std::nullopt;
    }
    struct stat info;
    if (::stat(canonical.get(), &info) < 0) {
        diagnostics.push_back({LayoutIssue::PathResolveError, selected, errno});
        return std::nullopt;
    }
    if (!S_ISREG(info.st_mode)) {
        diagnostics.push_back({LayoutIssue::PathNotRegular, selected});
        return std::nullopt;
    }
    return std::string(canonical.get());
}

void appendCandidate(std::vector<LayoutCandidate> &list,
                     const std::string &group, const std::string &ime,
                     std::string path) {
    const auto duplicate = std::find_if(list.begin(), list.end(),
        [&](const LayoutCandidate &item) {
            return item.groupName == group && item.inputMethodName == ime &&
                   item.canonicalPath == path;
        });
    if (duplicate == list.end()) {
        list.push_back({group, ime, std::move(path)});
    }
}

} // namespace

LayoutConfiguration readLayoutConfiguration(const StandardPath &paths) {
    LayoutConfiguration result;
    // NONBLOCK prevents a misplaced FIFO from hanging before fstat can reject it.
    auto file = paths.open(StandardPath::Type::PkgData, configName,
                           O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file.fd() < 0) {
        const int error = errno;
        result.diagnostics.push_back({
            error == ENOENT || error == ENOTDIR ? LayoutIssue::ConfigMissing
                                               : LayoutIssue::ConfigReadError,
            configName, error});
        return result;
    }
    result.sourcePath = file.path();
    struct stat info;
    if (::fstat(file.fd(), &info) < 0) {
        result.diagnostics.push_back({LayoutIssue::ConfigReadError, file.path(), errno});
        return result;
    }
    if (!S_ISREG(info.st_mode)) {
        result.diagnostics.push_back({LayoutIssue::ConfigNotRegular, file.path()});
        return result;
    }
    // Read one snapshot before the permissive INI parser can truncate at NUL.
    // Parse that same snapshot (not a second filesystem read).
    std::string contents;
    char buffer[4096];
    for (;;) {
        const auto count = ::read(file.fd(), buffer, sizeof(buffer));
        if (count < 0) {
            if (errno == EINTR) continue;
            result.diagnostics.push_back({LayoutIssue::ConfigReadError, file.path(), errno});
            return result;
        }
        if (count == 0) break;
        contents.append(buffer, static_cast<size_t>(count));
    }
    if (hasNul(contents)) {
        result.diagnostics.push_back({LayoutIssue::ConfigContainsNul, file.path()});
        return result;
    }
    if (!contents.empty()) {
        // Fcitx 5.1.24 implements the FILE* overload via fileno(), unlike
        // 5.1.6. A memory stream has no fd. Use an automatically removed,
        // fd-backed snapshot for the public fd API supported by both versions.
        std::unique_ptr<FILE, FileCloser> stream(std::tmpfile());
        if (!stream) {
            result.diagnostics.push_back({LayoutIssue::ConfigReadError, file.path(), errno});
            return result;
        }
        if (std::fwrite(contents.data(), 1, contents.size(), stream.get()) != contents.size() ||
            std::fflush(stream.get()) != 0 || std::fseek(stream.get(), 0, SEEK_SET) != 0) {
            result.diagnostics.push_back({LayoutIssue::ConfigReadError, file.path(), errno});
            return result;
        }
        readFromIni(result.config, ::fileno(stream.get()));
    }
    return result;
}

LayoutCandidates collectLayoutCandidates(
    const RawConfig &config, const StandardPath &paths,
    const std::string &groupName,
    const std::vector<InputMethodGroupItem> &items) {
    LayoutCandidates result;
    if (blank(groupName) || hasNul(groupName)) {
        result.diagnostics.push_back({LayoutIssue::InvalidGroupName, "group"});
        return result;
    }
    std::vector<const InputMethodGroupItem *> validItems;
    for (const auto &item : items) {
        if (blank(item.name()) || hasNul(item.name())) {
            result.diagnostics.push_back({LayoutIssue::InvalidImeName, "IM"});
        } else {
            validItems.push_back(&item);
        }
    }
    const std::string *name = nullptr;
    const std::string *layout = nullptr;
    const auto groups = config.subItems();
    // Preserve reference interpretation: exact top-level group section only,
    // not arbitrary nested sections or a newly invented list of bindings.
    if (std::find(groups.begin(), groups.end(), groupName) == groups.end()) {
        result.diagnostics.push_back({LayoutIssue::GroupMissing, groupName});
    } else {
        auto section = config.get(groupName);
        name = section->valueByPath("Name");
        layout = section->valueByPath("Layout");
        if (!name) result.diagnostics.push_back({LayoutIssue::NameMissing, groupName});
        else if (hasNul(*name)) result.diagnostics.push_back({LayoutIssue::InvalidString, "Name"});
        else if (blank(*name)) result.diagnostics.push_back({LayoutIssue::NameEmpty, groupName});
        if (!layout) result.diagnostics.push_back({LayoutIssue::LayoutMissing, groupName});
        else if (hasNul(*layout)) result.diagnostics.push_back({LayoutIssue::InvalidString, "Layout"});
        else if (blank(*layout)) result.diagnostics.push_back({LayoutIssue::LayoutEmpty, groupName});
    }
    if (name && !hasNul(*name) && !blank(*name) && layout &&
        !hasNul(*layout) && !blank(*layout)) {
        const bool matches = std::any_of(validItems.begin(), validItems.end(),
            [&](const InputMethodGroupItem *item) { return item->name() == *name; });
        if (!matches) {
            result.diagnostics.push_back({LayoutIssue::NameMismatch, groupName});
        }
        for (bool simple : {false, true}) {
            for (const auto *item : validItems) {
                if (stringutils::startsWith(item->name(), "keyboard-") != simple ||
                    item->name() != *name || !item->layout().empty()) continue;
                auto path = resolveLayout(paths, *layout, result.diagnostics);
                if (path) appendCandidate(result.groupSettings, groupName, item->name(), std::move(*path));
            }
        }
    }
    for (const auto *item : validItems) {
        if (item->layout().empty()) continue;
        auto path = resolveLayout(paths, item->layout(), result.diagnostics);
        if (path) appendCandidate(result.explicitLayouts, groupName, item->name(), std::move(*path));
    }
    return result;
}

} // namespace fcitx::classicui
