/*
 * SPDX-FileCopyrightText: 2024 Kentaro Hayashi <hayashi@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDLAYOUT_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDLAYOUT_H_

#include <json-c/json.h>
#include <set>
#include <string>
#include "fcitx-utils/log.h"
#include "virtualkeyboard.h"
#include "virtualkeygeneral.h"

namespace fcitx {
namespace virtualkeyboardui {

class KeyboardLayout {
public:
    KeyboardLayout(const char *jsonPath) : jsonPath_(jsonPath ? jsonPath : "") {
        FCITX_KEYBOARD() << "path of keyboard layout file: " << jsonPath;
        metadata_ = nullptr;
        if (!fs::isreg(jsonPath_.c_str())) {
            FCITX_ERROR() << "Failed to access keyboard layout file (JSON): "
                          << jsonPath_;
            return;
        }
        json_ = json_object_from_file(jsonPath_.c_str());
        if (!json_object_is_type(json_, json_type_array)) {
            FCITX_ERROR() << "Failed to load keyboard layout file (JSON): "
                          << jsonPath_;
        } else {
            metadata_ = json_object_array_get_idx(json_, 0);
        }
    }

    ~KeyboardLayout() {
        FCITX_KEYBOARD_LAYOUT() << "~KeyboardLayout()";
        keys_.clear();
        stateLabels_.clear();
        modeLabels_.clear();
        modeActions_.clear();
        modeOffsets_.clear();
        // decrement the reference count
        json_object_put(json_);
    }
    // Keyboard metadata
    const char *label() { return label_; }
    const char *languageCode() { return languageCode_; }
    // True only when the parsed root is a JSON array. An object, string,
    // number or JSON null root is unusable here: index 0 is metadata and the
    // rest are rows, so a non-array root must not reach load().
    bool hasRoot() const {
        return json_object_is_type(json_, json_type_array);
    }

    int numberOfLayers();
    int layerOffset(size_t offset);

    // ModeSwitchKey
    int numberOfStates();
    const char *stateLabel();

    bool validate();
    bool loadMetadata(size_t offset);
    bool loadKeyLayout(size_t offset);
    bool load(size_t offset);
    std::vector<std::unique_ptr<VirtualKey>> &keys() { return keys_; }
    std::string modeLabel(int mode) {
        return mode >= 0 && static_cast<size_t>(mode) < modeLabels_.size()
                   ? modeLabels_[mode] : std::string();
    }
    std::map<std::string, int> &modeActions() { return modeActions_; }
    std::map<std::string, int> &modeOffsets() { return modeOffsets_; }
    int modeOffsetsFallback(size_t modeIndex,
                            std::map<std::string, int> conditions);

protected:
    std::vector<std::unique_ptr<VirtualKey>> keys_;
    bool parseMetadata(size_t offset);
    double parseDouble(json_object *object);
    bool parseKeyboard(json_object *keyboard, size_t offset);
    bool parseModeSwitchKey(json_object *modeSwitchKey);
    bool parseNormalKey(json_object *modeSwitchKey);
    bool parseMarkKey(json_object *markKey);
    void pushShiftToggleKey(json_object *width);
    void pushKey(const char *klassName, json_object *label, json_object *code,
                 json_object *upperLabel, json_object *keyName,
                 json_object *upperName, json_object *useLabelAsKeyName,
                 json_object *width, json_object *withShift,
                 json_object *zenkakuMark, json_object *isNumberKey);
    void applyScale(json_object *scale, bool newLine);
    void applyWidth(json_object *width);
    void pushDummyKey(json_object *width);
    void pushNormalKey(json_object *label, json_object *code,
                       json_object *upperLabel, json_object *name,
                       json_object *upperName, json_object *useLabelAsKeyName,
                       json_object *width);
    void pushMarkKey(json_object *label, json_object *keyName,
                     json_object *code, json_object *withShift,
                     json_object *width);
    void pushAnthyKanaKey(json_object *label, json_object *code,
                          json_object *keyName, json_object *upperLabel,
                          json_object *upperName, json_object *isNumberKey);

    bool IsNormalKey(json_object *label, json_object *code,
                     json_object *upperLabel, json_object *keyName,
                     json_object *upperName);
    bool IsNormalKeyWithLabelAsKeyName(json_object *label, json_object *code,
                                       json_object *upperLabel,
                                       json_object *useLabelAsKeyName);
    bool IsNormalKeyWithWidth(json_object *label, json_object *code,
                              json_object *upperLabel,
                              json_object *useLabelAsKeyName,
                              json_object *width);

#if DEBUG
    void printJsonObjectType(const char *label, json_object *obj);

#endif

    bool missingKeyboard() {
        if (!label_ && !languageCode_ && startRow_ == 0 && endRow_ == 0 &&
            numberOfLayers_ == 0) {
            return true;
        } else {
            return false;
        }
    };

    bool missingModeSwitchKey() {
        if (numberOfStates_ == 0 && stateLabels_.size() == 0) {
            return true;
        } else {
            return false;
        }
    }

protected:
    // Fetches one of the bundled standard language layout JSON files from
    // the PkgData search directories and returns a layout owning the parsed
    // document, or null on any failure. relativePath is PkgData-relative
    // (e.g. "virtualkeyboardui/virtualkeyboardui-us.json") and must be
    // non-empty, not absolute, free of embedded NUL bytes and free of ".."
    // as a whole path element ("a..b" is a normal name): the standard data
    // is never fetched through an upward traversal, so the entry stays
    // under a scanned PkgData directory even after fs::cleanPath(). This
    // contract belongs to this internal factory only; the layouts.conf and
    // Custom selection helpers keep their own path policy.
    //
    // The first existing entry in StandardPath priority order is pinned
    // with an lstat() check (a broken symlink, a directory or an entry that
    // cannot be proven missing stays pinned and is never bypassed in favour
    // of a lower-priority file with the same name), then opened once with
    // O_NONBLOCK/O_CLOEXEC, proven to be a regular file with fstat() on
    // that same fd, and read from it with a size cap. Only a completed
    // json-c parse followed by nothing but JSON whitespace is adopted, and
    // only when its root is a JSON array. Complete filesystem race
    // protection is not claimed.
    static std::unique_ptr<KeyboardLayout>
    fetchLanguageLayout(const std::string &relativePath);

    // Metadata policy of the strict language loader. The policy is an
    // explicit parameter: a zero or negative expectedStates never means
    // "skip the ModeSwitchKey checks".
    enum class LanguageMetadataPolicy {
        // Existing language keyboards (US/RU/KO/Pinyin/Chewing): the
        // metadata must contain a ModeSwitchKey object whose numberOfStates
        // matches its stateLabel array and the caller's expectedStates.
        RequireModeSwitchKey,
        // Anthy: the standard ja.json has no ModeSwitchKey metadata block,
        // because its Anthy*SwitchKey classes read the AnthyKeyboard state
        // directly. A present ModeSwitchKey member (object or explicit
        // null) is not part of that shape and is rejected, not ignored.
        // expectedStates is unused under this policy, and the generic
        // ModeSwitchKey class must not be in the allowed-class set:
        // loadLayerStrict() rejects that combination before generating.
        AnthyNoModeSwitchKey,
    };

    // Strict layer load for language keyboards that map their own modes to
    // layer numbers. Unlike the tolerant load(), the structure, types and
    // ranges below are checked before anything is adopted, and any skipped
    // key, invalid row or missing layer makes the whole layer fail, so the
    // caller can fall back to its built-in array. Custom metadata validation
    // is not applied here; allowedClasses, expectedStates and the metadata
    // policy come from the calling language keyboard, and the default policy
    // keeps the existing language call sites on the ModeSwitchKey-required
    // contract. Language keyboards reach this through their friend
    // declarations (they hold a separate KeyboardLayout object, and
    // protected access does not cross types); a test probe reaches it by
    // derivation, the same pattern as fetchLanguageLayout() above.
    bool loadLayerStrict(size_t layer,
                         const std::set<std::string> &allowedClasses,
                         int expectedStates,
                         LanguageMetadataPolicy policy =
                             LanguageMetadataPolicy::RequireModeSwitchKey);

private:
    friend class CustomKeyboard;
    friend class UsKeyboard;
    friend class RussianKeyboard;
    friend class HangulKeyboard;
    friend class PinyinKeyboard;
    friend class ChewingKeyboard;
    friend class AnthyKeyboard;
    // Strict Custom requirements do not change the general loader's tolerant
    // metadata/key-skipping contract. Only CustomKeyboard uses this entry point.
    bool validateCustom() const;
    bool validateCustomLayer(size_t layer) const;
    bool loadCustomMode(int mode);
    // Metadata shape required by a language keyboard: array root, Keyboard
    // object, NUL-safe strings, numberOfLayers/layerOffset consistency and
    // no overflow in the conversions the loader performs. The policy then
    // decides the ModeSwitchKey metadata block: required and state-count
    // checked (RequireModeSwitchKey) or rejected when present
    // (AnthyNoModeSwitchKey).
    bool validateLanguageMetadata(size_t layer, int expectedStates,
                                  LanguageMetadataPolicy policy) const;
    // Row shape of one layer, mirroring loadKeyLayout()'s per-row class
    // carry-over: every generated key must use an allowed class and pass the
    // constructor preconditions for that class.
    bool validateLanguageKeyRows(size_t layer,
                                 const std::set<std::string> &allowedClasses) const;
    // A fresh parsing state over the same immutable JSON snapshot. Keys are
    // never copied; each loader owns one json-c reference to the root.
    KeyboardLayout(const KeyboardLayout &source)
        : jsonPath_(source.jsonPath_) {
        // Copy the potentially allocating string before acquiring a raw JSON
        // reference, so a failed construction cannot leak the extra reference.
        json_ = json_object_get(source.json_);
        metadata_ = source.metadata_;
    }
    // Takes ownership of a root that was already parsed from bytes the caller
    // read itself, so no path is opened a second time (see
    // fetchLanguageLayout()).
    KeyboardLayout(json_object *parsedRoot, std::string path);
    KeyboardLayout &operator=(const KeyboardLayout &) = delete;
    bool keyLayoutValid_ = true;
    //
    // [
    //   { /*keyboard metadata; optional*/ },
    //   [ /*row 1*/ ],
    //   /*...*/
    //   [ /*row n*/ ]
    // ]
    //
    json_object *json_ = nullptr;     // points whole JSON tree
    json_object *metadata_ = nullptr; // points optional metadata
    std::string jsonPath_;
    const char *label_ = nullptr;
    const char *languageCode_ = nullptr;
    int numberOfLayers_ = 0;
    int numberOfStates_ = 0;
    double normalKeyDefaultWidth_ = 0.0;
    double markKeyDefaultWidth_ = 0.0;
    bool normalKeyDefaultUseLabelAsKeyName_ = false;
    // CustomModeSwitchKey
    std::vector<std::string> stateLabels_;
    bool updateInputPanel_ = false;
    size_t startRow_ = 0;
    size_t endRow_ = 0;
    size_t currentRow_ = 0;
    size_t currentElement_ = 0;
    std::vector<std::string> modeLabels_;
    std::map<std::string, int> modeActions_;
    std::map<std::string, int> modeOffsets_;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDLAYOUT_H_
