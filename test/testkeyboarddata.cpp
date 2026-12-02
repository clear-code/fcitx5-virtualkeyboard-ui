/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Data checks for the installed layout JSON files and the example config.
 * Reads the source-tree data only: no window, no addon and no installed
 * prefix is required. The MarkKey dispatch checks use a headless Instance
 * with a plain InputContext, exactly like the other keyboard tests.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeyboardanthy.h"
#include "virtualkeyboardcustom.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardselection.h"
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/stringutils.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace stdfs = std::filesystem;

namespace {

const std::string keyboardsDir = VIRTUALKEYBOARDUI_KEYBOARDS_DIR;

// Path A: language keyboard data. Not connected to the language keyboards
// in production yet; only the general loader path is checked here.
const std::vector<std::string> languageFiles = {
    "virtualkeyboardui-us.json", "virtualkeyboardui-ru.json",
    "virtualkeyboardui-ko.json", "virtualkeyboardui-zh_CN.json",
    "virtualkeyboardui-zh_TW.json", "virtualkeyboardui-ja.json"};

// Path B: CustomKeyboard data selected through layouts.conf.
const std::vector<std::string> customFiles = {
    "virtualkeyboardui-us.ext.json", "virtualkeyboardui-ru.ext.json",
    "virtualkeyboardui-ko.ext.json"};

int cases = 0;

// Captures only error-level logs, which is where the loader reports
// unknown or misspelled key classes.
class ErrorLogCapture {
public:
    ErrorLogCapture() {
        fcitx::Log::setLogRule("*=2");
        fcitx::Log::setLogStream(stream_);
    }
    // Fcitx 5.1.6 has no unsetLogStream(): re-attach stderr instead.
    ~ErrorLogCapture() { fcitx::Log::setLogStream(std::cerr); }
    // A skipped key class is a diagnostic, never a success: the loader
    // still returns true, so the log must stay free of these.
    bool noSkippedKey() const {
        const auto &text = stream_.str();
        return text.find("unknown klass") == std::string::npos &&
               text.find("class name must be") == std::string::npos;
    }
    std::string text() const { return stream_.str(); }

private:
    std::ostringstream stream_;
};

std::string readSourceFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    FCITX_ASSERT(in.is_open());
    std::ostringstream out;
    out << in.rdbuf();
    FCITX_ASSERT(!in.bad());
    return out.str();
}

// Small metadata check: numberOfLayers must match the layerOffset array,
// and every declared layer is then loaded through the general loader.
size_t declaredLayers(const std::string &path) {
    json_object *root = json_object_from_file(path.c_str());
    FCITX_ASSERT(root && json_object_is_type(root, json_type_array));
    auto *keyboard = json_object_object_get(json_object_array_get_idx(root, 0), "Keyboard");
    FCITX_ASSERT(keyboard);
    const int count = json_object_get_int(json_object_object_get(keyboard, "numberOfLayers"));
    FCITX_ASSERT(count >= 1);
    FCITX_ASSERT(static_cast<size_t>(count) ==
                 json_object_array_length(json_object_object_get(keyboard, "layerOffset")));
    json_object_put(root);
    return static_cast<size_t>(count);
}

// Every declared layer must load through the general loader with all of
// its keys generated.
void checkLanguageFile(const std::string &name) {
    const auto path = keyboardsDir + name;
    FCITX_ASSERT(stdfs::is_regular_file(path));
    KeyboardLayout loader(path.c_str());
    FCITX_ASSERT(loader.load(0));
    const size_t layers = declaredLayers(path);
    for (size_t offset = 0; offset < layers; ++offset) {
        ErrorLogCapture capture;
        FCITX_ASSERT(loader.load(static_cast<size_t>(offset)));
        FCITX_ASSERT(capture.noSkippedKey());
        FCITX_ASSERT(!loader.keys().empty());
        for (const auto &key : loader.keys()) {
            FCITX_ASSERT(key);
        }
    }
    // Ownership: keys are unique_ptrs; moving them out and destroying
    // them must be safe while the loader is still alive.
    auto owned = std::move(loader.keys());
    FCITX_ASSERT(!owned.empty());
    ++cases;
}

void checkJaZenkakuHankaku() {
    KeyboardLayout loader((keyboardsDir + "virtualkeyboardui-ja.json").c_str());
    FCITX_ASSERT(loader.load(0));
    const bool found = std::any_of(loader.keys().begin(), loader.keys().end(),
        [](const std::unique_ptr<VirtualKey> &key) {
            return dynamic_cast<ZenkakuHankakuKey *>(key.get());
        });
    FCITX_ASSERT(found); // the corrected class name must really generate
    ++cases;
}

// Guard for checkLanguageFile: an unknown class is skipped with an error
// diagnostic while load() still returns true.
void checkUnknownClassIsDiagnosed() {
    char path[] = "/tmp/opencode/keyboard-data-unknown.XXXXXX";
    const int fd = mkstemp(path);
    FCITX_ASSERT(fd >= 0);
    const std::string json = R"([{"Keyboard":{"label":"X","languageCode":"x",
      "numberOfLayers":1,"layerOffset":[1]},
      "ModeSwitchKey":{"numberOfStates":1,"stateLabel":["A"]}},
      [{"class":"NoSuchKeyHere"},"a"]])";
    const auto written = ::write(fd, json.data(), json.size());
    FCITX_ASSERT(written == static_cast<ssize_t>(json.size()));
    ::close(fd);
    {
        ErrorLogCapture capture;
        KeyboardLayout loader(path);
        FCITX_ASSERT(loader.load(0)); // load succeeds...
        FCITX_ASSERT(loader.keys().empty()); // ...but the key was skipped
        FCITX_ASSERT(capture.text().find("unknown klass") != std::string::npos);
        FCITX_ASSERT(!capture.noSkippedKey());
    }
    unlink(path);
    ++cases;
}

// Positions of those four entries inside the generated key list of mode 0:
// the loader appends exactly one key per key object, in row order, starting
// at Keyboard.layerOffset[0].
std::vector<size_t> ruExtKeycodeFirstPositions(const std::string &path) {
    json_object *root = json_object_from_file(path.c_str());
    FCITX_ASSERT(root && json_object_is_type(root, json_type_array));
    auto *keyboard = json_object_object_get(json_object_array_get_idx(root, 0),
                                            "Keyboard");
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    FCITX_ASSERT(offsets && json_object_is_type(offsets, json_type_array) &&
                 json_object_array_length(offsets) >= 1);
    const size_t start =
        json_object_get_int(json_object_array_get_idx(offsets, 0));
    size_t end = json_object_array_length(root);
    if (json_object_array_length(offsets) >= 2) {
        end = json_object_get_int(json_object_array_get_idx(offsets, 1));
    }
    std::vector<size_t> positions;
    size_t index = 0;
    for (size_t i = start; i < end; ++i) {
        auto *row = json_object_array_get_idx(root, i);
        if (!json_object_is_type(row, json_type_array)) {
            continue;
        }
        for (size_t j = 0; j < json_object_array_length(row); ++j) {
            auto *item = json_object_array_get_idx(row, j);
            if (!json_object_is_type(item, json_type_object)) {
                continue;
            }
            auto *klass = json_object_object_get(item, "class");
            json_object *name = nullptr;
            if (klass && !strcmp(json_object_get_string(klass), "MarkKey") &&
                json_object_object_get_ex(item, "keyName", &name) &&
                json_object_get_string_len(name) == 0) {
                positions.push_back(index);
            }
            ++index;
        }
    }
    json_object_put(root);
    return positions;
}

// Path B: the real Custom factory, every mode switch and the owner
// binding of the mode key.
void checkCustomFile(const std::string &name) {    const auto path = keyboardsDir + name;
    FCITX_ASSERT(stdfs::is_regular_file(path));
    auto custom = CustomKeyboard::create(path);
    FCITX_ASSERT(custom && custom->type() == KeyboardType::Custom);
    FCITX_ASSERT(std::string(custom->label()).size() > 0);
    FCITX_ASSERT(custom->mode() == 0);
    int modeStates = 0;
    for (int guard = 0; guard < 8; ++guard) {
        FCITX_ASSERT(!custom->keys().empty());
        for (const auto &key : custom->keys()) {
            FCITX_ASSERT(key);
        }
        CustomModeSwitchKey *modeKey = nullptr;
        int modeKeys = 0;
        for (const auto &key : custom->keys()) {
            if (auto *candidate = dynamic_cast<CustomModeSwitchKey *>(key.get())) {
                ++modeKeys;
                modeKey = candidate;
            }
        }
        FCITX_ASSERT(modeKeys == 1 && modeKey);
        const int before = custom->mode();
        // click() reaches the protected switchState(); the click deletes the
        // key when the mode changes: use nothing but the keyboard afterwards.
        modeKey->click(nullptr, nullptr, true);
        FCITX_ASSERT(custom->mode() != before); // owner_ is bound
        ++modeStates;
        if (custom->mode() == 0) break;
    }
    FCITX_ASSERT(modeStates >= 2); // every declared mode was used
    ++cases;
}

// The four empty-keyName MarkKeys of virtualkeyboardui-ru.ext.json are the
// keycode-first form (empty keyName + non-zero code). Their reference values
// must stay unchanged, and the factory must generate the whole layer.
void checkRuExtKeycodeFirstData() {
    const auto path = keyboardsDir + "virtualkeyboardui-ru.ext.json";
    struct Expected { const char *label; long long code; bool withShift; };
    const Expected expected[] = {
        {",", 61, true}, {".", 61, false}, {"!", 10, true}, {"?", 16, true}};
    json_object *root = json_object_from_file(path.c_str());
    FCITX_ASSERT(root && json_object_is_type(root, json_type_array));
    size_t found = 0;
    for (size_t i = 1; i < json_object_array_length(root); ++i) {
        auto *row = json_object_array_get_idx(root, i);
        if (!json_object_is_type(row, json_type_array)) {
            continue;
        }
        for (size_t j = 0; j < json_object_array_length(row); ++j) {
            auto *item = json_object_array_get_idx(row, j);
            if (!json_object_is_type(item, json_type_object)) {
                continue;
            }
            auto *klass = json_object_object_get(item, "class");
            if (!klass || strcmp(json_object_get_string(klass), "MarkKey")) {
                continue;
            }
            json_object *name = nullptr;
            if (!json_object_object_get_ex(item, "keyName", &name) ||
                json_object_get_string_len(name) != 0) {
                continue;
            }
            FCITX_ASSERT(found < 4);
            auto *code = json_object_object_get(item, "code");
            FCITX_ASSERT(code && json_object_is_type(code, json_type_int));
            FCITX_ASSERT(json_object_get_int64(code) == expected[found].code);
            auto *withShift = json_object_object_get(item, "withShift");
            FCITX_ASSERT((withShift && json_object_get_boolean(withShift)) ==
                         expected[found].withShift);
            // The label is the string element that follows the key object.
            auto *label = json_object_array_get_idx(row, j + 1);
            FCITX_ASSERT(label && json_object_is_type(label, json_type_string));
            FCITX_ASSERT(!strcmp(json_object_get_string(label),
                                 expected[found].label));
            ++found;
        }
    }
    json_object_put(root);
    FCITX_ASSERT(found == 4); // exactly the four reference entries
    ++cases;
}

// Custom validation matrix for the MarkKey keyName/code contract. Every
// case goes through the real factory (CustomKeyboard::create).
std::string writeTempFile(const char *pattern, const std::string &contents) {
    std::vector<char> buffer(pattern, pattern + strlen(pattern) + 1);
    const int fd = mkstemp(buffer.data());
    FCITX_ASSERT(fd >= 0);
    const auto written = ::write(fd, contents.data(), contents.size());
    FCITX_ASSERT(written == static_cast<ssize_t>(contents.size()));
    ::close(fd);
    return std::string(buffer.data());
}

std::string markKeyLayer(const std::string &keyJson) {
    return R"([{"Keyboard":{"label":"M","languageCode":"m",)"
           R"("numberOfLayers":1,"layerOffset":[1]},)"
           R"("ModeSwitchKey":{"numberOfStates":1,"stateLabel":["A"],)"
           R"("mode":[{"label":"a","next":"a","layer":0}]}},)"
           "[" + keyJson + R"(, "x"]])";
}

bool customAccepts(const std::string &contents) {
    const auto path = writeTempFile("/tmp/opencode/keyboard-data-markkey.XXXXXX",
                                    contents);
    bool accepted = false;
    { // The rejection diagnostics of the expected-failure cases stay captured.
        ErrorLogCapture capture;
        accepted = CustomKeyboard::create(path) != nullptr;
    }
    unlink(path.c_str());
    return accepted;
}

void checkMarkKeyValidation() {
    // Accepted: empty keyName with a valid non-zero code, with or without
    // withShift; the upper bound is the existing uint32_t code check.
    FCITX_ASSERT(customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":61})")));
    FCITX_ASSERT(customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":61,"withShift":true})")));
    FCITX_ASSERT(customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":10,"withShift":false})")));
    FCITX_ASSERT(customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":4294967295})")));
    // Rejected: empty keyName without a usable code.
    FCITX_ASSERT(!customAccepts(markKeyLayer(R"({"class":"MarkKey","keyName":""})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","withShift":true})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":0})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":-1})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":"61"})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"","code":4294967296})")));
    // Rejected: missing, null, non-string or embedded-NUL keyName on the
    // code/withShift constructor paths.
    FCITX_ASSERT(!customAccepts(markKeyLayer(R"({"class":"MarkKey","code":61})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":null,"code":61})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":61,"code":61})")));
    FCITX_ASSERT(!customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"a\u0000b","code":61})")));
    // Kept: the non-empty keyName paths and the label-only MarkKey.
    FCITX_ASSERT(customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"period","code":61,"withShift":true})")));
    FCITX_ASSERT(customAccepts(markKeyLayer(
        R"({"class":"MarkKey","keyName":"a","withShift":false})")));
    FCITX_ASSERT(customAccepts(markKeyLayer(R"({"class":"MarkKey"})")));
    // Not relaxed: other required Custom strings keep the non-empty contract.
    FCITX_ASSERT(!customAccepts(R"([{"Keyboard":{"label":"M","languageCode":"",)"
        R"("numberOfLayers":1,"layerOffset":[1]},)"
        R"("ModeSwitchKey":{"numberOfStates":1,"stateLabel":["A"],)"
        R"("mode":[{"label":"a","next":"a","layer":0}]}},)"
        R"([{"class":"MarkKey","keyName":"","code":61}, "x"]]])"));
    ++cases;
}

// Headless dispatch fixture: a real VirtualKeyboard and InputContext without
// any addon, window or event loop. The event watcher records every KeyEvent
// and, when asked to consume, calls filterAndAccept() exactly like a real
// input method does (fcitx5-anthy src/engine.cpp); Instance::postEvent then
// reports the event as handled.
struct KeyEventRecord {
    bool release;
    int code;
    KeySym sym;
    bool shift;
};

class TestContext : public InputContext {
public:
    explicit TestContext(InputContextManager &manager) : InputContext(manager) {
        created();
    }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "keyboard-data-test"; }
    void commitStringImpl(const std::string &text) override {
        commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &) override {}
    void updatePreeditImpl() override {}
    std::vector<std::string> commits;
};

class DispatchFixture {
public:
    DispatchFixture()
        : context(std::make_unique<TestContext>(instance.inputContextManager())),
          keyboard(&instance, pango.get()) {
        context->focusIn();
        watcher_ = instance.watchEvent(
            EventType::InputContextKeyEvent, EventWatcherPhase::InputMethod,
            [this](Event &event) {
                auto &keyEvent = static_cast<KeyEvent &>(event);
                const auto key = keyEvent.rawKey();
                events_.push_back({keyEvent.isRelease(), key.code(), key.sym(),
                                   key.states().test(KeyState::Shift)});
                if (consume_) {
                    keyEvent.filterAndAccept();
                }
            });
    }
    ~DispatchFixture() { context->focusOut(); }
    void consume(bool value) { consume_ = value; }
    void clear() { events_.clear(); context->commits.clear(); }
    const std::vector<KeyEventRecord> &events() const { return events_; }
    const std::vector<std::string> &commits() const { return context->commits; }
    InputContext *inputContext() { return context.get(); }
    VirtualKeyboard &vk() { return keyboard; }
private:
    char program[23] = "keyboard-data-dispatch";
    char disableAll[14] = "--disable=all";
    char *argv[3] = {program, disableAll, nullptr};
    Instance instance{2, argv}; // No addons, window or event loop.
    GObjectUniquePtr<PangoContext> pango{pango_context_new()};
    // initialize() registers the "inputState" context property that a focused
    // context needs (Instance::activateInputMethod), and the empty group gives
    // InputMethodManager::currentGroup() something to return. Addons stay off.
    struct Setup {
        explicit Setup(Instance &instance) {
            instance.initialize();
            instance.inputMethodManager().addEmptyGroup("keyboard-data-test");
        }
    } setup{instance};
    std::unique_ptr<TestContext> context;
    VirtualKeyboard keyboard;
    std::unique_ptr<HandlerTableEntry<EventHandler>> watcher_;
    std::vector<KeyEventRecord> events_;
    bool consume_ = false;
};

// The real MarkKey::click() path over the keys generated from ru.ext.
void checkMarkKeyDispatch() {
    const auto path = keyboardsDir + "virtualkeyboardui-ru.ext.json";
    auto custom = CustomKeyboard::create(path);
    FCITX_ASSERT(custom);
    DispatchFixture fx;

    // All four keycode-first keys were generated in layer 0.
    const auto positions = ruExtKeycodeFirstPositions(path);
    FCITX_ASSERT(positions.size() == 4);
    const char *labels[] = {",", ".", "!", "?"};
    const int codes[] = {61, 61, 10, 16};
    VirtualKey *keys[4] = {};
    for (int i = 0; i < 4; ++i) {
        FCITX_ASSERT(positions[i] < custom->keys().size());
        auto *key = dynamic_cast<MarkKey *>(custom->keys()[positions[i]].get());
        FCITX_ASSERT(key && !strcmp(key->label(&fx.vk()), labels[i]));
        keys[i] = key;
    }

    // The empty keyName still carries the XKB keycode through the event:
    // sym is None(0) and code is the declared keycode, for every entry.
    fx.consume(true);
    for (int i = 0; i < 4; ++i) {
        fx.clear();
        keys[i]->click(&fx.vk(), fx.inputContext(), false);
        FCITX_ASSERT(fx.events().size() >= 1);
        bool found = false;
        for (const auto &event : fx.events()) {
            found = found || (event.code == codes[i] && event.sym == 0 &&
                              !event.release);
        }
        FCITX_ASSERT(found);
        FCITX_ASSERT(fx.commits().empty()); // handled: never commits
    }

    // withShift: true wraps the key press with Shift_R press/release and
    // puts the Shift state on the key event itself.
    fx.consume(false);
    fx.clear();
    keys[0]->click(&fx.vk(), fx.inputContext(), false); // "," code 61
    FCITX_ASSERT(fx.events().size() == 3);
    FCITX_ASSERT(fx.events()[0].code == 62 && !fx.events()[0].release &&
                 fx.events()[0].shift);
    FCITX_ASSERT(fx.events()[1].code == 61 && fx.events()[1].sym == 0 &&
                 fx.events()[1].shift && !fx.events()[1].release);
    FCITX_ASSERT(fx.events()[2].code == 62 && fx.events()[2].release);
    // Unhandled press commits the label exactly once.
    FCITX_ASSERT((fx.commits() == std::vector<std::string>{","}));

    // The matching release sends the key again but never re-commits.
    fx.clear();
    keys[0]->click(&fx.vk(), fx.inputContext(), true);
    FCITX_ASSERT(fx.events().size() == 3);
    FCITX_ASSERT(fx.events()[1].code == 61 && fx.events()[1].release);
    FCITX_ASSERT(fx.commits().empty());

    // withShift: false sends one unmodified key event and commits the label.
    fx.clear();
    keys[1]->click(&fx.vk(), fx.inputContext(), false); // "." code 61
    FCITX_ASSERT(fx.events().size() == 1);
    FCITX_ASSERT(fx.events()[0].code == 61 && fx.events()[0].sym == 0 &&
                 !fx.events()[0].shift && !fx.events()[0].release);
    FCITX_ASSERT((fx.commits() == std::vector<std::string>{"."}));

    // Handled press+release: the IM saw the keycode, and the label is not
    // committed a second time.
    fx.consume(true);
    fx.clear();
    keys[0]->click(&fx.vk(), fx.inputContext(), false);
    keys[0]->click(&fx.vk(), fx.inputContext(), true);
    FCITX_ASSERT(fx.commits().empty());
    ++cases;
}

// The example-config checks write into the PkgData directory of the process's
// KeyboardTestEnvironment. Each check starts from an empty virtualkeyboardui
// directory so it cannot observe another check's files.
void resetLayoutDataDir(const std::string &dataDir) {
    std::error_code error;
    stdfs::remove_all(dataDir + "/virtualkeyboardui", error);
    FCITX_ASSERT(!error);
}

void writeDataFile(const std::string &path, const std::string &contents) {
    stdfs::create_directories(stdfs::path(path).parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(contents.data(), contents.size());
    out.close();
    FCITX_ASSERT(out.good());
}

bool hasIssue(const std::vector<LayoutDiagnostic> &diagnostics, LayoutIssue issue) {
    return std::any_of(diagnostics.begin(), diagnostics.end(),
        [=](const LayoutDiagnostic &d) { return d.issue == issue; });
}

// The example is parseable and yields the intended Custom candidates when
// the group and IM list match.
void checkExampleConfig(const std::string &dataDir) {
    const std::string example = readSourceFile(keyboardsDir + "layouts.conf.example");
    resetLayoutDataDir(dataDir);
    const auto data = dataDir + "/virtualkeyboardui";
    writeDataFile(data + "/layouts.conf", example);
    for (const auto &name : customFiles) {
        writeDataFile(data + "/" + name, readSourceFile(keyboardsDir + name));
    }
    auto &paths = StandardPath::global();
    auto configuration = readLayoutConfiguration(paths);
    FCITX_ASSERT(!hasIssue(configuration.diagnostics, LayoutIssue::ConfigMissing));
    FCITX_ASSERT(configuration.config.subItems().size() == customFiles.size());
    for (const auto &section : configuration.config.subItems()) {
        const auto name = configuration.config.valueByPath(section + "/Name");
        const auto layout = configuration.config.valueByPath(section + "/Layout");
        FCITX_ASSERT(name && layout);
        FCITX_ASSERT(stringutils::endsWith(*layout, ".ext.json"));
        std::vector<InputMethodGroupItem> items;
        items.emplace_back(*name); // registered in the group, no own layout
        auto candidates = collectLayoutCandidates(
            configuration.config, paths, section, items);
        FCITX_ASSERT(candidates.groupSettings.size() == 1);
        FCITX_ASSERT(candidates.explicitLayouts.empty());
        const auto &candidate = candidates.groupSettings[0];
        FCITX_ASSERT(candidate.groupName == section);
        FCITX_ASSERT(candidate.inputMethodName == *name);
        FCITX_ASSERT(candidate.canonicalPath ==
                     stdfs::canonical(data + "/" + *layout).string());
    }
    ++cases;
}

// A file left as layouts.conf.example is never read as the active config.
void checkExampleNotAutoLoaded(const std::string &dataDir) {
    const std::string example = readSourceFile(keyboardsDir + "layouts.conf.example");
    resetLayoutDataDir(dataDir);
    writeDataFile(dataDir + "/virtualkeyboardui/layouts.conf.example", example);
    auto &paths = StandardPath::global();
    auto configuration = readLayoutConfiguration(paths);
    FCITX_ASSERT(hasIssue(configuration.diagnostics, LayoutIssue::ConfigMissing));
    FCITX_ASSERT(configuration.sourcePath.empty());
    FCITX_ASSERT(configuration.config.subItems().empty());
    ++cases;
}

} // namespace

int main() {
    // Isolated XDG/fcitx paths for the headless fixture and the example
    // config checks; the layout JSON files are read from the source tree.
    KeyboardTestEnvironment environment;
    for (const auto &name : languageFiles) {
        std::cout << "language data: " << name << std::endl;
        checkLanguageFile(name);
    }
    checkJaZenkakuHankaku();
    checkUnknownClassIsDiagnosed();
    for (const auto &name : customFiles) {
        std::cout << "custom data: " << name << std::endl;
        checkCustomFile(name);
    }
    checkRuExtKeycodeFirstData();
    checkMarkKeyValidation();
    checkMarkKeyDispatch();
    checkExampleConfig(environment.data());
    checkExampleNotAutoLoaded(environment.data());
    std::cout << "keyboard data tests: " << cases << " cases OK" << std::endl;
    return 0;
}
