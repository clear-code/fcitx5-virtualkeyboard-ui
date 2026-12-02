/*
 * SPDX-FileCopyrightText: 2024 Kentaro Hayashi <hayashi@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardanthy.h"
#include "virtualkeyboardchewing.h"
#include "virtualkeyboardpinyin.h"
#include "virtualkeyboardcustom.h"
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <limits>
#include <optional>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <fcitx-utils/fs.h>
#include <fcitx-utils/standardpath.h>
#include <fcitx-utils/stringutils.h>

namespace fcitx::virtualkeyboardui {

namespace {

/// The class of a key is only taken from a JSON string. json_object_get_string()
/// returns NULL for a missing member and the JSON text of the value for every
/// other type, so a missing, null or non-string "class" is rejected here
/// instead of being handed to strcmp().
const char *classNameOf(json_object *klass) {
    if (!json_object_is_type(klass, json_type_string)) {
        return nullptr;
    }
    return json_object_get_string(klass);
}

bool customString(json_object *value) {
    return json_object_is_type(value, json_type_string) &&
           json_object_get_string_len(value) > 0 &&
           strlen(json_object_get_string(value)) ==
               static_cast<size_t>(json_object_get_string_len(value));
}

/// Same string-type and embedded-NUL requirements as customString(), but a
/// zero-length value is accepted. Only the keycode-first MarkKey form uses
/// this; every other Custom required string keeps customString().
bool customStringAllowEmpty(json_object *value) {
    if (!json_object_is_type(value, json_type_string)) {
        return false;
    }
    return strlen(json_object_get_string(value)) ==
           static_cast<size_t>(json_object_get_string_len(value));
}

bool customIndex(json_object *value, uint64_t limit) {
    return json_object_is_type(value, json_type_int) &&
           json_object_get_int64(value) >= 0 &&
           static_cast<uint64_t>(json_object_get_int64(value)) < limit;
}

bool customPositiveNumber(json_object *value) {
    return (json_object_is_type(value, json_type_double) ||
            json_object_is_type(value, json_type_int)) &&
           std::isfinite(json_object_get_double(value)) &&
           json_object_get_double(value) > 0;
}

/// json-c reports integers as int64. A value that reaches the loader's int
/// (or uint32_t) variables must survive that conversion without wrapping.
bool languageIntInRange(json_object *value) {
    return json_object_is_type(value, json_type_int) &&
           json_object_get_int64(value) >= 0 &&
           json_object_get_int64(value) <= std::numeric_limits<int>::max();
}

/// The members loadKeyLayout() carries from a properties object to the string
/// keys that follow it in the same row. Their types must match what the key
/// constructors receive: a wrong type either skips the key or hands a NULL or
/// truncated value to a constructor.
bool languageKeyMembers(json_object *item, const char *klassName) {
    for (const auto *name : {"upperLabel", "upperName"}) {
        json_object *value = nullptr;
        if (json_object_object_get_ex(item, name, &value) &&
            !json_object_is_type(value, json_type_string)) {
            return false;
        }
    }
    for (const auto *name : {"withShift", "useLabelAsKeyName"}) {
        json_object *value = nullptr;
        if (json_object_object_get_ex(item, name, &value) &&
            !json_object_is_type(value, json_type_boolean)) {
            return false;
        }
    }
    // Negative width or scale would produce a non-positive key width.
    for (const auto *name : {"width", "scale"}) {
        json_object *value = nullptr;
        if (json_object_object_get_ex(item, name, &value) &&
            !customPositiveNumber(value)) {
            return false;
        }
    }
    if (!strcmp(klassName, "NormalKey")) {
        // Every NormalKey branch in pushNormalKey() needs label, upperLabel
        // and code; without them no key is generated at all.
        if (!json_object_is_type(json_object_object_get(item, "upperLabel"),
                                 json_type_string)) {
            return false;
        }
        if (!languageIntInRange(json_object_object_get(item, "code"))) {
            return false;
        }
    } else if (!strcmp(klassName, "NumberKey")) {
        // NumberKey(number, code): code is optional, but must stay in range.
        json_object *code = nullptr;
        if (json_object_object_get_ex(item, "code", &code) &&
            !languageIntInRange(code)) {
            return false;
        }
    } else if (!strcmp(klassName, "MarkKey")) {
        // pushMarkKey() reads keyName with json_object_get_string(), so the
        // code and withShift forms require the keyName member itself. An
        // empty keyName is the keycode-first form and needs a non-zero code.
        auto *keyName = json_object_object_get(item, "keyName");
        auto *code = json_object_object_get(item, "code");
        if (keyName) {
            if (!customStringAllowEmpty(keyName) ||
                (json_object_get_string_len(keyName) == 0 &&
                 (!code || json_object_get_int64(code) == 0))) {
                return false;
            }
        } else if (code || json_object_object_get(item, "withShift")) {
            return false;
        }
        if (code && !languageIntInRange(code)) {
            return false;
        }
    } else if (!strcmp(klassName, "ChewingNumberKey")) {
        // ChewingNumberKey(label, number, code) is a NormalKey, and pushKey()
        // hands it json_object_get_string() results directly: a missing or
        // JSON null "keyName" can arrive as NULL, which std::string cannot
        // take, and a non-string value arrives as its stringified JSON text
        // instead of the key name. None of them matches the constructor's
        // preconditions, so the type is checked before generating.
        // An empty keyName is not safe either: KeyByNameAndCode turns
        // an empty name_ into the "None" key, so the key would stop sending
        // the number that candidate selection relies on, and its label while
        // selecting candidates would be empty. code follows the NormalKey
        // contract (this key is a NormalKey): required, integer, and inside
        // the loader's int range.
        if (!customString(json_object_object_get(item, "keyName"))) {
            return false;
        }
        if (!languageIntInRange(json_object_object_get(item, "code"))) {
            return false;
        }
    } else if (!strcmp(klassName, "AnthyMarkKey")) {
        // pushKey() hands json_object_get_string() results straight to
        // AnthyMarkKey(keyName, label, zenkakuMark): a missing or JSON null
        // keyName/zenkakuMark can arrive as NULL, which std::string cannot
        // take, and a non-string value arrives as its stringified JSON text
        // instead of the intended name or mark. keyName is the dispatch
        // name (MarkKey("", name)), and label and zenkakuMark are the
        // key's only displays: AnthyMarkKey::label() returns zenkakuMark_
        // or the row label by the zenkaku state. The built-in
        // setTextRomajiKeys()/setMarkKeys() arrays never leave any of the
        // three empty, and an empty name_ would dispatch "None", so all
        // three are required non-empty NUL-safe strings before generating.
        if (!customString(json_object_object_get(item, "keyName"))) {
            return false;
        }
        if (!customString(json_object_object_get(item, "zenkakuMark"))) {
            return false;
        }
    } else if (!strcmp(klassName, "AnthyKanaKey")) {
        // pushAnthyKanaKey() reads keyName, upperLabel and upperName with
        // json_object_get_string() and passes them to std::string, so all
        // three members must exist as NUL-safe strings. An empty
        // upperLabel/upperName stays accepted: the current ja.json and the
        // built-in setTextJisKanaKeys() array use empty strings for keys
        // without Shift information, so that is a Shift-information gap in
        // the data, not an unsafe constructor argument. keyName is the
        // dispatch name and, for isNumberKey, the label shown while
        // selecting candidates (AnthyKanaKey::label()); an empty name_
        // would dispatch "None", so it must be non-empty like
        // ChewingNumberKey's. code follows the NormalKey contract (this
        // key is a NormalKey): required, integer, inside the loader's int
        // range. isNumberKey keeps its existing contract: absent means
        // false, and a present value must be a boolean, because
        // pushAnthyKanaKey() skips the key for any other type.
        if (!customString(json_object_object_get(item, "keyName"))) {
            return false;
        }
        for (const auto *name : {"upperLabel", "upperName"}) {
            if (!customStringAllowEmpty(
                    json_object_object_get(item, name))) {
                return false;
            }
        }
        if (!languageIntInRange(json_object_object_get(item, "code"))) {
            return false;
        }
        json_object *isNumberKey = nullptr;
        if (json_object_object_get_ex(item, "isNumberKey", &isNumberKey) &&
            !json_object_is_type(isNumberKey, json_type_boolean)) {
            return false;
        }
    }
    // ChewingNumPadKey(number), AnthyKanaNumPadKey(number) and the
    // argument-free Pinyin*/Chewing* switch, space, enter and toggle keys
    // and ZenkakuHankakuKey / Anthy*SwitchKey read no members here: the
    // switch, space, enter and toggle constructors take nothing and their
    // label() is fixed, and the two number-pad keys take only the row's
    // label string, checked with the string items below.
    return true;
}

/// Path contract of fetchLanguageLayout(), checked once per call. A path
/// with an embedded NUL would be silently truncated by the C string APIs
/// below, and a ".." element could pull the candidate out of the scanned
/// PkgData directory, so both are rejected. ".." is compared as a whole
/// path element, not as a substring, so ordinary names like "a..b" stay
/// usable. With no ".." element left, fs::cleanPath() cannot move the
/// candidate above the scanned directory, so no post-normalisation check
/// is needed.
bool validLanguageDataPath(const std::string &path) {
    if (path.empty() || path[0] == '/') {
        return false;
    }
    if (path.find('\0') != std::string::npos) {
        return false;
    }
    for (const auto &element :
         stringutils::split(path, "/", stringutils::SplitBehavior::SkipEmpty)) {
        if (element == "..") {
            return false;
        }
    }
    return true;
}

/// Pins the first existing entry in StandardPath's priority order, mirroring
/// resolveLayout() in virtualkeyboardselection.cpp: every candidate is
/// inspected with lstat(), so a broken symlink or a directory counts as an
/// existing entry and shadows lower-priority files with the same name. A
/// check failure that cannot prove the entry missing (anything other than
/// ENOENT/ENOTDIR, e.g. EACCES) also pins the candidate rather than moving
/// on, so an unreadable top entry is never bypassed in favour of a lower
/// file. Only a genuinely missing entry (ENOENT/ENOTDIR) continues the scan.
std::optional<std::string> pinLanguageEntry(const std::string &relativePath) {
    std::optional<std::string> pinned;
    StandardPath::global().scanDirectories(
        StandardPath::Type::PkgData,
        [&](const std::string &directory, bool) {
            const std::string candidate = fs::cleanPath(stringutils::joinPath(
                directory, relativePath));
            struct stat info {};
            if (::lstat(candidate.c_str(), &info) == 0) {
                pinned = candidate;
                return false;
            }
            if (errno != ENOENT && errno != ENOTDIR) {
                pinned = candidate;
                return false;
            }
            return true;
        });
    return pinned;
}

/// Owns the descriptor we opened ourselves. The fd is the object that is
/// fstat()-ed and read below, so the path is never opened a second time.
struct ScopedFd {
    explicit ScopedFd(int fd) : fd_(fd) {}
    ~ScopedFd() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    int fd() const { return fd_; }
    explicit operator bool() const { return fd_ >= 0; }

private:
    int fd_ = -1;
};

/// Reads the pinned fd, never the path again: O_NONBLOCK makes a FIFO return
/// instead of blocking, and S_ISREG rejects directories and other non-regular
/// entries before any read. The bytes are parsed from memory, so the fd
/// checked here is the object actually parsed.
bool readLayoutBytes(int fd, std::vector<char> &bytes) {
    struct stat st {};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        return false;
    }
    constexpr size_t maxBytes = 4 * 1024 * 1024;
    bytes.clear();
    char buffer[4096];
    while (true) {
        const ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n == 0) {
            return true; // EOF of a regular file
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        bytes.insert(bytes.end(), buffer, buffer + n);
        if (bytes.size() > maxBytes) {
            return false;
        }
    }
}

/// Parses the fetched bytes and adopts only a completed parse whose root is
/// a JSON array. json_tokener_parse_ex() can hand back a root even when the
/// parse stopped early, so the tokener's own error state is checked, and the
/// parse must end before the buffer: whatever follows the root must be only
/// JSON whitespace (space, tab, CR, LF). Trailing garbage, a second JSON
/// document, an embedded NUL after the root or a truncated input are all
/// rejected. Root and tokener are released on every failure path.
json_object *parseLayoutBytes(const std::vector<char> &bytes) {
    // readLayoutBytes caps the input far below INT_MAX; guard the int length
    // conversion explicitly anyway.
    if (bytes.empty() ||
        bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return nullptr;
    }
    json_tokener *tokener = json_tokener_new();
    if (!tokener) {
        return nullptr;
    }
    json_object *root = json_tokener_parse_ex(
        tokener, bytes.data(), static_cast<int>(bytes.size()));
    const bool complete =
        json_tokener_get_error(tokener) == json_tokener_success;
    const size_t parseEnd = json_tokener_get_parse_end(tokener);
    json_tokener_free(tokener);
    // A root obtained without a completed parse is never adopted, even if
    // json-c produced one.
    if (!root || !complete || parseEnd > bytes.size()) {
        json_object_put(root);
        return nullptr;
    }
    for (size_t i = parseEnd; i < bytes.size(); ++i) {
        const char c = bytes[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            json_object_put(root);
            return nullptr;
        }
    }
    if (!json_object_is_type(root, json_type_array)) {
        json_object_put(root);
        return nullptr;
    }
    return root;
}

} // namespace

KeyboardLayout::KeyboardLayout(json_object *parsedRoot, std::string path)
    : jsonPath_(std::move(path)) {
    FCITX_KEYBOARD() << "path of keyboard layout file: " << jsonPath_;
    // The reference is owned here from now on; the caller released it.
    json_ = parsedRoot;
    metadata_ = nullptr;
    if (!json_object_is_type(json_, json_type_array)) {
        FCITX_ERROR() << "Failed to load keyboard layout file (JSON): "
                      << jsonPath_;
    } else {
        metadata_ = json_object_array_get_idx(json_, 0);
    }
}

std::unique_ptr<KeyboardLayout>
KeyboardLayout::fetchLanguageLayout(const std::string &relativePath) {
    if (!validLanguageDataPath(relativePath)) {
        FCITX_ERROR() << "Rejected standard language layout path: "
                      << relativePath;
        return nullptr;
    }
    // StandardPath::open() skips a candidate whose ::open() fails, so a
    // broken symlink at the top would fall through to a lower-priority
    // file with the same name. The language layout spec instead pins the
    // first existing entry (see pinLanguageEntry()): if that entry cannot
    // be opened or is not a regular file, the caller falls back to its
    // built-in arrays and the lower-priority search is never resumed. If
    // the entry disappears or changes after pinning, open()/fstat() fail
    // the same way; complete filesystem race protection is not claimed.
    const auto entry = pinLanguageEntry(relativePath);
    if (!entry) {
        FCITX_KEYBOARD() << "No standard language layout file was found: "
                         << relativePath;
        return nullptr;
    }
    ScopedFd fd(::open(entry->c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
    if (!fd) {
        FCITX_KEYBOARD() << "Unusable standard language layout entry: "
                         << *entry;
        return nullptr;
    }
    std::vector<char> bytes;
    if (!readLayoutBytes(fd.fd(), bytes)) {
        FCITX_KEYBOARD() << "Unusable standard language layout entry: "
                         << *entry;
        return nullptr;
    }
    json_object *root = parseLayoutBytes(bytes);
    if (!root) {
        FCITX_KEYBOARD() << "Unusable standard language layout data: "
                         << *entry;
        return nullptr;
    }
    // Own the parsed root until the layout object takes it over, so a
    // failed allocation cannot leak it.
    std::unique_ptr<json_object, decltype(&json_object_put)> owner(root,
                                                                   &json_object_put);
    // new, not make_unique: the constructor is private and friend access
    // does not propagate into std::make_unique's instantiation.
    auto candidate = std::unique_ptr<KeyboardLayout>(
        new KeyboardLayout(owner.get(), *entry));
    owner.release();
    if (!candidate->hasRoot()) {
        FCITX_KEYBOARD() << "Unusable standard language layout file: "
                         << *entry;
        return nullptr;
    }
    return candidate;
}

bool KeyboardLayout::validateLanguageMetadata(size_t layer,
                                              int expectedStates,
                                              LanguageMetadataPolicy policy) const {
    if (!json_object_is_type(json_, json_type_array) ||
        !json_object_is_type(metadata_, json_type_object)) {
        return false;
    }
    auto *keyboard = json_object_object_get(metadata_, "Keyboard");
    if (!json_object_is_type(keyboard, json_type_object) ||
        !customString(json_object_object_get(keyboard, "label")) ||
        !customString(json_object_object_get(keyboard, "languageCode"))) {
        return false;
    }
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    auto *count = json_object_object_get(keyboard, "numberOfLayers");
    if (!json_object_is_type(offsets, json_type_array) ||
        !languageIntInRange(count) || json_object_get_int64(count) <= 0 ||
        static_cast<uint64_t>(json_object_get_int64(count)) !=
            json_object_array_length(offsets)) {
        return false;
    }
    // parseKeyboard() turns these into size_t rows, so every offset must be
    // an in-range integer below the row count and strictly ascending.
    const size_t rows = json_object_array_length(json_);
    size_t previous = 0;
    for (size_t i = 0; i < json_object_array_length(offsets); ++i) {
        auto *offset = json_object_array_get_idx(offsets, i);
        if (!customIndex(offset, rows) ||
            static_cast<size_t>(json_object_get_int64(offset)) <= previous) {
            return false;
        }
        previous = json_object_get_int64(offset);
    }
    if (layer >= json_object_array_length(offsets)) {
        return false;
    }
    // Metadata defaults applied to every key of the layer.
    for (const auto *name : {"NormalKey", "MarkKey"}) {
        json_object *defaults = nullptr;
        if (!json_object_object_get_ex(metadata_, name, &defaults)) {
            continue;
        }
        if (!json_object_is_type(defaults, json_type_object)) {
            return false;
        }
        json_object *width = nullptr;
        if (json_object_object_get_ex(defaults, "width", &width) &&
            !customPositiveNumber(width)) {
            return false;
        }
        json_object *useLabel = nullptr;
        if (!strcmp(name, "NormalKey") &&
            json_object_object_get_ex(defaults, "useLabelAsKeyName",
                                      &useLabel) &&
            !json_object_is_type(useLabel, json_type_boolean)) {
            return false;
        }
    }
    // json_object_object_get() returns NULL for an explicit null member
    // too (json-c stores a null object member as a NULL value), so the
    // presence of the member itself is taken from json_object_object_get_ex.
    json_object *modes = nullptr;
    const bool hasModes =
        json_object_object_get_ex(metadata_, "ModeSwitchKey", &modes);
    if (policy == LanguageMetadataPolicy::AnthyNoModeSwitchKey) {
        // The Anthy policy is defined for the standard ja.json shape, which
        // carries no ModeSwitchKey metadata block: the Anthy*SwitchKey
        // classes read the AnthyKeyboard state directly and no
        // stateLabel(currentIndex) lookup happens. A present member
        // (object or explicit null) is outside that shape, and its state
        // count could not be compared against the AnthyKeyboard modes, so
        // it is rejected here rather than silently ignored.
        return !hasModes;
    }
    // ModeSwitchKey: pushKey() builds it from numberOfStates and stateLabels,
    // and fillLayout() reads stateLabel(currentIndex). A mismatch would be
    // out-of-bounds at draw time, so the count must match the labels and the
    // calling language keyboard's modes before adoption. An explicit null
    // member stays rejected here as before: json_object_is_type(NULL, ...)
    // is false for anything but json_type_null.
    if (!json_object_is_type(modes, json_type_object)) {
        return false;
    }
    auto *states = json_object_object_get(modes, "numberOfStates");
    auto *labels = json_object_object_get(modes, "stateLabel");
    if (!languageIntInRange(states) || json_object_get_int64(states) <= 0 ||
        static_cast<int>(json_object_get_int64(states)) != expectedStates ||
        !json_object_is_type(labels, json_type_array) ||
        static_cast<uint64_t>(json_object_get_int64(states)) !=
            json_object_array_length(labels)) {
        return false;
    }
    for (size_t i = 0; i < json_object_array_length(labels); ++i) {
        if (!customString(json_object_array_get_idx(labels, i))) {
            return false;
        }
    }
    json_object *update = nullptr;
    if (json_object_object_get_ex(modes, "updateInputPanel", &update) &&
        !json_object_is_type(update, json_type_boolean)) {
        return false;
    }
    // A mode array is not required for a keyboard that picks its own layers,
    // but a present one must stay well formed and must not disagree with the
    // number of states.
    json_object *mode = nullptr;
    if (json_object_object_get_ex(modes, "mode", &mode)) {
        if (!json_object_is_type(mode, json_type_array) ||
            json_object_array_length(mode) !=
                static_cast<size_t>(json_object_get_int64(states))) {
            return false;
        }
        for (size_t i = 0; i < json_object_array_length(mode); ++i) {
            auto *element = json_object_array_get_idx(mode, i);
            if (!json_object_is_type(element, json_type_object) ||
                !customString(json_object_object_get(element, "label"))) {
                return false;
            }
            json_object *value = nullptr;
            if (json_object_object_get_ex(element, "layer", &value) &&
                !customIndex(value, json_object_array_length(offsets))) {
                return false;
            }
            if (json_object_object_get_ex(element, "next", &value) &&
                !customString(value)) {
                return false;
            }
        }
    }
    return true;
}

bool KeyboardLayout::validateLanguageKeyRows(
    size_t layer, const std::set<std::string> &allowedClasses) const {
    auto *keyboard = json_object_object_get(metadata_, "Keyboard");
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    const size_t start =
        json_object_get_int64(json_object_array_get_idx(offsets, layer));
    const size_t end = layer + 1 < json_object_array_length(offsets)
        ? json_object_get_int64(json_object_array_get_idx(offsets, layer + 1))
        : json_object_array_length(json_);
    for (size_t row = start; row < end; ++row) {
        auto *elements = json_object_array_get_idx(json_, row);
        if (!json_object_is_type(elements, json_type_array)) {
            return false;
        }
        // loadKeyLayout() keeps the class of the last properties object for
        // the string keys that follow it, and clears it on an invalid class.
        json_object *klass = nullptr;
        for (size_t i = 0; i < json_object_array_length(elements); ++i) {
            auto *item = json_object_array_get_idx(elements, i);
            if (json_object_is_type(item, json_type_object)) {
                auto *member = json_object_object_get(item, "class");
                const char *klassName = classNameOf(member);
                if (!klassName || !allowedClasses.count(klassName)) {
                    return false;
                }
                klass = member;
                if (!languageKeyMembers(item, klassName)) {
                    return false;
                }
            } else if (json_object_is_type(item, json_type_string)) {
                const char *klassName = classNameOf(klass);
                if (!klassName || !allowedClasses.count(klassName)) {
                    return false;
                }
                // The string is the key's label: NUL-safe, empty allowed for
                // the label-only forms. ChewingNumberKey, ChewingNumPadKey,
                // AnthyMarkKey and AnthyKanaNumPadKey are the exception:
                // pushKey() passes this string straight to their label or
                // number strings, which are the key's only display and, for
                // ChewingNumPadKey and AnthyKanaNumPadKey, also the commit
                // text and the key name. For AnthyMarkKey the string is the
                // hankakuMark_ that AnthyMarkKey::label() shows whenever the
                // zenkaku state is off. An empty one would show nothing,
                // commit nothing or dispatch "None"; the built-in arrays
                // never generate such a key.
                if (!strcmp(klassName, "ChewingNumberKey") ||
                    !strcmp(klassName, "ChewingNumPadKey") ||
                    !strcmp(klassName, "AnthyMarkKey") ||
                    !strcmp(klassName, "AnthyKanaNumPadKey")) {
                    if (!customString(item)) {
                        return false;
                    }
                } else if (!customStringAllowEmpty(item)) {
                    return false;
                }
            } else {
                return false;
            }
        }
    }
    return true;
}

bool KeyboardLayout::validateCustom() const {
    if (!json_object_is_type(json_, json_type_array) ||
        !json_object_is_type(metadata_, json_type_object)) {
        return false;
    }
    auto *keyboard = json_object_object_get(metadata_, "Keyboard");
    auto *modes = json_object_object_get(metadata_, "ModeSwitchKey");
    if (!json_object_is_type(keyboard, json_type_object) ||
        !json_object_is_type(modes, json_type_object) ||
        !customString(json_object_object_get(keyboard, "label")) ||
        !customString(json_object_object_get(keyboard, "languageCode"))) {
        return false;
    }
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    auto *count = json_object_object_get(keyboard, "numberOfLayers");
    if (!json_object_is_type(offsets, json_type_array) ||
        !json_object_is_type(count, json_type_int) ||
        json_object_get_int64(count) <= 0 ||
        json_object_get_int64(count) > std::numeric_limits<int>::max() ||
        static_cast<uint64_t>(json_object_get_int64(count)) !=
            json_object_array_length(offsets)) {
        return false;
    }
    const size_t layers = json_object_array_length(offsets);
    size_t previous = 0;
    for (size_t i = 0; i < layers; ++i) {
        auto *offset = json_object_array_get_idx(offsets, i);
        if (!customIndex(offset, json_object_array_length(json_)) ||
            static_cast<size_t>(json_object_get_int64(offset)) <= previous) {
            return false;
        }
        previous = json_object_get_int64(offset);
    }
    auto *states = json_object_object_get(modes, "numberOfStates");
    auto *labels = json_object_object_get(modes, "stateLabel");
    auto *actions = json_object_object_get(modes, "mode");
    if (!json_object_is_type(states, json_type_int) ||
        json_object_get_int64(states) <= 0 ||
        json_object_get_int64(states) > std::numeric_limits<int>::max() ||
        !json_object_is_type(labels, json_type_array) ||
        !json_object_is_type(actions, json_type_array) ||
        static_cast<uint64_t>(json_object_get_int64(states)) !=
            json_object_array_length(labels) ||
        json_object_array_length(labels) != json_object_array_length(actions)) {
        return false;
    }
    json_object *update = nullptr;
    if (json_object_object_get_ex(modes, "updateInputPanel", &update) &&
        !json_object_is_type(update, json_type_boolean)) {
        return false;
    }
    std::set<std::string> names;
    for (size_t i = 0; i < json_object_array_length(actions); ++i) {
        auto *action = json_object_array_get_idx(actions, i);
        if (!json_object_is_type(action, json_type_object) ||
            !customString(json_object_array_get_idx(labels, i))) {
            return false;
        }
        auto *label = json_object_object_get(action, "label");
        auto *next = json_object_object_get(action, "next");
        if (!customString(label) || !customString(next) ||
            !names.insert(json_object_get_string(label)).second ||
            !customIndex(json_object_object_get(action, "layer"), layers)) {
            return false;
        }
        json_object *group = nullptr;
        if (json_object_object_get_ex(action, "group", &group) &&
            (!json_object_is_type(group, json_type_int) ||
             json_object_get_int64(group) < 0 ||
             json_object_get_int64(group) > std::numeric_limits<int>::max())) {
            return false;
        }
        json_object *conditions = nullptr;
        if (json_object_object_get_ex(action, "conditions", &conditions)) {
            if (!json_object_is_type(conditions, json_type_object)) {
                return false;
            }
            json_object_object_foreach(conditions, key, value) {
                (void)key;
                if (!json_object_is_type(value, json_type_int) ||
                    json_object_get_int64(value) < std::numeric_limits<int>::min() ||
                    json_object_get_int64(value) > std::numeric_limits<int>::max()) {
                    return false;
                }
            }
        }
    }
    for (size_t i = 0; i < json_object_array_length(actions); ++i) {
        auto *action = json_object_array_get_idx(actions, i);
        if (!names.count(json_object_get_string(json_object_object_get(action, "next")))) {
            return false;
        }
    }
    for (const auto *name : {"NormalKey", "MarkKey"}) {
        json_object *defaults = nullptr;
        if (!json_object_object_get_ex(metadata_, name, &defaults)) {
            continue;
        }
        if (!json_object_is_type(defaults, json_type_object)) {
            return false;
        }
        json_object *width = nullptr;
        if (json_object_object_get_ex(defaults, "width", &width) &&
            !customPositiveNumber(width)) {
            return false;
        }
        json_object *useLabel = nullptr;
        if (!strcmp(name, "NormalKey") &&
            json_object_object_get_ex(defaults, "useLabelAsKeyName", &useLabel) &&
            !json_object_is_type(useLabel, json_type_boolean)) {
            return false;
        }
    }
    return true;
}

bool KeyboardLayout::validateCustomLayer(size_t layer) const {
    auto *keyboard = json_object_object_get(metadata_, "Keyboard");
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    if (layer >= json_object_array_length(offsets)) {
        return false;
    }
    const size_t start = json_object_get_int64(json_object_array_get_idx(offsets, layer));
    const size_t end = layer + 1 < json_object_array_length(offsets)
        ? json_object_get_int64(json_object_array_get_idx(offsets, layer + 1))
        : json_object_array_length(json_);
    // Language-specific keys and the built-in ModeSwitchKey require a different
    // I18nKeyboard subtype. Custom accepts only general keys and its own switch.
    static const std::set<std::string> classes = {
        "NormalKey", "DummyKey", "EmptyKey", "ShiftToggleKey", "LanguageSwitchKey",
        "NumberKey", "BackSpaceKey", "SpaceKey", "EnterKey", "MarkKey",
        "UpKey", "DownKey", "LeftKey", "RightKey", "CustomModeSwitchKey"};
    for (size_t i = start; i < end; ++i) {
        auto *row = json_object_array_get_idx(json_, i);
        if (!json_object_is_type(row, json_type_array)) {
            return false;
        }
        bool hasClass = false;
        for (size_t j = 0; j < json_object_array_length(row); ++j) {
            auto *item = json_object_array_get_idx(row, j);
            if (json_object_is_type(item, json_type_string)) {
                if (!hasClass) {
                    return false;
                }
            } else if (json_object_is_type(item, json_type_object)) {
                auto *klass = json_object_object_get(item, "class");
                if (!customString(klass) || !classes.count(json_object_get_string(klass))) {
                    return false;
                }
                hasClass = true;
                for (const auto *name : {"upperLabel", "keyName", "upperName"}) {
                    json_object *value = nullptr;
                    if (json_object_object_get_ex(item, name, &value) &&
                        !json_object_is_type(value, json_type_string)) {
                        return false;
                    }
                }
                for (const auto *name : {"withShift", "useLabelAsKeyName"}) {
                    json_object *value = nullptr;
                    if (json_object_object_get_ex(item, name, &value) &&
                        !json_object_is_type(value, json_type_boolean)) {
                        return false;
                    }
                }
                json_object *code = nullptr;
                if (json_object_object_get_ex(item, "code", &code) &&
                    !customIndex(code, uint64_t{1} << 32)) {
                    return false;
                }
                // MarkKey's keyName, when present, must be NUL-free. An empty
                // keyName is the keycode-first form: KeyByNameAndCode maps an
                // empty name to "None" and keeps the XKB keycode, so it is
                // accepted only with a non-zero code. The code type and the
                // uint32_t bound are the shared checks applied above. The
                // code/withShift constructors additionally require the name
                // member itself; a label-only MarkKey stays keyName-free.
                if (!strcmp(json_object_get_string(klass), "MarkKey")) {
                    auto *name = json_object_object_get(item, "keyName");
                    if ((name && !customStringAllowEmpty(name)) ||
                        (!name &&
                         (code || json_object_object_get(item, "withShift"))) ||
                        (name && json_object_get_string_len(name) == 0 &&
                         (!code || json_object_get_int64(code) == 0))) {
                        return false;
                    }
                }
                for (const auto *name : {"width", "scale"}) {
                    json_object *value = nullptr;
                    if (json_object_object_get_ex(item, name, &value) &&
                        !customPositiveNumber(value)) {
                        return false;
                    }
                }
            } else {
                return false;
            }
        }
    }
    return true;
}

bool KeyboardLayout::loadCustomMode(int mode) {
    if (!validateCustom() || !loadMetadata(0) || modeLabel(mode).empty()) {
        FCITX_ERROR() << "Invalid Custom keyboard metadata: " << jsonPath_;
        return false;
    }
    const int layer = modeOffsetsFallback(mode, {});
    if (layer < 0 || !validateCustomLayer(layer) ||
        !parseKeyboard(json_object_object_get(metadata_, "Keyboard"), layer) ||
        !loadKeyLayout(layer) ||
        !keyLayoutValid_ || keys_.empty()) {
        FCITX_ERROR() << "Invalid Custom keyboard layout or layer: " << jsonPath_;
        return false;
    }
    for (const auto &key : keys_) {
        if (!std::isfinite(key->width()) || key->width() <= 0) {
            return false;
        }
    }
    return true;
}

bool KeyboardLayout::loadLayerStrict(size_t layer,
                                     const std::set<std::string> &allowedClasses,
                                     int expectedStates,
                                     LanguageMetadataPolicy policy) {
    // A policy and allowed-class set that contradict each other are a
    // caller bug, not data: under the Anthy policy there is no
    // ModeSwitchKey metadata, so a generic ModeSwitchKey in the allowed
    // set could only ever be built from empty state labels. Reject the
    // combination before anything is generated.
    if (policy == LanguageMetadataPolicy::AnthyNoModeSwitchKey &&
        allowedClasses.count("ModeSwitchKey")) {
        FCITX_KEYBOARD_LAYOUT() << "Rejected before adoption: layer " << layer;
        return false;
    }
    // Nothing is parsed or adopted until the structure, types and ranges are
    // confirmed, so a state-count mismatch cannot reach fillLayout() as an
    // out-of-bounds stateLabel() lookup.
    if (!validateLanguageMetadata(layer, expectedStates, policy) ||
        !validateLanguageKeyRows(layer, allowedClasses)) {
        FCITX_KEYBOARD_LAYOUT() << "Rejected before adoption: layer " << layer;
        return false;
    }
    // The tolerant load() ignores loadMetadata()'s result, so this path calls
    // the two halves itself and requires each of them to succeed.
    try {
        stateLabels_.clear();
        modeLabels_.clear();
        if (!loadMetadata(layer) || !loadKeyLayout(layer)) {
            return false;
        }
    } catch (...) {
        FCITX_ERROR() << "Something weird happen in loadLayerStrict("
                      << layer << ")";
        return false;
    }
    if (!keyLayoutValid_ || keys_.empty()) {
        return false;
    }
    for (const auto &key : keys_) {
        if (!std::isfinite(key->width()) || key->width() <= 0) {
            return false;
        }
    }
    return true;
}

#if DEBUG
void KeyboardLayout::printJsonObjectType(const char *label, json_object *obj) {
    json_type type = json_object_get_type(obj);
    switch (type) {
    case json_type_null:
        FCITX_KEYBOARD_LAYOUT() << label << ": (null)";
        break;
    case json_type_boolean:
        FCITX_KEYBOARD_LAYOUT() << label << ": (boolean)";
        break;
    case json_type_double:
        FCITX_KEYBOARD_LAYOUT() << label << ": (double)";
        break;
    case json_type_int:
        FCITX_KEYBOARD_LAYOUT() << label << ": (int)";
        break;
    case json_type_object:
        FCITX_KEYBOARD_LAYOUT() << label << ": (object)";
        break;
    case json_type_array:
        FCITX_KEYBOARD_LAYOUT() << label << ": (array)";
        break;
    case json_type_string:
        FCITX_KEYBOARD_LAYOUT() << label << ": (string)";
        break;
    }
}
#endif

bool KeyboardLayout::parseKeyboard(json_object *keyboard, size_t offset) {
    FCITX_KEYBOARD_LAYOUT()
        << "KeyboardLayout::parseKeyboard(" << offset << ")";
    if (json_object_is_type(keyboard, json_type_null)) {
        FCITX_ERROR() << "Keyboard must not be null";
        return false;
    }
    json_object *layers = json_object_object_get(keyboard, "layerOffset");
    json_object *label = json_object_object_get(keyboard, "label");
    json_object *languageCode =
        json_object_object_get(keyboard, "languageCode");
    json_object *numberOfLayers =
        json_object_object_get(keyboard, "numberOfLayers");
    if (json_object_is_type(layers, json_type_null)) {
        FCITX_ERROR() << "Keyboard.layerOffset must be set";
    } else if (!json_object_is_type(layers, json_type_array)) {
        FCITX_ERROR() << "Keyboard.layerOffset must be array";
    } else {
        if (offset >= json_object_array_length(layers)) {
            FCITX_ERROR() << "offset: " << offset
                          << " must be less than size of Keyboard.layerOffset: "
                          << json_object_array_length(layers);
        } else {
            json_object *value = json_object_array_get_idx(layers, offset);
            if (!json_object_is_type(value, json_type_int)) {
                FCITX_ERROR()
                    << "Keyboard.layerOffset[" << offset << "] must be integer";
            } else {
                startRow_ = json_object_get_int64(value);
                FCITX_KEYBOARD_LAYOUT()
                    << "The value of starting row: " << startRow_
                    << " is fetched from offset: " << offset;
                if (offset + 1 < json_object_array_length(layers)) {
                    value = json_object_array_get_idx(layers, offset + 1);
                    endRow_ = json_object_get_int64(value);
                } else {
                    endRow_ = json_object_array_length(json_);
                }
                FCITX_KEYBOARD_LAYOUT()
                    << "The value of end row: " << endRow_
                    << " is fetched from offset: " << offset;
            }
        }
    }
    if (json_object_is_type(label, json_type_null)) {
        FCITX_ERROR() << "Keyboard.label must be set";
    } else if (!json_object_is_type(label, json_type_string)) {
        FCITX_ERROR() << "Keyboard.label must be string";
    } else {
        label_ = json_object_get_string(label);
    }
    if (json_object_is_type(languageCode, json_type_null)) {
        FCITX_ERROR() << "Keyboard.languageCode must be set";
    } else if (!json_object_is_type(languageCode, json_type_string)) {
        FCITX_ERROR() << "Keyboard.languageCode must be string";
    } else {
        languageCode_ = json_object_get_string(languageCode);
    }
    if (json_object_is_type(numberOfLayers, json_type_null)) {
        FCITX_ERROR() << "Keyboard.numberOfLayers must be set";
    } else if (!json_object_is_type(numberOfLayers, json_type_int)) {
        FCITX_ERROR() << "Keyboard.numberOfLayers must be integer";
    } else {
        numberOfLayers_ = json_object_get_int64(numberOfLayers);
    }
    return true;
}

bool KeyboardLayout::parseModeSwitchKey(json_object *modeSwitchKey) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::parseModeSwitchKey()";
    if (json_object_is_type(modeSwitchKey, json_type_null)) {
        FCITX_ERROR() << "ModeSwitchKey must not be null";
        return false;
    }
    json_object *numberOfStates =
        json_object_object_get(modeSwitchKey, "numberOfStates");
    if (json_object_is_type(numberOfStates, json_type_null)) {
        FCITX_ERROR() << "ModeSwitchKey.numberOfStates must be set";
    } else if (!json_object_is_type(numberOfStates, json_type_int)) {
        FCITX_ERROR() << "ModeSwitchKey.numberOfStates must be integer";
    } else {
        numberOfStates_ = json_object_get_int64(numberOfStates);
    }
    FCITX_KEYBOARD_LAYOUT() << "numberOfStates: " << numberOfStates_;
    json_object *stateLabel =
        json_object_object_get(modeSwitchKey, "stateLabel");
    if (json_object_is_type(stateLabel, json_type_null)) {
        FCITX_ERROR() << "ModeSwitchKey.stateLabel must be set";
    } else if (!json_object_is_type(stateLabel, json_type_array)) {
        FCITX_ERROR() << "ModeSwitchKey.stateLabel must be array";
    } else {
        for (size_t i = 0; i < json_object_array_length(stateLabel); i++) {
            json_object *value = json_object_array_get_idx(stateLabel, i);
            if (!json_object_is_type(value, json_type_string)) {
                FCITX_ERROR()
                    << "ModeSwitchKey.stateLabel[" << i << "] must be string";
            } else {
                stateLabels_.push_back(json_object_get_string(value));
            }
        }
    }
    if (numberOfStates_ != (int)stateLabels_.size()) {
        FCITX_ERROR() << "The number of stateLabel and numberOfStates must "
                         "be same. numberOfStates: "
                      << numberOfStates_
                      << " stateLabel: " << stateLabels_.size();
    }
    json_object *updateInputPanel =
        json_object_object_get(modeSwitchKey, "updateInputPanel");
    if (json_object_is_type(updateInputPanel, json_type_null)) {
    } else if (!json_object_is_type(updateInputPanel, json_type_boolean)) {
        FCITX_ERROR() << "ModeSwitchKey.updateInputPanel must be boolean";
    } else {
        updateInputPanel_ = json_object_get_boolean(updateInputPanel);
    }

    json_object *mode = json_object_object_get(modeSwitchKey, "mode");
    if (json_object_is_type(mode, json_type_null)) {
        // Language keyboards pick layers themselves, so a missing mode
        // array is not an error for them. Custom still rejects it:
        // validateCustom() requires a mode array and loadCustomMode()
        // fails when modeLabel() is empty.
        FCITX_KEYBOARD_LAYOUT() << "ModeSwitchKey.mode is not set";
    } else if (!json_object_is_type(mode, json_type_array)) {
        FCITX_ERROR() << "ModeSwitchKey.mode must be array";
    } else {
        // collect model labels
        for (size_t i = 0; i < json_object_array_length(mode); i++) {
            json_object *element = json_object_array_get_idx(mode, i);
            if (!json_object_is_type(element, json_type_object)) {
                FCITX_ERROR()
                    << "ModeSwitchKey.mode[" << i << "] must be object";
            } else {
                json_object_object_foreach(element, key, val) {
                    if (!strcmp(key, "label")) {
                        if (json_object_is_type(val, json_type_string)) {
                            modeLabels_.push_back(json_object_get_string(val));
                        }
                    }
                }
            }
        }
        for (size_t i = 0; i < json_object_array_length(mode); i++) {
            json_object *element = json_object_array_get_idx(mode, i);
            if (!json_object_is_type(element, json_type_object)) {
                FCITX_ERROR()
                    << "ModeSwitchKey.mode[" << i << "] must be object";
            } else {
                const char *label = nullptr;
                int layer = -1;
                int next = -1;
                json_object_object_foreach(element, key, val) {
                    if (!strcmp(key, "label")) {
                        label = json_object_get_string(val);
                    } else if (!strcmp(key, "next")) {
                        if (!json_object_is_type(val, json_type_string)) {
                            continue;
                        }
                        std::string target =
                            std::string(json_object_get_string(val));
                        for (size_t j = 0; j < modeLabels_.size(); j++) {
                            if (modeLabels_[j] == target) {
                                next = j;
                            }
                        }
                    } else if (!strcmp(key, "layer")) {
                        layer = json_object_get_int64(val);
                    }
                }
                if (label) {
                    if (layer < 0) {
                        FCITX_ERROR() << "no matched ModeSwitchKey.mode[" << i
                                      << "].label and layer";
                    } else {
                        modeOffsets_.insert(
                            std::make_pair(std::string(label), layer));
                    }
                    if (next < 0) {
                        FCITX_ERROR() << "no matched ModeSwitchKey.mode[" << i
                                      << "].label and next action";
                    } else {
                        modeActions_.insert(
                            std::make_pair(std::string(label), next));
                    }
                } else {
                    FCITX_KEYBOARD_LAYOUT() << "no matched ModeSwitchKey.mode["
                                            << i << "].label and layer";
                }
            }
        }
    }

    return true;
}

int KeyboardLayout::modeOffsetsFallback(size_t modeIndex,
                                        std::map<std::string, int> conditions) {
    // get current label
    std::string label = modeLabel(modeIndex);
    int defaultOffset = -1;
    int defaultGroup = -1;
    // parse ModeSwitchKey
    json_object *modeSwitchKey =
        json_object_object_get(metadata_, "ModeSwitchKey");
    json_object *mode = json_object_object_get(modeSwitchKey, "mode");

    if (!json_object_is_type(mode, json_type_array)) {
        FCITX_ERROR() << "ModeSwitchKey.mode must be array";
    } else {
        for (size_t i = modeIndex; i < json_object_array_length(mode); i++) {
            json_object *element = json_object_array_get_idx(mode, i);
            if (json_object_is_type(element, json_type_null)) {
                FCITX_KEYBOARD_LAYOUT()
                    << "ModeSwitchKey.mode[" << i << "] is missing";
            } else if (!json_object_is_type(element, json_type_object)) {
                FCITX_ERROR() << "ModeSwitchKey.mode must be array";
            } else {
                // layer
                json_object *layer = json_object_object_get(element, "layer");
                int layerValue = -1;
                if (json_object_is_type(layer, json_type_null)) {
                    FCITX_KEYBOARD_LAYOUT()
                        << "ModeSwitchKey.mode[" << i << "].layer is missing";
                } else if (!json_object_is_type(layer, json_type_int)) {
                    FCITX_ERROR() << "ModeSwitchKey.mode[" << i
                                  << "].layer must be integer";
                } else {
                    layerValue = json_object_get_int64(layer);
                }

                // group
                json_object *group = json_object_object_get(element, "group");
                int groupValue = -1;
                if (json_object_is_type(group, json_type_null)) {
                    FCITX_KEYBOARD_LAYOUT()
                        << "ModeSwitchKey.mode[" << i << "].group is missing";
                } else if (!json_object_is_type(group, json_type_int)) {
                    FCITX_ERROR() << "ModeSwitchKey.mode[" << i
                                  << "].group must be integer";
                } else {
                    groupValue = json_object_get_int64(group);
                }

                if (i == modeIndex) {
                    defaultGroup = groupValue;
                    defaultOffset = layerValue;
                } else {
                    if (groupValue != defaultGroup) {
                        // return last matched offset
                        return defaultOffset;
                    }
                }
                json_object *cond =
                    json_object_object_get(element, "conditions");
                if (json_object_is_type(cond, json_type_null)) {
                    // no conditions,
                    return defaultOffset;
                } else if (!json_object_is_type(cond, json_type_object)) {
                    FCITX_ERROR() << "ModeSwitchKey.mode[" << i
                                  << "].conditions must be object";
                } else {
                    // search whether keyboard internal conditions match to
                    // keyboard layout definition
                    bool found = true;
                    json_object_object_foreach(cond, key, value) {
                        if (json_object_is_type(value, json_type_null)) {
                        } else if (!json_object_is_type(value, json_type_int)) {
                        } else {
                            int condValue = json_object_get_int64(value);
                            if (conditions.count(key) &&
                                conditions[key] == condValue) {
                            } else {
                                found = false;
                            }
                        }
                    }
                    if (found) {
                        defaultOffset = layerValue;
                    }
                }
            }
        }
    }
    return defaultOffset;
}

bool KeyboardLayout::parseNormalKey(json_object *normalKey) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::parseNormalKey()";
    if (json_object_is_type(normalKey, json_type_null)) {
        FCITX_ERROR() << "NormalKey must not be null";
        return false;
    }
    json_object *width = json_object_object_get(normalKey, "width");
    if (json_object_is_type(width, json_type_null)) {
        FCITX_ERROR() << "NormalKey.width must be set";
    } else if (json_object_is_type(width, json_type_double)) {
        normalKeyDefaultWidth_ = json_object_get_double(width);
    } else if (json_object_is_type(width, json_type_int)) {
        normalKeyDefaultWidth_ = json_object_get_int64(width);
        FCITX_KEYBOARD_LAYOUT() << "NormalKey.width(fallback to integer): "
                                << normalKeyDefaultWidth_;
    } else {
        FCITX_ERROR() << "NormalKey.width must be double";
    }
    json_object *useLabelAsKeyName =
        json_object_object_get(normalKey, "useLabelAsKeyName");
    if (json_object_is_type(useLabelAsKeyName, json_type_null)) {
        FCITX_ERROR() << "NormalKey.useLabelAsKeyName must be set";
    } else if (json_object_is_type(useLabelAsKeyName, json_type_boolean)) {
        normalKeyDefaultUseLabelAsKeyName_ =
            json_object_get_boolean(useLabelAsKeyName);
    } else {
        FCITX_ERROR() << "NormalKey.useLabelAsKeyName must be boolean";
    }
    return true;
}

bool KeyboardLayout::parseMarkKey(json_object *markKey) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::parseMarkKey()";
    if (json_object_is_type(markKey, json_type_null)) {
        FCITX_ERROR() << "MarkKey must not be null";
        return false;
    }
    json_object *width = json_object_object_get(markKey, "width");
    if (json_object_is_type(width, json_type_null)) {
        FCITX_ERROR() << "MarkKey.width must be set";
    } else if (json_object_is_type(width, json_type_double)) {
        markKeyDefaultWidth_ = json_object_get_double(width);
    } else if (json_object_is_type(width, json_type_int)) {
        markKeyDefaultWidth_ = json_object_get_int64(width);
        FCITX_KEYBOARD_LAYOUT()
            << "MarkKey.width(fallback to integer): " << markKeyDefaultWidth_;
    } else {
        FCITX_ERROR() << "MarkKey.width must be double";
    }
    return true;
}

bool KeyboardLayout::parseMetadata(size_t offset) {
    FCITX_KEYBOARD_LAYOUT()
        << "KeyboardLayout::parseMetadata(offset = " << offset << ")";
    if (json_object_is_type(metadata_, json_type_null)) {
        FCITX_ERROR() << "metadata of keyboard layout must not be null";
        return false;
    }

    if (!json_object_is_type(metadata_, json_type_object)) {
        FCITX_ERROR() << "metadata of keyboard layout must be object";
        return false;
    }

    FCITX_KEYBOARD_LAYOUT() << "parse keyboard metadata";
    json_object_object_foreach(metadata_, key, val) {
        if (!strcmp(key, "Keyboard")) {
            parseKeyboard(val, offset);
        } else if (!strcmp(key, "ModeSwitchKey")) {
            parseModeSwitchKey(val);
        } else if (!strcmp(key, "NormalKey")) {
            parseNormalKey(val);
        } else if (!strcmp(key, "MarkKey")) {
            parseMarkKey(val);
        } else {
            FCITX_WARN() << "unknown key of metadata: " << key;
        }
    }
    if (missingKeyboard()) {
        FCITX_ERROR() << "Keyboard must be set";
        return false;
    } else if (startRow_ >= endRow_) {
        FCITX_ERROR() << "Keyboard.layerOffset must be "
                         "set in ascending order: "
                      << startRow_ << " < " << endRow_;
        return false;
    }
    if (languageCode_ && strcmp(languageCode_, "ja")) {
        // except ja, require ModeSwitchKey
        if (missingModeSwitchKey()) {
            FCITX_ERROR() << "ModeSwitchKey must be set";
            return false;
        }
    }
    return true;
}

double KeyboardLayout::parseDouble(json_object *object) {
    double value = 0.0;
    if (json_object_is_type(object, json_type_null)) {
    } else if (json_object_is_type(object, json_type_double)) {
        value = json_object_get_double(object);
    } else if (json_object_is_type(object, json_type_int)) {
        value = json_object_get_int64(object);
    }
    return value;
}

void KeyboardLayout::applyScale(json_object *scale, bool newLine) {
    double scaleValue = parseDouble(scale);
    if (scaleValue > 0.0) {
        FCITX_KEYBOARD_LAYOUT() << "apply tweak scale: " << scaleValue;
        keys_.back()->setCustomLayout(scaleValue, newLine);
    }
}

void KeyboardLayout::applyWidth(json_object *width) {
    double widthValue = parseDouble(width);
    if (widthValue > 0.0) {
        FCITX_KEYBOARD_LAYOUT() << "apply tweak width: " << widthValue;
        keys_.back()->setCustomWidth(widthValue);
    }
}

void KeyboardLayout::pushDummyKey(json_object *width) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::pushDummyKey()";
    double value = parseDouble(width);
    if (value > 0.0) {
        FCITX_KEYBOARD_LAYOUT() << "class name: DummyKey"
                                << " width: " << value;
        keys_.emplace_back(new DummyKey(value));
    } else {
        FCITX_KEYBOARD_LAYOUT() << "class name: DummyKey";
        keys_.emplace_back(new DummyKey());
    }
}

void KeyboardLayout::pushShiftToggleKey(json_object *width) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::pushShiftToggleKey()";
    double value = parseDouble(width);
    if (value > 0.0) {
        FCITX_KEYBOARD_LAYOUT() << "class name: ShiftToggleKey"
                                << " width: " << value;
        keys_.emplace_back(new ShiftToggleKey(value));
    } else {
        FCITX_KEYBOARD_LAYOUT() << "class name: ShiftToggleKey";
        keys_.emplace_back(new ShiftToggleKey());
    }
}

bool KeyboardLayout::IsNormalKey(json_object *label, json_object *code,
                                 json_object *upperLabel, json_object *keyName,
                                 json_object *upperName) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::IsNormalKey()";
    if (!json_object_is_type(label, json_type_null) &&
        !json_object_is_type(code, json_type_null) &&
        !json_object_is_type(upperLabel, json_type_null) &&
        !json_object_is_type(keyName, json_type_null) &&
        !json_object_is_type(upperName, json_type_null)) {
        FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::IsNormalKey(): true";
        return true;
    } else {
        return false;
    }
}

bool KeyboardLayout::IsNormalKeyWithLabelAsKeyName(
    json_object *label, json_object *code, json_object *upperLabel,
    json_object *useLabelAsKeyName) {
    FCITX_KEYBOARD_LAYOUT()
        << "KeyboardLayout::IsNormalKeyWithLabelAsKeyName()";
#if DEBUG
    printJsonObjectType("label", label);
    printJsonObjectType("code", code);
    printJsonObjectType("upperLabel", upperLabel);
    printJsonObjectType("useLabelAsKeyName", useLabelAsKeyName);
#endif
    if (!json_object_is_type(label, json_type_null) &&
        !json_object_is_type(code, json_type_null) &&
        !json_object_is_type(upperLabel, json_type_null) &&
        !json_object_is_type(useLabelAsKeyName, json_type_null)) {
        FCITX_KEYBOARD_LAYOUT()
            << "KeyboardLayout::IsNormalKeyWithLabelAsKeyName(): true";
        return true;
    } else {
        if (normalKeyDefaultUseLabelAsKeyName_) {
            // fallback to default useLabelAsKeyName
            if (!json_object_is_type(label, json_type_null) &&
                !json_object_is_type(code, json_type_null) &&
                !json_object_is_type(upperLabel, json_type_null)) {
                FCITX_KEYBOARD_LAYOUT()
                    << "KeyboardLayout::IsNormalKeyWithLabelAsKeyName(): "
                       "true "
                       "(default useLabelAsKeyName)";
                return true;
            }
        }
    }
    return false;
}

bool KeyboardLayout::IsNormalKeyWithWidth(json_object *label, json_object *code,
                                          json_object *upperLabel,
                                          json_object *useLabelAsKeyName,
                                          json_object *width) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::IsNormalKeyWithWidth()";
    if (!json_object_is_type(label, json_type_null) &&
        !json_object_is_type(code, json_type_null) &&
        !json_object_is_type(upperLabel, json_type_null) &&
        !json_object_is_type(useLabelAsKeyName, json_type_null) &&
        !json_object_is_type(width, json_type_null)) {
        FCITX_KEYBOARD_LAYOUT()
            << "KeyboardLayout::IsNormalKeyWithWidth(): true";
        return true;
    } else {
        if (normalKeyDefaultWidth_) {
            // fallback to default useLabelAsKeyName
            if (!json_object_is_type(label, json_type_null) &&
                !json_object_is_type(code, json_type_null) &&
                !json_object_is_type(upperLabel, json_type_null)) {
                FCITX_KEYBOARD_LAYOUT()
                    << "KeyboardLayout::IsNormalKeyWithWidth(): true "
                       "(default "
                       "width)";
                return true;
            }
        }
    }
    return false;
}

void KeyboardLayout::pushNormalKey(json_object *label, json_object *code,
                                   json_object *upperLabel,
                                   json_object *keyName, json_object *upperName,
                                   json_object *useLabelAsKeyName,
                                   json_object *width) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::pushNormalKey()";
    int keyCode = -1;
    std::string labelValue;
    std::string upperLabelValue;
    std::string keyNameValue;
    std::string upperNameValue;
    double widthValue = 0.0;
    bool useLabelAsKeyNameValue = false;

    // label
    if (json_object_is_type(label, json_type_null)) {
    } else if (json_object_is_type(label, json_type_string)) {
        labelValue = std::string(json_object_get_string(label));
    }

    // keyCode
    if (json_object_is_type(code, json_type_null)) {
    } else if (json_object_is_type(code, json_type_int)) {
        keyCode = json_object_get_int64(code);
    }

    // upperLabel
    if (json_object_is_type(upperLabel, json_type_null)) {
    } else if (json_object_is_type(upperLabel, json_type_string)) {
        upperLabelValue = std::string(json_object_get_string(upperLabel));
    }

    // useLabelAsKeyName: (optional)
    if (json_object_is_type(useLabelAsKeyName, json_type_null)) {
    } else if (json_object_is_type(useLabelAsKeyName, json_type_boolean)) {
        useLabelAsKeyNameValue = json_object_get_boolean(useLabelAsKeyName);
    }

    // keyName
    if (json_object_is_type(keyName, json_type_null)) {
    } else if (json_object_is_type(keyName, json_type_string)) {
        keyNameValue = std::string(json_object_get_string(keyName));
    }

    // upperName
    if (json_object_is_type(upperName, json_type_null)) {
    } else if (json_object_is_type(upperName, json_type_string)) {
        upperNameValue = std::string(json_object_get_string(upperName));
    }

    // width: (optional)
    widthValue = parseDouble(width);

    if (IsNormalKey(label, code, upperLabel, keyName, upperName)) {
        // hangul or chewing
        keys_.emplace_back(new NormalKey(labelValue, keyCode, upperLabelValue,
                                         keyNameValue, upperNameValue));
    } else if (IsNormalKeyWithWidth(label, code, upperLabel, useLabelAsKeyName,
                                    width)) {
        // russian (with each width)
        FCITX_KEYBOARD_LAYOUT()
            << "row[" << currentRow_ << "][" << currentElement_
            << "] NormalKey(width) label: " << labelValue
            << " code: " << keyCode << " upperLabel: " << upperLabelValue
            << " useLabelAsKeyName: " << useLabelAsKeyName
            << " width:" << widthValue;
        if (json_object_is_type(useLabelAsKeyName, json_type_null)) {
            if (json_object_is_type(width, json_type_null)) {
                // no useLabelAsKeyName, no width
                if (normalKeyDefaultUseLabelAsKeyName_) {
                    if (normalKeyDefaultWidth_ > 0.0) {
                        keys_.emplace_back(
                            new NormalKey(labelValue, keyCode, upperLabelValue,
                                          normalKeyDefaultUseLabelAsKeyName_,
                                          normalKeyDefaultWidth_));
                    } else {
                        keys_.emplace_back(
                            new NormalKey(labelValue, keyCode, upperLabelValue,
                                          normalKeyDefaultUseLabelAsKeyName_));
                    }
                } else {
                    if (normalKeyDefaultWidth_ > 0.0) {
                        // russian
                        FCITX_KEYBOARD_LAYOUT()
                            << "row[" << currentRow_ << "][" << currentElement_
                            << "] NormalKey(width) label: " << labelValue
                            << " code: " << keyCode
                            << " upperLabel: " << upperLabelValue
                            << " useLabelAsKeyName(default): "
                            << normalKeyDefaultUseLabelAsKeyName_
                            << " width(default): " << normalKeyDefaultWidth_;
                        keys_.emplace_back(
                            new NormalKey(labelValue, keyCode, upperLabelValue,
                                          normalKeyDefaultUseLabelAsKeyName_,
                                          normalKeyDefaultWidth_));
                    } else {
                        keys_.emplace_back(
                            new NormalKey(labelValue, keyCode, upperLabelValue,
                                          normalKeyDefaultUseLabelAsKeyName_));
                    }
                }
            } else {
                // no useLabelAsKeyName, width
                keys_.emplace_back(new NormalKey(
                    labelValue, keyCode, upperLabelValue,
                    normalKeyDefaultUseLabelAsKeyName_, widthValue));
            }
        } else {
            if (json_object_is_type(width, json_type_null)) {
                // useLabelAsKeyName, no width
                if (normalKeyDefaultWidth_ > 0.0) {
                    keys_.emplace_back(new NormalKey(
                        labelValue, keyCode, upperLabelValue,
                        useLabelAsKeyNameValue, normalKeyDefaultWidth_));
                } else {
                    keys_.emplace_back(new NormalKey(labelValue, keyCode,
                                                     upperLabelValue,
                                                     useLabelAsKeyNameValue));
                }
            } else {
                // useLabelAsKeyName, width
                keys_.emplace_back(
                    new NormalKey(labelValue, keyCode, upperLabelValue,
                                  useLabelAsKeyNameValue, widthValue));
            }
        }
    } else if (IsNormalKeyWithLabelAsKeyName(label, code, upperLabel,
                                             useLabelAsKeyName)) {
        // us or pinyin
        if (json_object_is_type(useLabelAsKeyName, json_type_null) &&
            normalKeyDefaultUseLabelAsKeyName_) {
            FCITX_KEYBOARD_LAYOUT()
                << "row[" << currentRow_ << "][" << currentElement_
                << "] NormalKey(LabelAsKeyName) label: " << labelValue
                << " code: " << keyCode << " upperLabel: " << upperLabelValue
                << " useLabelAsKeyName(default): "
                << normalKeyDefaultUseLabelAsKeyName_
                << " useLabelAsKeyName: " << useLabelAsKeyNameValue;
            keys_.emplace_back(
                new NormalKey(labelValue, keyCode, upperLabelValue,
                              normalKeyDefaultUseLabelAsKeyName_));
        } else {
            FCITX_KEYBOARD_LAYOUT()
                << "row[" << currentRow_ << "][" << currentElement_
                << "] NormalKey(LabelAsKeyName) label: " << labelValue
                << " code: " << keyCode << " upperLabel: " << upperLabelValue
                << " useLabelAsKeyName: " << useLabelAsKeyNameValue;
            keys_.emplace_back(new NormalKey(
                labelValue, keyCode, upperLabelValue, useLabelAsKeyNameValue));
        }
    } else {
        FCITX_ERROR() << "row[" << currentRow_ << "][" << currentElement_
                      << "] unexpected NormalKey label: " << labelValue
                      << " code: " << keyCode;
        return;
    }

    // width: (optional)
    widthValue = parseDouble(width);
    if (widthValue > 0.0) {
        keys_.back()->setCustomWidth(widthValue);
    } else if (normalKeyDefaultWidth_ > 0.0) {
        // russian with default width
        keys_.back()->setCustomWidth(normalKeyDefaultWidth_);
    }
}

void KeyboardLayout::pushMarkKey(json_object *label, json_object *keyName,
                                 json_object *code, json_object *withShift,
                                 json_object *width) {
    const size_t keysBefore = keys_.size();
    const char *labelValue = json_object_get_string(label);
    if (!json_object_is_type(withShift, json_type_null)) {
        // withShift
        if (!json_object_is_type(withShift, json_type_boolean)) {
            FCITX_ERROR() << "row[" << currentRow_ << "][" << currentElement_
                          << "] MarkKey.withShift must be boolean";
        } else {
            const char *keyNameValue = json_object_get_string(keyName);
            int keyCode = json_object_get_int64(code);
            bool withShiftValue = json_object_get_boolean(withShift);
            keys_.emplace_back(
                new MarkKey(labelValue, keyNameValue, keyCode, withShiftValue));
        }
    } else if (!json_object_is_type(code, json_type_null)) {
        // code
        if (!json_object_is_type(code, json_type_int)) {
            FCITX_ERROR() << "row[" << currentRow_ << "][" << currentElement_
                          << "] MarkKey.code must be integer";
        } else {
            const char *keyNameValue = json_object_get_string(keyName);
            int keyCode = json_object_get_int64(code);
            keys_.emplace_back(new MarkKey(labelValue, keyNameValue, keyCode));
        }
    } else if (!json_object_is_type(keyName, json_type_null)) {
        // keyName
        if (!json_object_is_type(keyName, json_type_string)) {
            FCITX_ERROR() << "row[" << currentRow_ << "][" << currentElement_
                          << "] MarkKey.keyName must be string";
        } else {
            const char *keyNameValue = json_object_get_string(keyName);
            keys_.emplace_back(new MarkKey(labelValue, keyNameValue));
        }
    } else {
        // label only (us)
        keys_.emplace_back(new MarkKey(labelValue));
    }
    if (keys_.size() == keysBefore) {
        // The MarkKey was rejected above. Its default width must not be
        // applied to the key pushed before it.
        return;
    }
    if (json_object_is_type(width, json_type_null) &&
        markKeyDefaultWidth_ > 0.0) {
        keys_.back()->setCustomWidth(markKeyDefaultWidth_);
    }
}

void KeyboardLayout::pushAnthyKanaKey(json_object *label, json_object *code,
                                      json_object *keyName,
                                      json_object *upperLabel,
                                      json_object *upperName,
                                      json_object *isNumberKey) {
    const char *labelValue = json_object_get_string(label);
    const char *keyNameValue = json_object_get_string(keyName);
    const char *upperLabelValue = json_object_get_string(upperLabel);
    const char *upperNameValue = json_object_get_string(upperName);
    int keyCode = json_object_get_int64(code);
    if (json_object_is_type(isNumberKey, json_type_null)) {
        FCITX_KEYBOARD_LAYOUT()
            << "AnthyKanaKey: label: " << labelValue << " code: " << keyCode
            << " keyName: " << keyNameValue << " upperLabel: " << upperLabel
            << " upperName: " << upperName << " isNumberKey: false";
        keys_.emplace_back(new AnthyKanaKey(labelValue, keyCode,
                                            upperLabelValue, keyNameValue,
                                            upperNameValue));
    } else if (!json_object_is_type(isNumberKey, json_type_boolean)) {
        FCITX_ERROR() << "row[" << currentRow_ << "][" << currentElement_
                      << "] AnthyKanaKey.isNumberKey must be boolean";
    } else {
        bool isNumberKeyValue = json_object_get_boolean(isNumberKey);
        FCITX_KEYBOARD_LAYOUT()
            << "AnthyKanaKey: label: " << labelValue
            << " keyName: " << keyNameValue << " upperLabel: " << upperLabel
            << " upperName: " << upperName;
        keys_.emplace_back(new AnthyKanaKey(labelValue, keyCode,
                                            upperLabelValue, keyNameValue,
                                            upperNameValue, isNumberKeyValue));
    }
}

std::vector<std::string> reservedKeyNames = {"ModeSwitchKey",
                                             "ShiftToggleKey",
                                             "LanguageSwitchKey",
                                             "NormalKey",
                                             "NumberKey",
                                             "BackSpaceKey",
                                             "SpaceKey",
                                             "EnterKey",
                                             "MarkKey",
                                             "UpKey",
                                             "DownKey",
                                             "RightKey",
                                             "LeftKey",
                                             "DummyKey",
                                             "EmptyKey",
                                             "ChewingNumberKey",
                                             "ChewingNumPadKey",
                                             "ChewingEnterKey",
                                             "ChewingModeSwitchKey",
                                             "ChewingSpaceKey",
                                             "ChewingMarkToggleKey",
                                             "PinyinModeSwitchKey",
                                             "PinyinSpaceKey",
                                             "PinyinMarkToggleKey",
                                             "AnthyInputModeSwitchKey",
                                             "AnthyTypingMethodSwitchKey",
                                             "AnthyModeSwitchKey",
                                             "AnthyNumpadModeSwitchKey",
                                             "ZenkakuHankakuKey",
                                             "AnthyKanaKey",
                                             "AnthyKanaNumPadKey",
                                             "AnthyMarkKey"
                                             ,
                                             "CustomModeSwitchKey"
                                             };

void KeyboardLayout::pushKey(const char *klassName, json_object *label,
                             json_object *code, json_object *upperLabel,
                             json_object *name, json_object *upperName,
                             json_object *useLabelAsKeyName, json_object *width,
                             json_object *withShift, json_object *zenkakuMark,
                             json_object *isNumberKey) {
    // loadKeyLayout() only calls this with a class read from a JSON string.
    // Keep the strcmp()/strcasecmp() below free of NULL all the same.
    if (!klassName) {
        return;
    }
    const size_t keysBefore = keys_.size();
    const char *labelValue = json_object_get_string(label);
    FCITX_KEYBOARD_LAYOUT()
        << "class name: " << klassName << " label: " << labelValue;
    if (!strcmp(klassName, "NormalKey")) {
        pushNormalKey(label, code, upperLabel, name, upperName,
                      useLabelAsKeyName, width);
    } else if (!strcmp(klassName, "ModeSwitchKey")) {
        FCITX_KEYBOARD_LAYOUT() << "numberOfStates: " << numberOfStates_;
        if (stateLabels_.size() > 0) {
            keys_.emplace_back(
                new ModeSwitchKey(label_, numberOfStates_, stateLabels_));
        }
    } else if (!strcmp(klassName, "ShiftToggleKey")) {
        pushShiftToggleKey(width);
    } else if (!strcmp(klassName, "LanguageSwitchKey")) {
        keys_.emplace_back(new LanguageSwitchKey());
    } else if (!strcmp(klassName, "NumberKey")) {
        int keyCode = json_object_get_int64(code);
        keys_.emplace_back(new NumberKey(labelValue, keyCode));
    } else if (!strcmp(klassName, "BackSpaceKey")) {
        keys_.emplace_back(new BackSpaceKey());
    } else if (!strcmp(klassName, "SpaceKey")) {
        keys_.emplace_back(new SpaceKey());
    } else if (!strcmp(klassName, "EnterKey")) {
        keys_.emplace_back(new EnterKey());
    } else if (!strcmp(klassName, "MarkKey")) {
        pushMarkKey(label, name, code, withShift, width);
    } else if (!strcmp(klassName, "UpKey")) {
        keys_.emplace_back(new UpKey());
    } else if (!strcmp(klassName, "DownKey")) {
        keys_.emplace_back(new DownKey());
    } else if (!strcmp(klassName, "RightKey")) {
        keys_.emplace_back(new RightKey());
    } else if (!strcmp(klassName, "LeftKey")) {
        keys_.emplace_back(new LeftKey());
    } else if (!strcmp(klassName, "ChewingNumberKey")) {
        int keyCode = json_object_get_int64(code);
        const char *keyNameValue = json_object_get_string(name);
        keys_.emplace_back(
            new ChewingNumberKey(labelValue, keyNameValue, keyCode));
    } else if (!strcmp(klassName, "ChewingNumPadKey")) {
        keys_.emplace_back(new ChewingNumPadKey(labelValue));
    } else if (!strcmp(klassName, "ChewingEnterKey")) {
        keys_.emplace_back(new ChewingEnterKey());
    } else if (!strcmp(klassName, "ChewingModeSwitchKey")) {
        keys_.emplace_back(new ChewingModeSwitchKey());
    } else if (!strcmp(klassName, "ChewingSpaceKey")) {
        keys_.emplace_back(new ChewingSpaceKey());
    } else if (!strcmp(klassName, "ChewingMarkToggleKey")) {
        keys_.emplace_back(new ChewingMarkToggleKey());
    } else if (!strcmp(klassName, "PinyinModeSwitchKey")) {
        keys_.emplace_back(new PinyinModeSwitchKey());
    } else if (!strcmp(klassName, "PinyinEnterKey")) {
        keys_.emplace_back(new PinyinEnterKey());
    } else if (!strcmp(klassName, "PinyinSpaceKey")) {
        keys_.emplace_back(new PinyinSpaceKey());
    } else if (!strcmp(klassName, "PinyinMarkToggleKey")) {
        keys_.emplace_back(new PinyinMarkToggleKey());
    } else if (!strcmp(klassName, "AnthyInputModeSwitchKey")) {
        keys_.emplace_back(new AnthyInputModeSwitchKey());
    } else if (!strcmp(klassName, "AnthyTypingMethodSwitchKey")) {
        keys_.emplace_back(new AnthyTypingMethodSwitchKey());
    } else if (!strcmp(klassName, "AnthyModeSwitchKey")) {
        keys_.emplace_back(new AnthyModeSwitchKey());
    } else if (!strcmp(klassName, "AnthyNumpadModeSwitchKey")) {
        keys_.emplace_back(new AnthyNumpadModeSwitchKey());
    } else if (!strcmp(klassName, "ZenkakuHankakuKey")) {
        keys_.emplace_back(new ZenkakuHankakuKey());
    } else if (!strcmp(klassName, "AnthyKanaKey")) {
        pushAnthyKanaKey(label, code, name, upperLabel, upperName, isNumberKey);
    } else if (!strcmp(klassName, "AnthyKanaNumPadKey")) {
        keys_.emplace_back(new AnthyKanaNumPadKey(labelValue));
    } else if (!strcmp(klassName, "AnthyMarkKey")) {
        const char *keyNameValue = json_object_get_string(name);
        const char *zenkakuMarkValue = json_object_get_string(zenkakuMark);
        FCITX_KEYBOARD_LAYOUT() << "AnthyMarkKey: keyName: " << keyNameValue
                                << " label(hankakuMark): " << labelValue
                                << " zenkakuMark: " << zenkakuMarkValue;
        keys_.emplace_back(
            new AnthyMarkKey(keyNameValue, labelValue, zenkakuMarkValue));
    } else if (!strcmp(klassName, "CustomModeSwitchKey")) {
        FCITX_KEYBOARD_LAYOUT() << "numberOfStates: " << numberOfStates_;
        if (stateLabels_.size() > 0) {
            keys_.emplace_back(new CustomModeSwitchKey(
                label_, numberOfStates_, stateLabels_, updateInputPanel_));
        }
    } else {
        bool isTypoFound = false;
        for (size_t i = 0; i < reservedKeyNames.size(); i++) {
            if (!strcasecmp(klassName, reservedKeyNames[i].c_str())) {
                FCITX_ERROR() << "class name must be " << reservedKeyNames[i]
                              << ", not <" << klassName << ">";
                isTypoFound = true;
            }
        }
        if (!isTypoFound) {
            FCITX_ERROR() << "unknown klass of key name: " << klassName;
        }
    }
    // width
    if (keys_.size() == keysBefore) {
        // No key was added: unknown class, or a known class whose conditions
        // were not met. Its width must not be applied to the key before it.
        return;
    }
    double widthValue = parseDouble(width);
    if (widthValue > 0.0) {
        FCITX_KEYBOARD_LAYOUT() << "apply tweak width: " << widthValue;
        keys_.back()->setCustomWidth(widthValue);
    }
}

bool KeyboardLayout::load(size_t offset) {
    try {
        stateLabels_.clear();
        modeLabels_.clear();
        loadMetadata(offset);
        return loadKeyLayout(offset);
    } catch (...) {
        FCITX_ERROR() << "Something weird happen in KeyboardLayout::load("
                      << offset << ")";
    }
    return false;
}

bool KeyboardLayout::loadMetadata(size_t offset) {
    FCITX_KEYBOARD_LAYOUT() << "KeyboardLayout::loadMetadata()";
    // just load metadata with dummy offset=0.
    // it mainly aimed to load label and languageCode.
    if (!parseMetadata(offset)) {
        FCITX_ERROR() << "Failed to parse metadata of keyboard layout file "
                         "(JSON) with offset: "
                      << offset;
        return false;
    }
    return true;
}

bool KeyboardLayout::loadKeyLayout(size_t offset) {
    FCITX_KEYBOARD_LAYOUT()
        << "KeyboardLayout::load(offset = " << offset << ")";
    keys_.clear();
    keyLayoutValid_ = true;

    FCITX_KEYBOARD_LAYOUT()
        << "keyboard layout raw data range: " << startRow_ << "-" << endRow_;

    FCITX_KEYBOARD_LAYOUT() << "parse keyboard layout data";
    for (size_t i = startRow_; i < endRow_; i++) {
        currentRow_ = i;
        json_object *elements = json_object_array_get_idx(json_, i);
        json_object *klass = nullptr, *code = nullptr, *upperLabel = nullptr,
                    *useLabelAsKeyName = nullptr, *scale = nullptr,
                    *withShift = nullptr, *keyName = nullptr,
                    *upperName = nullptr, *width = nullptr,
                    *zenkakuMark = nullptr, *isNumberKey = nullptr;
        if (json_object_is_type(elements, json_type_null)) {
            FCITX_ERROR() << "Failed to layout offset: " << offset << " row["
                          << i << "] key data";
            keyLayoutValid_ = false;
            continue;
        } else if (!json_object_is_type(elements, json_type_array)) {
            FCITX_ERROR() << "Keyboard layout offset: " << offset << " row["
                          << i << "] key data must be array";
            keyLayoutValid_ = false;
            continue;
        } else {
            for (size_t j = 0; j < json_object_array_length(elements); j++) {
                json_object *obj = json_object_array_get_idx(elements, j);
                currentElement_ = j;
                if (json_object_is_type(obj, json_type_object)) {
                    // properties
                    klass = json_object_object_get(obj, "class");
                    code = json_object_object_get(obj, "code");
                    upperLabel = json_object_object_get(obj, "upperLabel");
                    scale = json_object_object_get(obj, "scale");
                    withShift = json_object_object_get(obj, "withShift");
                    keyName = json_object_object_get(obj, "keyName");
                    upperName = json_object_object_get(obj, "upperName");
                    width = json_object_object_get(obj, "width");
                    useLabelAsKeyName =
                        json_object_object_get(obj, "useLabelAsKeyName");
                    zenkakuMark = json_object_object_get(obj, "zenkakuMark");
                    isNumberKey = json_object_object_get(obj, "isNumberKey");
                    const char *klassName = classNameOf(klass);
                    if (!klassName) {
                        FCITX_ERROR()
                            << "Keyboard layout offset: " << offset << " row["
                            << i << "][" << j << "] class must be string";
                        // The keys of this row must not keep using the class
                        // of an earlier properties object.
                        klass = nullptr;
                        keyLayoutValid_ = false;
                        continue;
                    }
                    bool newLine = false;
                    if (j == json_object_array_length(elements) - 1) {
                        FCITX_KEYBOARD_LAYOUT() << "last element of row: " << i;
                        if (i != (endRow_ - 1)) {
                            newLine = true;
                        }
                    }
                    if (!strcmp(klassName, "DummyKey")) {
                        pushDummyKey(width);
                        applyScale(scale, newLine);
                    } else if (!strcmp(klassName, "EmptyKey")) {
                        keys_.emplace_back(new EmptyKey());
                        applyWidth(width);
                        applyScale(scale, newLine);
                    }
                } else if (json_object_is_type(obj, json_type_string)) {
                    // key
                    const char *klassName = classNameOf(klass);
                    if (!klassName) {
                        FCITX_ERROR()
                            << "Keyboard layout offset: " << offset << " row["
                            << i << "][" << j
                            << "] key data has no valid class";
                        keyLayoutValid_ = false;
                        continue;
                    }
                    const size_t keysBefore = keys_.size();
                    pushKey(klassName, obj, code, upperLabel, keyName,
                            upperName, useLabelAsKeyName, width, withShift,
                            zenkakuMark, isNumberKey);
                    double scaleValue = parseDouble(scale);
                    if (scaleValue == 0.0) {
                        scaleValue = 1.0;
                    }
                    bool newLine = false;
                    if (j == json_object_array_length(elements) - 1) {
                        FCITX_KEYBOARD_LAYOUT() << "last element of row: " << i;
                        if (i != (endRow_ - 1)) {
                            newLine = true;
                        }
                    }
                    const char *labelValue = json_object_get_string(obj);
                    FCITX_KEYBOARD_LAYOUT() << "class name: " << klassName
                                            << " label: " << labelValue
                                            << " tweak scale: " << scaleValue
                                            << " newLine: " << newLine;
                    if (keys_.size() > keysBefore) {
                        keys_.back()->setCustomLayout(scaleValue, newLine);
                    } else {
                        keyLayoutValid_ = false;
                        FCITX_ERROR() << "Keyboard layout offset: " << offset
                                      << " row[" << i << "][" << j
                                      << "] failed to apply custom layout";
                    }
                } else {
                    // except {} ""
                    FCITX_ERROR()
                        << "Keyboard layout offset: " << offset << " row[" << i
                        << "][" << j << "] key data must be object or string";
                    keyLayoutValid_ = false;
                }
            }
        }
    }
    return true;
}

} // namespace fcitx::virtualkeyboardui
