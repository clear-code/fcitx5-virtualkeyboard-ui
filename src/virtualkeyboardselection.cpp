/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboardselection.h"
#include "virtualkeyboardcustom.h"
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

namespace fcitx::virtualkeyboardui {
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

bool operator==(const LayoutCandidate &left, const LayoutCandidate &right) {
    return left.groupName == right.groupName &&
           left.inputMethodName == right.inputMethodName &&
           left.canonicalPath == right.canonicalPath;
}

// Keep owning destructors out-of-line so the identity/result header does not
// depend on VirtualKeyboard or its key definitions (including future adopters).
SelectionReplace::SelectionReplace(
    KeyboardSelectionIdentity identity, std::unique_ptr<I18nKeyboard> keyboard)
    : identity(std::move(identity)), keyboard(std::move(keyboard)) {}
SelectionReplace::~SelectionReplace() = default;
SelectionReplace::SelectionReplace(SelectionReplace &&) noexcept = default;
SelectionReplace &SelectionReplace::operator=(SelectionReplace &&) noexcept = default;

BuiltinKeyboardCandidate::BuiltinKeyboardCandidate(std::unique_ptr<I18nKeyboard> keyboard, bool hasFound)
    : keyboard(std::move(keyboard)), hasFound(hasFound) {}
BuiltinKeyboardCandidate::~BuiltinKeyboardCandidate() = default;
BuiltinKeyboardCandidate::BuiltinKeyboardCandidate(BuiltinKeyboardCandidate &&) noexcept = default;
BuiltinKeyboardCandidate &BuiltinKeyboardCandidate::operator=(BuiltinKeyboardCandidate &&) noexcept = default;

KeyboardSelectionResult::KeyboardSelectionResult() = default;
KeyboardSelectionResult::~KeyboardSelectionResult() = default;

KeyboardSelectionResult::KeyboardSelectionResult(SelectionReuse reuse)
    : value_(std::move(reuse)) {}

KeyboardSelectionResult::KeyboardSelectionResult(SelectionReplace replace)
    : value_(std::move(replace)) {}

KeyboardSelectionResult::KeyboardSelectionResult(KeyboardSelectionResult &&other) noexcept
    : value_(std::move(other.value_)) {
    other.value_.emplace<SelectionUnavailable>();
}

KeyboardSelectionResult &KeyboardSelectionResult::operator=(KeyboardSelectionResult &&other) noexcept {
    if (this != &other) {
        value_ = std::move(other.value_);
        other.value_.emplace<SelectionUnavailable>();
    }
    return *this;
}

std::optional<SelectionReplace> KeyboardSelectionResult::takeReplacement() {
    auto *replace = std::get_if<SelectionReplace>(&value_);
    if (!replace) return std::nullopt;
    std::optional<SelectionReplace> result(std::move(*replace));
    value_.emplace<SelectionUnavailable>();
    return result;
}

KeyboardSelectionFactories::KeyboardSelectionFactories()
    : custom([](const std::string &path) -> std::unique_ptr<I18nKeyboard> {
          return CustomKeyboard::create(path);
      }),
      builtin([](std::vector<InputMethodGroupItem> &items) {
          I18nKeyboardSelector selector;
          auto [keyboard, found] = selector.select(items);
          return BuiltinKeyboardCandidate{std::unique_ptr<I18nKeyboard>(keyboard), found};
      }) {}

class KeyboardCandidateEvaluator {
public:
    static KeyboardSelectionEvaluation evaluate(
        const LayoutCandidates &candidates, const std::string &groupName,
        const std::vector<InputMethodGroupItem> &items,
        const std::optional<KeyboardSelectionIdentity> &current,
        const KeyboardSelectionFactories &factories,
        const CustomImeCheck &registeredIme) {
        KeyboardSelectionEvaluation evaluation;
        evaluation.diagnostics = candidates.diagnostics;
        if (blank(groupName) || hasNul(groupName)) {
            evaluation.diagnostics.push_back({LayoutIssue::InvalidGroupName, "group"});
            return evaluation;
        }
        std::vector<InputMethodGroupItem> validItems;
        for (const auto &item : items) {
            if (!blank(item.name()) && !hasNul(item.name())) {
                validItems.push_back(item);
            }
        }
        // Factory input is only the canonical path (no IM binding yet). Avoid
        // repeating failed parses even if multiple IMs/tiers refer to that path.
        // This cache lasts only for THIS evaluation; no content tracking.
        std::vector<std::string> attempted;
        const auto evaluateCustom = [&](const std::vector<LayoutCandidate> &list) {
            for (const auto &candidate : list) {
                if (candidate.groupName != groupName) {
                    evaluation.diagnostics.push_back({LayoutIssue::CandidateGroupMismatch, "group"});
                    continue;
                }
                if (blank(candidate.inputMethodName) || hasNul(candidate.inputMethodName)) {
                    evaluation.diagnostics.push_back({LayoutIssue::InvalidImeName, "candidate IM"});
                    continue;
                }
                const bool belongs = std::any_of(validItems.begin(), validItems.end(),
                    [&](const InputMethodGroupItem &item) {
                        return item.name() == candidate.inputMethodName;
                    });
                if (!belongs) {
                    evaluation.diagnostics.push_back({LayoutIssue::CandidateImeMissing, candidate.inputMethodName});
                    continue;
                }
                if (registeredIme && !registeredIme(candidate)) {
                    evaluation.diagnostics.push_back({LayoutIssue::CandidateImeUnregistered, candidate.inputMethodName});
                    continue;
                }
                const auto &path = candidate.canonicalPath;
                if (path.empty() || hasNul(path) || path.front() != '/') {
                    evaluation.diagnostics.push_back({LayoutIssue::InvalidString, "candidate path"});
                    continue;
                }
                // Recheck even a pre-collected candidate before Reuse. The
                // canonical target need not end in .json (it may be a symlink
                // target of an originally .json-named layout).
                std::unique_ptr<char, decltype(&std::free)> canonical(
                    ::realpath(path.c_str(), nullptr), &std::free);
                if (!canonical) {
                    const int error = errno;
                    evaluation.diagnostics.push_back({error == ENOENT || error == ENOTDIR
                        ? LayoutIssue::PathMissing : LayoutIssue::PathResolveError, path, error});
                    continue;
                }
                struct stat info;
                if (::stat(canonical.get(), &info) < 0) {
                    const int error = errno;
                    evaluation.diagnostics.push_back({LayoutIssue::PathResolveError, path, error});
                    continue;
                }
                if (!S_ISREG(info.st_mode)) {
                    evaluation.diagnostics.push_back({LayoutIssue::PathNotRegular, path});
                    continue;
                }
                KeyboardSelectionIdentity identity = LayoutCandidate{
                    groupName, candidate.inputMethodName, canonical.get()};
                if (current && *current == identity) {
                    evaluation.result = KeyboardSelectionResult(SelectionReuse{std::move(identity)});
                    return true;
                }
                const auto &factoryPath = std::get<LayoutCandidate>(identity).canonicalPath;
                if (std::find(attempted.begin(), attempted.end(), factoryPath) != attempted.end()) continue;
                attempted.push_back(factoryPath);
                auto keyboard = factories.custom(factoryPath);
                if (!keyboard || keyboard->type() != KeyboardType::Custom || keyboard->keys().empty()) {
                    evaluation.diagnostics.push_back({LayoutIssue::FactoryRejected, path});
                    continue;
                }
                // Custom factory already prepared its initial keys. Do not
                // updateKeys again or bind/synchronize an IM here.
                evaluation.result = KeyboardSelectionResult(
                    SelectionReplace{std::move(identity), std::move(keyboard)});
                return true;
            }
            return false;
        };
        if (evaluateCustom(candidates.groupSettings)) return evaluation;
        {
            auto builtin = factories.builtin(validItems);
            if (builtin.hasFound && builtin.keyboard &&
                builtin.keyboard->type() != KeyboardType::Unknown &&
                builtin.keyboard->type() != KeyboardType::Custom) {
                KeyboardSelectionIdentity identity = BuiltinKeyboardIdentity{builtin.keyboard->type()};
                if (current && *current == identity) {
                    evaluation.result = KeyboardSelectionResult(SelectionReuse{std::move(identity)});
                    return evaluation; // The newly selected, unused object dies here.
                }
                builtin.keyboard->updateKeys();
                if (!builtin.keyboard->keys().empty()) {
                    evaluation.result = KeyboardSelectionResult(
                        SelectionReplace{std::move(identity), std::move(builtin.keyboard)});
                    return evaluation;
                }
                evaluation.diagnostics.push_back({LayoutIssue::FactoryRejected, "built-in"});
            }
            // Including hasFound=false's NullI18nKeyboard, all unused objects
            // are destroyed before trying the explicit-Layout tier.
        }
        evaluateCustom(candidates.explicitLayouts);
        return evaluation;
    }
};

KeyboardSelectionEvaluation evaluateLayoutCandidates(
    const LayoutCandidates &candidates, const std::string &groupName,
    const std::vector<InputMethodGroupItem> &items,
    const std::optional<KeyboardSelectionIdentity> &current,
    const KeyboardSelectionFactories &factories,
    const CustomImeCheck &registeredIme) {
    return KeyboardCandidateEvaluator::evaluate(candidates, groupName, items, current, factories, registeredIme);
}

KeyboardSelectionEvaluation evaluateKeyboardSelection(
    const RawConfig &config, const StandardPath &paths, const std::string &groupName,
    const std::vector<InputMethodGroupItem> &items,
    const std::optional<KeyboardSelectionIdentity> &current,
    const KeyboardSelectionFactories &factories,
    const CustomImeCheck &registeredIme) {
    auto candidates = collectLayoutCandidates(config, paths, groupName, items);
    return evaluateLayoutCandidates(candidates, groupName, items, current, factories, registeredIme);
}

bool isCurrentCustomInputMethod(const InputMethodManager &manager,
                                const LayoutCandidate &candidate) {
    const auto &actual = manager.currentGroup();
    if (candidate.groupName != actual.name() || blank(candidate.inputMethodName) ||
        hasNul(candidate.inputMethodName) || !manager.entry(candidate.inputMethodName)) return false;
    const auto &items = actual.inputMethodList();
    return std::any_of(items.begin(), items.end(), [&](const InputMethodGroupItem &item) {
        return item.name() == candidate.inputMethodName;
    });
}

KeyboardSelectionEvaluation evaluateCurrentKeyboardSelection(
    const RawConfig &config, const StandardPath &paths,
    const InputMethodManager &manager,
    const std::optional<KeyboardSelectionIdentity> &current) {
    const auto group = manager.currentGroup();
    const CustomImeCheck check = [&manager](const LayoutCandidate &candidate) {
        return isCurrentCustomInputMethod(manager, candidate);
    };
    return evaluateKeyboardSelection(config, paths, group.name(), group.inputMethodList(),
                                     current, KeyboardSelectionFactories(), check);
}

} // namespace fcitx::virtualkeyboardui
