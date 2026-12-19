/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef FCITX_VIRTUALKEYBOARDUI_PREEDITTEXT_H
#define FCITX_VIRTUALKEYBOARDUI_PREEDITTEXT_H

#include <fcitx/candidatelist.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputpanel.h>
#include <string>
#include <string_view>

namespace fcitx::virtualkeyboardui {

namespace {

// Mozc may append a candidate index and wrap the footer in brackets.
constexpr std::string_view tabKeyHints[] = {"Tabキーで選択"};

// Remove a byte range while preserving formatting and adjusting the cursor.
inline Text withoutRange(const Text &text, size_t offset, size_t bytes) {
    Text result;
    size_t position = 0;
    for (size_t i = 0, e = text.size(); i < e; i++) {
        const std::string piece = text.stringAt(i);
        const size_t end = position + piece.size();
        if (end <= offset || position >= offset + bytes) {
            result.append(piece, text.formatAt(i));
        } else if (position <= offset && end >= offset + bytes) {
            result.append(piece.substr(0, offset - position) +
                              piece.substr(offset + bytes - position),
                          text.formatAt(i));
        } else if (position < offset) {
            result.append(piece.substr(0, offset - position), text.formatAt(i));
        } else if (end > offset + bytes) {
            result.append(piece.substr(offset + bytes - position),
                          text.formatAt(i));
        }
        position = end;
    }
    const int cursor = text.cursor();
    if (cursor >= 0) {
        if (static_cast<size_t>(cursor) >= offset + bytes) {
            result.setCursor(cursor - static_cast<int>(bytes));
        } else if (static_cast<size_t>(cursor) <= offset) {
            result.setCursor(cursor);
        } else {
            result.setCursor(static_cast<int>(offset));
        }
    }
    return result;
}

} // namespace

// Mozc shows its usage description as a display-only candidate list.
inline bool isUsageDescription(const InputPanel &panel) {
    return dynamic_cast<const DisplayOnlyCandidateList *>(
               panel.candidateList().get()) != nullptr;
}

inline bool isUsageDescriptionEntry(const CandidateWord &word) {
    return dynamic_cast<const DisplayOnlyCandidateWord *>(&word) != nullptr;
}

inline Text keyboardAuxUp(const InputPanel &panel, std::string_view inputMethod,
                          bool showPhysicalKeyHints) {
    const auto &aux = panel.auxUp();
    if (showPhysicalKeyHints || inputMethod != "mozc") {
        return aux;
    }
    const auto text = aux.toString();
    for (const auto &hint : tabKeyHints) {
        const std::string bracketed = std::string("[") + std::string(hint) + "]";
        if (text == hint || text == bracketed) {
            return {};
        }
        // Remove only the label; keep any following candidate index.
        if (text.size() > bracketed.size() + 1 &&
            text.compare(0, bracketed.size(), bracketed) == 0 &&
            text[bracketed.size()] == ' ') {
            return withoutRange(aux, 0, bracketed.size() + 1);
        }
        size_t label = std::string_view::npos;
        if (text.size() > hint.size() && text.compare(0, hint.size(), hint) == 0 &&
            text[hint.size()] == ' ') {
            label = 0;
        } else if (text.size() > bracketed.size() && text[0] == '[' &&
                   text.compare(1, hint.size(), hint) == 0 &&
                   text[1 + hint.size()] == ' ') {
            label = 1;
        }
        if (label != std::string_view::npos) {
            return withoutRange(aux, label, hint.size() + 1);
        }
    }
    // The usage view adds its Escape hint after the title.
    if (isUsageDescription(panel) && !text.empty() && text.back() == ']') {
        const auto hint = text.rfind(" [");
        if (hint != std::string::npos) {
            return withoutRange(aux, hint, text.size() - hint);
        }
    }
    return aux;
}

// Escape closes Mozc's usage view; ordinary candidates use normal selection.
inline bool leaveUsageView(std::string_view inputMethod,
                           const CandidateWord &word,
                           InputContext *inputContext) {
    if (inputMethod != "mozc" || !isUsageDescriptionEntry(word)) {
        return false;
    }
    KeyEvent event(inputContext, Key(FcitxKey_Escape), false);
    inputContext->keyEvent(event);
    return true;
}

inline Text keyboardPreedit(const InputPanel &panel, bool showPreedit) {
    if (!showPreedit) {
        return {};
    }
    // Client-side preedit must remain visible on the keyboard as well.
    return panel.preedit().empty() ? panel.clientPreedit() : panel.preedit();
}

} // namespace fcitx::virtualkeyboardui

#endif
