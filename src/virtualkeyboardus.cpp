/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardus.h"
#if USE_CUSTOM_LAYOUT
#include <cerrno>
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
#include "virtualkeyboardlayout.h"
#endif

namespace fcitx::classicui {

#if USE_CUSTOM_LAYOUT
namespace {

/// The classes the standard US keyboard can wire: the general keys used by
/// the bundled us.json and the built-in Text/Mark arrays, plus the general
/// ModeSwitchKey, whose switchState() and currentIndex() reach UsKeyboard for
/// languageCode "us". Language-specific classes (Pinyin*, Chewing*, Anthy*,
/// ZenkakuHankakuKey) require a different I18nKeyboard subtype, and
/// CustomModeSwitchKey requires CustomKeyboard's own state, so neither is
/// adopted here. Case variants and unknown classes are rejected too, and the
/// layer falls back to the built-in arrays.
const std::set<std::string> usAllowedKeyClasses = {
    "NormalKey",   "DummyKey",          "ShiftToggleKey",
    "LanguageSwitchKey", "NumberKey",   "BackSpaceKey",
    "SpaceKey",    "EnterKey",          "MarkKey",
    "UpKey",       "DownKey",           "LeftKey",
    "RightKey",    "ModeSwitchKey",
};

/// US displays two states (Text and Mark), the same count as its built-in
/// switch key.
constexpr int usNumberOfStates = 2;

/// Pins the first existing entry in StandardPath's priority order, mirroring
/// resolveLayout() in virtualkeyboardselection.cpp: every candidate is
/// inspected with lstat(), so a broken symlink or a directory counts as an
/// existing entry and shadows lower-priority files with the same name. A
/// check failure that cannot prove the entry missing (anything other than
/// ENOENT/ENOTDIR, e.g. EACCES) also pins the candidate rather than moving
/// on, so an unreadable top entry is never bypassed in favour of a lower
/// file. Only a genuinely missing entry (ENOENT/ENOTDIR) continues the scan.
std::optional<std::string> pinLayoutEntry() {
    constexpr const char *relativePath =
        "virtualkeyboardui/virtualkeyboardui-us.json";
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
#endif

void UsKeyboard::updateKeys() {
#if USE_CUSTOM_LAYOUT
    // Text and Mark are the layer indexes of the standard US JSON: this
    // language keyboard maps its own modes to layers, so no mode array is
    // required. Any failure falls through to the built-in arrays while the
    // mode stays as requested, keeping mode and keys consistent.
    const size_t layer = static_cast<size_t>(mode_);
    if (ensureLayoutSnapshot() && loadLayerKeys(layer)) {
        return;
    }
#endif
    if (mode_ == UsKeyboardMode::Mark) {
        setMarkKeys();
        return;
    }

    setTextKeys();
}

void UsKeyboard::switchMode() {
    if (mode_ == UsKeyboardMode::Text) {
        mode_ = UsKeyboardMode::Mark;
    } else {
        mode_ = UsKeyboardMode::Text;
    }

    updateKeys();
}

#if USE_CUSTOM_LAYOUT
UsKeyboard::UsKeyboard() = default;

UsKeyboard::~UsKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive loader_ and its JSON tree.
    // Destroy borrowed-label keys first.
    keys_.clear();
}

bool UsKeyboard::ensureLayoutSnapshot() {
    if (loader_) {
        return true;
    }
    if (layoutAttempted_) {
        return false; // One lookup per keyboard object: no per-keystroke retry.
    }
    layoutAttempted_ = true;
    try {
        // StandardPath::open() skips a candidate whose ::open() fails, so a
        // broken symlink at the top would fall through to a lower-priority
        // file with the same name. The adopted US spec instead pins the
        // first existing entry (see pinLayoutEntry()): if that entry cannot
        // be opened or is not a regular file, the built-in arrays are used,
        // and the lower-priority search is never resumed. If the entry
        // disappears or changes after pinning, open()/fstat() fail the same
        // way; complete filesystem race protection is not claimed.
        const auto entry = pinLayoutEntry();
        if (!entry) {
            FCITX_KEYBOARD() << "No standard US keyboard layout file was found";
            return false;
        }
        ScopedFd fd(
            ::open(entry->c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
        if (!fd) {
            FCITX_KEYBOARD() << "Unusable standard US keyboard layout entry: "
                             << *entry;
            return false;
        }
        std::vector<char> bytes;
        if (!readLayoutBytes(fd.fd(), bytes)) {
            FCITX_KEYBOARD() << "Unusable standard US keyboard layout entry: "
                             << *entry;
            return false;
        }
        json_object *root = parseLayoutBytes(bytes);
        if (!root) {
            FCITX_KEYBOARD() << "Unusable standard US keyboard layout data: "
                             << *entry;
            return false;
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
            FCITX_KEYBOARD() << "Unusable standard US keyboard layout file: "
                             << *entry;
            return false;
        }
        loader_ = std::move(candidate);
        return true;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to fetch standard US keyboard layout: "
                      << error.what();
        return false;
    }
}

bool UsKeyboard::loadLayerKeys(size_t layer) {
    try {
        // Parse a candidate over the in-memory JSON snapshot, not the
        // filesystem. A failed layer keeps the current keys and loader.
        auto candidate =
            std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        if (!candidate->loadLayerStrict(layer, usAllowedKeyClasses,
                                       usNumberOfStates)) {
            return false;
        }
        auto nextKeys = std::move(candidate->keys());
        candidate->keys().clear();
        // All potentially failing work is done. Destroy old keys before the
        // JSON they may borrow strings from, then transfer the entire vector
        // (no null remnants).
        keys_.clear();
        loader_ = std::move(candidate);
        keys_ = std::move(nextKeys);
        return true;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to load US keyboard layer: " << error.what();
        return false;
    }
}
#endif

void UsModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<UsKeyboard>()->switchMode();
}

int UsModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<UsKeyboard>()->mode() == UsKeyboardMode::Text) {
        return 0;
    }
    return 1;
}

void UsKeyboard::setTextKeys() {
    keys_.clear();
    keys_.emplace_back(new NormalKey("q", 24, "Q", true));
    keys_.emplace_back(new NormalKey("w", 25, "W", true));
    keys_.emplace_back(new NormalKey("e", 26, "E", true));
    keys_.emplace_back(new NormalKey("r", 27, "R", true));
    keys_.emplace_back(new NormalKey("t", 28, "T", true));
    keys_.emplace_back(new NormalKey("y", 29, "Y", true));
    keys_.emplace_back(new NormalKey("u", 30, "U", true));
    keys_.emplace_back(new NormalKey("i", 31, "I", true));
    keys_.emplace_back(new NormalKey("o", 32, "O", true));
    keys_.emplace_back(new NormalKey("p", 33, "P", true));
    keys_.emplace_back(new BackSpaceKey()); keys_.back()->setCustomLayout(1.0);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("7"));
    keys_.emplace_back(new NumberKey("8"));
    keys_.emplace_back(new NumberKey("9")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NormalKey("a", 38, "A", true));
    keys_.emplace_back(new NormalKey("s", 39, "S", true));
    keys_.emplace_back(new NormalKey("d", 40, "D", true));
    keys_.emplace_back(new NormalKey("f", 41, "F", true));
    keys_.emplace_back(new NormalKey("g", 42, "G", true));
    keys_.emplace_back(new NormalKey("h", 43, "H", true));
    keys_.emplace_back(new NormalKey("j", 44, "J", true));
    keys_.emplace_back(new NormalKey("k", 45, "K", true));
    keys_.emplace_back(new NormalKey("l", 46, "L", true));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ShiftToggleKey());
    keys_.emplace_back(new NormalKey("z", 52, "Z", true));
    keys_.emplace_back(new NormalKey("x", 53, "X", true));
    keys_.emplace_back(new NormalKey("c", 54, "C", true));
    keys_.emplace_back(new NormalKey("v", 55, "V", true));
    keys_.emplace_back(new NormalKey("b", 56, "B", true));
    keys_.emplace_back(new NormalKey("n", 57, "N", true));
    keys_.emplace_back(new NormalKey("m", 58, "M", true));
    keys_.emplace_back(new MarkKey("-", "minus"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new UsModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey(",", "comma"));
    keys_.emplace_back(new MarkKey(".", "period"));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("!", "exclam"));
    keys_.emplace_back(new MarkKey("?", "question"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void UsKeyboard::setMarkKeys() {
    keys_.clear();
    keys_.emplace_back(new MarkKey("["));
    keys_.emplace_back(new MarkKey("]"));
    keys_.emplace_back(new MarkKey("{"));
    keys_.emplace_back(new MarkKey("}"));
    keys_.emplace_back(new MarkKey("#"));
    keys_.emplace_back(new MarkKey("%"));
    keys_.emplace_back(new MarkKey("^"));
    keys_.emplace_back(new MarkKey("*"));
    keys_.emplace_back(new MarkKey("+"));
    keys_.emplace_back(new MarkKey("="));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("7"));
    keys_.emplace_back(new NumberKey("8"));
    keys_.emplace_back(new NumberKey("9")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new MarkKey("/"));
    keys_.emplace_back(new MarkKey("\\"));
    keys_.emplace_back(new MarkKey(":"));
    keys_.emplace_back(new MarkKey(";"));
    keys_.emplace_back(new MarkKey("("));
    keys_.emplace_back(new MarkKey(")"));
    keys_.emplace_back(new MarkKey("&"));
    keys_.emplace_back(new MarkKey("@"));
    keys_.emplace_back(new MarkKey("$"));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey());
    keys_.emplace_back(new MarkKey("\""));
    keys_.emplace_back(new MarkKey("\'"));
    keys_.emplace_back(new MarkKey("_"));
    keys_.emplace_back(new MarkKey("|"));
    keys_.emplace_back(new MarkKey("~"));
    keys_.emplace_back(new MarkKey("<"));
    keys_.emplace_back(new MarkKey(">"));
    keys_.emplace_back(new MarkKey("-"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new UsModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey(","));
    keys_.emplace_back(new MarkKey("."));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("!"));
    keys_.emplace_back(new MarkKey("?"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

}
