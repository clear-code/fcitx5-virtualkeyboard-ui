/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDSELECTION_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDSELECTION_H_

#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/standardpath.h>
#include <fcitx/inputmethodgroup.h>
#include <string>
#include <vector>

namespace fcitx::classicui {

// Internal preparation only: no factory, IM registration lookup or UI mutation.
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
    // The built-in selector belongs BETWEEN these lists, in a later stage.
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

} // namespace fcitx::classicui
#endif
