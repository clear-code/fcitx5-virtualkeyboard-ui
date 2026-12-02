/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDSELECTION_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDSELECTION_H_

#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/standardpath.h>
#include <fcitx/inputmethodgroup.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace fcitx { class InputMethodManager; }

namespace fcitx::virtualkeyboardui {

class I18nKeyboard;
enum class KeyboardType;

// Internal configuration/candidate diagnostics. No IM registration lookup or UI mutation.
enum class LayoutIssue {
    ConfigMissing,
    ConfigReadError,
    ConfigNotRegular,
    ConfigContainsNul,
    GroupMissing,
    InvalidGroupName,
    NameMissing,
    NameEmpty,
    NameMismatch,
    LayoutMissing,
    LayoutEmpty,
    InvalidString,
    InvalidImeName,
    NotJsonName,
    PathMissing,
    PathResolveError,
    PathNotRegular,
    CandidateGroupMismatch,
    CandidateImeMissing,
    FactoryRejected,
    CandidateImeUnregistered,
};

struct LayoutDiagnostic {
    LayoutIssue issue;
    std::string subject;
    int systemError = 0;
};

struct LayoutConfiguration {
    RawConfig config;
    std::string sourcePath;
    std::vector<LayoutDiagnostic> diagnostics;
};

struct LayoutCandidate {
    std::string groupName;
    std::string inputMethodName;
    std::string canonicalPath;
};

struct LayoutCandidates {
    // Evaluation inserts the built-in selector BETWEEN these lists.
    std::vector<LayoutCandidate> groupSettings;
    std::vector<LayoutCandidate> explicitLayouts;
    std::vector<LayoutDiagnostic> diagnostics;
};

// First successfully opened layouts.conf only, without section merging or the
// old addon/virtualkeyboardui.conf fallback. Loaded does not mean schema-valid:
// readFromIni is permissive; collectLayoutCandidates checks the relevant fields.
LayoutConfiguration readLayoutConfiguration(const StandardPath &paths);

// Reference format: ONE Name/Layout pair per top-level group section. IM order
// is preserved; group candidates partition addon IMs before keyboard-* IMs.
// Explicit Layout candidates retain the original IM order, as in 04a127e.
LayoutCandidates collectLayoutCandidates(
    const RawConfig &config, const StandardPath &paths,
    const std::string &groupName,
    const std::vector<InputMethodGroupItem> &items);

struct BuiltinKeyboardIdentity {
    KeyboardType type;
    bool operator==(const BuiltinKeyboardIdentity &other) const {
        return type == other.type;
    }
};

bool operator==(const LayoutCandidate &left, const LayoutCandidate &right);

// Distinct variant alternatives prevent an empty Custom string from accidentally
// equating to a built-in identity. nullopt represents no current selection.
using KeyboardSelectionIdentity = std::variant<BuiltinKeyboardIdentity, LayoutCandidate>;

struct SelectionUnavailable {};
struct SelectionReuse { KeyboardSelectionIdentity identity; };
struct SelectionReplace {
    SelectionReplace(KeyboardSelectionIdentity identity, std::unique_ptr<I18nKeyboard> keyboard);
    ~SelectionReplace();
    SelectionReplace(SelectionReplace &&) noexcept;
    SelectionReplace &operator=(SelectionReplace &&) noexcept;
    KeyboardSelectionIdentity identity;
    std::unique_ptr<I18nKeyboard> keyboard;
};

class KeyboardSelectionResult {
public:
    using Value = std::variant<SelectionUnavailable, SelectionReuse, SelectionReplace>;
    KeyboardSelectionResult();
    ~KeyboardSelectionResult();
    KeyboardSelectionResult(KeyboardSelectionResult &&other) noexcept;
    KeyboardSelectionResult &operator=(KeyboardSelectionResult &&other) noexcept;
    KeyboardSelectionResult(const KeyboardSelectionResult &) = delete;
    KeyboardSelectionResult &operator=(const KeyboardSelectionResult &) = delete;
    const Value &value() const { return value_; }
    std::optional<SelectionReplace> takeReplacement();

private:
    friend class KeyboardCandidateEvaluator;
    // Only the evaluator can construct Reuse/Replace. Replace is created only
    // with a non-null, prepared keyboard. A moved-from result is Unavailable.
    explicit KeyboardSelectionResult(SelectionReuse reuse);
    explicit KeyboardSelectionResult(SelectionReplace replace);
    Value value_;
};

struct BuiltinKeyboardCandidate {
    BuiltinKeyboardCandidate(std::unique_ptr<I18nKeyboard> keyboard, bool hasFound);
    ~BuiltinKeyboardCandidate();
    BuiltinKeyboardCandidate(BuiltinKeyboardCandidate &&) noexcept;
    BuiltinKeyboardCandidate &operator=(BuiltinKeyboardCandidate &&) noexcept;
    std::unique_ptr<I18nKeyboard> keyboard;
    bool hasFound;
};

// Small internal allocation boundary. Defaults call the real Custom factory and
// existing built-in selector; tests may wrap them to count calls/destruction.
struct KeyboardSelectionFactories {
    KeyboardSelectionFactories();
    std::function<std::unique_ptr<I18nKeyboard>(const std::string &)> custom;
    std::function<BuiltinKeyboardCandidate(std::vector<InputMethodGroupItem> &)> builtin;
};

struct KeyboardSelectionEvaluation {
    KeyboardSelectionResult result;
    std::vector<LayoutDiagnostic> diagnostics;
};

using CustomImeCheck = std::function<bool(const LayoutCandidate &)>;

// Direct-list entry point, also revalidating group membership and absolute
// candidate paths before Reuse. Without registeredIme this is an unchecked
// unit-test API; production must use evaluateCurrentKeyboardSelection below.
// current must describe the caller's still-owned, valid active object. Passing
// only its identity does not transfer or extend that object's lifetime.
KeyboardSelectionEvaluation evaluateLayoutCandidates(
    const LayoutCandidates &candidates, const std::string &groupName,
    const std::vector<InputMethodGroupItem> &items,
    const std::optional<KeyboardSelectionIdentity> &current = std::nullopt,
    const KeyboardSelectionFactories &factories = KeyboardSelectionFactories(),
    const CustomImeCheck &registeredIme = {});

// Recollect settings and paths on every call. Does not read layouts.conf itself,
// mutate current, adopt a keyboard, bind an IM, or call syncState/update UI.
KeyboardSelectionEvaluation evaluateKeyboardSelection(
    const RawConfig &config, const StandardPath &paths, const std::string &groupName,
    const std::vector<InputMethodGroupItem> &items,
    const std::optional<KeyboardSelectionIdentity> &current = std::nullopt,
    const KeyboardSelectionFactories &factories = KeyboardSelectionFactories(),
    const CustomImeCheck &registeredIme = {});

// Production entry point: derives the snapshot from the ACTUAL current group
// and mandates public registration/membership checks before Custom Reuse/create.
bool isCurrentCustomInputMethod(const fcitx::InputMethodManager &manager,
                                const LayoutCandidate &candidate);
KeyboardSelectionEvaluation evaluateCurrentKeyboardSelection(
    const RawConfig &config, const StandardPath &paths,
    const fcitx::InputMethodManager &manager,
    const std::optional<KeyboardSelectionIdentity> &current = std::nullopt);

} // namespace fcitx::virtualkeyboardui
#endif
