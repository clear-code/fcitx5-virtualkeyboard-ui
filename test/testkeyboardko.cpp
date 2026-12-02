/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The KO language keyboard connected to the standard layout JSON (path A).
 * Headless: a temporary user PkgData directory, the real selection path
 * through syncState() (the Hangul keyboard is wired to the IM named
 * "hangul", see imeNames in virtualkeyboardi18n.h), direct updateKeys()/
 * switchMode() calls and real key dispatch through VirtualKeyboard::click.
 * No window, no installed prefix and no user configuration outside the test
 * environment are used.
 *
 * The built-in KO arrays and the bundled ko.json start with the same labels
 * ("ᄇ" and "["), so JSON adoption is identified by the general ModeSwitchKey
 * (the built-in arrays wire HangulModeSwitchKey instead, which is a
 * SwitchKey but not a ModeSwitchKey) and by the layer key counts. Exhaustive
 * fetch and parse coverage lives in testkeyboardfetch.cpp and
 * testkeyboardus.cpp; this file covers the KO-specific connection: mode to
 * layer mapping, the KO allowed-class set, per-layer fallback, the five
 * lowercase-"keyname" MarkKeys staying label-only under the current loader
 * contract, and the built-in arrays staying available with the custom
 * layout enabled. The Custom ko.ext.json path is covered by the existing
 * testcustomkeyboard/testcustomloader tests and is not repeated here.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardhangul.h"
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json-c/json.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace stdfs = std::filesystem;

namespace {

int cases = 0;

// A minimal two-layer KO layout with distinctive labels, so a JSON-generated
// array can never be confused with the built-in Text/Mark arrays. layerOffset
// [1,2]: row 1 is layer 0 (Text), row 2 is layer 1 (Mark). The Mark layer
// carries a correctly spelled "keyName", which is the form the lowercase
// ko.json items lack; case 8 contrasts the two.
const char *validLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"NormalKey","code":25,"upperLabel":"K2","keyName":"w","upperName":"W"},"k2",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

// Same structure, different labels: used to prove that an adopted keyboard
// keeps its parsed snapshot and never re-reads the file.
const char *variantLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1001,"upperLabel":"V1","keyName":"q","upperName":"Q"},"v1",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"v,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

// Metadata defect: Keyboard is not an object.
const char *badMetadataLayout = R"JSON([
  {"Keyboard":"KR"},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

// Classes the general loader can build but KO must not wire: they need
// another I18nKeyboard subtype, or CustomKeyboard's own state. The defect
// sits in the Text layer, so Text must fall back while the valid Mark layer
// still comes from JSON.
const char *pinyinKeyLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"PinyinSpaceKey"},"k ",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

const char *customSwitchKeyLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"CustomModeSwitchKey"},"kC",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

// Unknown class and a case variant: neither is adopted as a partial success.
const char *unknownClassLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"NoSuchKeyClass"},"kX",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

const char *lowercaseClassLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"normalkey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

// Mark-layer defects: an unknown class, and a layerOffset pointing past the
// last row. The valid Text layer stays JSON while Mark falls back.
const char *unknownMarkClassLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"ModeSwitchKey"},"한#"],
  [{"class":"NoSuchKeyClass"},"k,",{"class":"ModeSwitchKey"},"한#"]
])JSON";

const char *missingMarkLayout = R"JSON([
  {"Keyboard":{"label":"KR","languageCode":"ko","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["한","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
   {"class":"ModeSwitchKey"},"한#"],
  []
])JSON";

// Records what reaches the IM and what the IM accepts, so consumed and
// unconsumed dispatch can be compared by counts, not by watcher absence:
// an event accepted here never reaches the InputMethod-phase watcher, and
// that alone would not prove the IM saw it.
class TestEngine : public InputMethodEngine {
public:
    std::vector<uint32_t> receivedCodes;
    std::vector<KeySym> receivedSyms;
    std::vector<KeySym> acceptedSyms;
    // Explicit filterAndAccept configuration: only these keys are consumed.
    std::set<uint32_t> consumeCodes;
    std::set<KeySym> consumeSyms;
    void keyEvent(const InputMethodEntry &, KeyEvent &keyEvent) override {
        const auto key = keyEvent.rawKey();
        receivedCodes.push_back(key.code());
        receivedSyms.push_back(key.sym());
        if (consumeCodes.count(key.code()) || consumeSyms.count(key.sym())) {
            keyEvent.filterAndAccept();
            acceptedSyms.push_back(key.sym());
        }
    }
    void clearObservations() {
        receivedCodes.clear();
        receivedSyms.clear();
        acceptedSyms.clear();
    }
};
class TestFactory : public AddonFactory {
public:
    AddonInstance *create(AddonManager *) override {
        engine_ = new TestEngine();
        return engine_;
    }
    TestEngine *engine() { return engine_; }

private:
    TestEngine *engine_ = nullptr;
};
class TestContext : public InputContext {
public:
    explicit TestContext(InputContextManager &manager) : InputContext(manager) {
        created();
    }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "keyboard-ko-test"; }
    void commitStringImpl(const std::string &text) override {
        commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &) override {}
    void updatePreeditImpl() override {}
    std::vector<std::string> commits;
};

struct KeyEventRecord {
    bool release;
    uint32_t code;
    KeySym sym;
    bool operator==(const KeyEventRecord &other) const {
        return release == other.release && code == other.code &&
               sym == other.sym;
    }
};

class Fixture {
public:
    Fixture() : factory(), registry{{"ko-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/ko-test.conf",
              "[Addon]\nName=KO test\nType=StaticLibrary\nLibrary=ko-test\n"
              "Category=InputMethod\nOnDemand=True\n");
        // The Hangul keyboard is wired to the IM named "hangul" (an add-on
        // IM, not a simple keyboard-*): see imeNames in virtualkeyboardi18n.h.
        write(environment.data() + "/inputmethod/hangul.conf",
              "[InputMethod]\nName=hangul\nLangCode=ko\nAddon=ko-test\n");
        char program[] = "testkeyboardko";
        char disable[] = "--disable=all";
        char enable[] = "--enable=ko-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Main");
        InputMethodGroup group("Main");
        group.setDefaultLayout("ko");
        group.inputMethodList().emplace_back("hangul");
        group.setDefaultInputMethod("hangul");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Main");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("hangul");
        pango.reset(pango_context_new());
        // NormalKey::label() reads the keyboard's shift state, so label
        // checks always pass this real keyboard, never nullptr.
        labelVk_ = std::make_unique<VirtualKeyboard>(instance.get(),
                                                     pango.get());
        keyWatcher_ = instance->watchEvent(
            EventType::InputContextKeyEvent, EventWatcherPhase::InputMethod,
            [this](Event &event) {
                auto &keyEvent = static_cast<KeyEvent &>(event);
                const auto key = keyEvent.rawKey();
                keyEvents_.push_back({keyEvent.isRelease(), key.code(),
                                      key.sym()});
            });
        virtualWatcher_ = instance->watchEvent(
            EventType::InputContextVirtualKeyboardEvent, EventWatcherPhase::PreInputMethod,
            [this](Event &event) {
                const auto converted = static_cast<VirtualKeyboardEvent &>(event).toKeyEvent();
                FCITX_ASSERT(converted);
                const auto key = converted->rawKey();
                virtualEvents_.push_back({converted->isRelease(), key.code(), key.sym()});
            });
    }
    ~Fixture() { context->focusOut(); }

    void write(const std::string &path, const std::string &text) {
        FCITX_ASSERT(path.compare(0, environment.root.size() + 1,
                                  environment.root + "/") == 0);
        stdfs::create_directories(stdfs::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(text.data(), text.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    std::string userLayout() const {
        return environment.data() + "/virtualkeyboardui/"
                                  "virtualkeyboardui-ko.json";
    }
    // A lower-priority system location with the same file name.
    std::string systemLayout() const {
        return environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "virtualkeyboardui-ko.json";
    }
    void clearLayouts() {
        std::error_code ignored;
        stdfs::remove(userLayout(), ignored);
        stdfs::remove(systemLayout(), ignored);
    }
    std::unique_ptr<VirtualKeyboard> keyboard() {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(),
                                                        pango.get());
        result->setInputContext(context.get());
        return result;
    }
    HangulKeyboard *ko(VirtualKeyboard &vk) {
        FCITX_ASSERT(vk.i18nKeyboard()->type() == KeyboardType::Hangul);
        return vk.i18nKeyboard<HangulKeyboard>();
    }
    VirtualKeyboard *labelKeyboard() { return labelVk_.get(); }
    TestEngine *engine() { return factory.engine(); }
    void clearKeyEvents() { keyEvents_.clear(); virtualEvents_.clear(); }
    void clearCommits() { context->commits.clear(); }
    const std::vector<KeyEventRecord> &keyEvents() const { return keyEvents_; }
    const std::vector<KeyEventRecord> &virtualEvents() const { return virtualEvents_; }

    KeyboardTestEnvironment environment; // Outlives Core and its path cache.
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;
    std::unique_ptr<VirtualKeyboard> labelVk_;

private:
    std::unique_ptr<HandlerTableEntry<EventHandler>> keyWatcher_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> virtualWatcher_;
    std::vector<KeyEventRecord> keyEvents_;
    std::vector<KeyEventRecord> virtualEvents_;
};

std::string readSourceFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    FCITX_ASSERT(in.is_open() && !in.bad());
    return out.str();
}

// Fixture oracle for the real data file: the loader generates exactly one
// key per string element plus one per DummyKey property object. ko.json
// groups four rows per layer through layerOffset [1, 5].
size_t layerKeyCount(const std::string &path, size_t layer) {
    json_object *root = json_object_from_file(path.c_str());
    FCITX_ASSERT(root && json_object_is_type(root, json_type_array));
    auto *keyboard = json_object_object_get(json_object_array_get_idx(root, 0),
                                            "Keyboard");
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    FCITX_ASSERT(offsets && json_object_is_type(offsets, json_type_array) &&
                 layer < static_cast<size_t>(json_object_array_length(offsets)));
    const size_t start =
        json_object_get_int64(json_object_array_get_idx(offsets, layer));
    const size_t end = static_cast<size_t>(layer) + 1 <
            static_cast<size_t>(json_object_array_length(offsets))
        ? json_object_get_int64(json_object_array_get_idx(offsets, layer + 1))
        : static_cast<size_t>(json_object_array_length(root));
    size_t count = 0;
    for (size_t row = start; row < end; ++row) {
        auto *elements = json_object_array_get_idx(root, row);
        FCITX_ASSERT(elements && json_object_is_type(elements, json_type_array));
        for (size_t i = 0; i < static_cast<size_t>(json_object_array_length(elements)); ++i) {
            json_object *item = json_object_array_get_idx(elements, i);
            if (json_object_is_type(item, json_type_string)) {
                ++count;
            } else if (json_object_is_type(item, json_type_object)) {
                auto *klass = json_object_object_get(item, "class");
                if (klass && json_object_is_type(klass, json_type_string) &&
                    !strcmp(json_object_get_string(klass), "DummyKey")) {
                    ++count;
                }
            }
        }
    }
    json_object_put(root);
    return count;
}

bool hasLabel(VirtualKeyboard *vk,
              const std::vector<std::unique_ptr<VirtualKey>> &keys,
              const char *label) {
    return std::any_of(keys.begin(), keys.end(), [&](const auto &key) {
        return !strcmp(key->label(vk), label);
    });
}

VirtualKey *findLabel(VirtualKeyboard *vk,
                      const std::vector<std::unique_ptr<VirtualKey>> &keys,
                      const char *label) {
    for (const auto &key : keys) {
        if (!strcmp(key->label(vk), label)) return key.get();
    }
    FCITX_ASSERT(false);
    return nullptr;
}

// JSON adoption marker: the general ModeSwitchKey. The built-in arrays wire
// HangulModeSwitchKey, a SwitchKey subclass that is not a ModeSwitchKey.
bool hasModeSwitchKey(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    return std::any_of(keys.begin(), keys.end(), [](const auto &key) {
        return dynamic_cast<ModeSwitchKey *>(key.get()) != nullptr;
    });
}

size_t switchKeyIndex(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    for (size_t i = 0; i < keys.size(); ++i) {
        if (dynamic_cast<ModeSwitchKey *>(keys[i].get())) return i;
    }
    FCITX_ASSERT(false);
    return 0;
}

// The built-in fallback arrays are identified by their first key ("ᄇ" for
// Text, "[" for Mark) and by the absence of a JSON-generated ModeSwitchKey.
// JSON fixtures never use these labels; the real ko.json does, so there the
// marker is checked separately together with the layer counts.
void expectBuiltinText(VirtualKeyboard *vk, HangulKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "ᄇ"));
    FCITX_ASSERT(!hasModeSwitchKey(keyboard.keys()));
}
void expectBuiltinMark(VirtualKeyboard *vk, HangulKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "["));
    FCITX_ASSERT(!hasModeSwitchKey(keyboard.keys()));
}

// Park every key outside the click point, then place just this one, so
// findClickedKey() cannot hit a previous iteration's key.
void placeOnlyKey(VirtualKeyboard &vk, VirtualKey *key) {
    for (auto &k : vk.keys()) k->setRegion(-1000, -1000);
    key->setRegion(0, 0);
}

// 1. No layout file anywhere: the built-in arrays and their switching are
// kept, exactly as in the ENABLE_CUSTOM_LAYOUT=OFF build.
void checkBuiltinFallback(Fixture &fx) {
    fx.clearLayouts();
    HangulKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    ++cases;
}

// 2. A valid JSON file generates both layers: Text/Mark map to layer 0/1,
// the correctly spelled keyName form is accepted, and the general
// ModeSwitchKey is wired into both arrays.
void checkFixtureAdoption(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    HangulKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
    FCITX_ASSERT(keyboard.keys().size() == 3);
    auto *first = dynamic_cast<NormalKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(first && !strcmp(first->label(fx.labelKeyboard()), "k1"));
    FCITX_ASSERT(first->width() == 70.0);
    FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Mark);
    FCITX_ASSERT(keyboard.keys().size() == 2);
    auto *mark = dynamic_cast<MarkKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(mark && !strcmp(mark->label(fx.labelKeyboard()), "k,"));
    FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
    ++cases;
}

// 3. The real adopted data file through the full selection path: both layer
// counts match the file (four rows per layer), the JSON ModeSwitchKey
// proves adoption (the built-in arrays would carry HangulModeSwitchKey),
// upperLabel reaches the label only with the shift state on, and the real
// NumberKey keeps its existing behavior: its event reaches the IM (recorded
// by the engine), an unprocessed press commits once, and a consumed key
// commits nothing.
void checkRealDataAdoption(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ko.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);
    FCITX_ASSERT(textCount > 0 && markCount > 0);

    auto vk = fx.keyboard();
    auto *keyboard = fx.ko(*vk);
    FCITX_ASSERT(keyboard->mode() == HangulKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    FCITX_ASSERT(hasModeSwitchKey(vk->keys())); // JSON, not built-in
    FCITX_ASSERT(!strcmp(vk->keys()[0]->label(fx.labelKeyboard()), "ᄇ"));
    fx.labelKeyboard()->toggleShift();
    FCITX_ASSERT(!strcmp(vk->keys()[0]->label(fx.labelKeyboard()), "ᄈ"));
    fx.labelKeyboard()->toggleShift();

    // NumberKey "1" through the real click path, not consumed: press and
    // release dispatch the label-derived key (the ko.json NumberKeys declare
    // no code, so the event carries the "1" keysym with code 0; the engine
    // records both events), and the press commits "1" exactly once.
    auto *numberKey = findLabel(fx.labelKeyboard(), vk->keys(), "1");
    placeOnlyKey(*vk, numberKey);
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key one("1");
    // code0 NumberKey now deliberately bypasses ordinary KeyEvent watchers;
    // keep both the dedicated-event shape and the engine's receive/accept checks.
    FCITX_ASSERT(fx.keyEvents().empty());
    FCITX_ASSERT((fx.virtualEvents() == std::vector<KeyEventRecord>{
                     {false, 0, one.sym()}, {true, 0, one.sym()}}));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{one.sym(), one.sym()}));
    FCITX_ASSERT(fx.engine()->acceptedSyms.empty());
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"1"}));

    // Same key, consumed by the IM: the engine received the same two events
    // but accepted both, and nothing is committed: no duplication between
    // the IM and the keyboard.
    fx.engine()->consumeSyms.insert(one.sym());
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{one.sym(), one.sym()}));
    FCITX_ASSERT((fx.engine()->acceptedSyms ==
                  std::vector<KeySym>{one.sym(), one.sym()}));
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->consumeSyms.clear();
    ++cases;
}

// 4. The real ModeSwitchKey click path: press alone must not switch, the
// release must switch layers (and the clicked key is deleted by the switch
// it triggers), and the Mark layer's own ModeSwitchKey switches back.
void checkRealModeSwitchClick(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ko.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);

    auto vk = fx.keyboard();
    auto *keyboard = fx.ko(*vk);
    FCITX_ASSERT(vk->keys().size() == textCount);

    auto *switchKey = vk->keys()[switchKeyIndex(vk->keys())].get();
    switchKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(keyboard->mode() == HangulKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    // Release: the clicked key is deleted by the switch it triggers.
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->mode() == HangulKeyboardMode::Mark);
    FCITX_ASSERT(vk->keys().size() == markCount);
    auto *backKey = vk->keys()[switchKeyIndex(vk->keys())].get();
    backKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(keyboard->mode() == HangulKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    ++cases;
}

// 5. Hangul display label versus Latin keysym/code: the real first Text key
// shows "ᄇ" but dispatches the declared code 24 with the "q" keysym, never
// a Hangul keysym. Unprocessed, the key is forwarded and nothing is
// committed (the Hangul text is the IM's job, not a direct commit); when
// the IM consumes the same event, the engine accepted counts prove the IM
// saw it and the keyboard still commits nothing.
void checkHangulLabelVersusLatinKeysym(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ko.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.ko(*vk);
    auto *key = vk->keys()[0].get();
    FCITX_ASSERT(dynamic_cast<NormalKey *>(key));
    FCITX_ASSERT(!strcmp(key->label(fx.labelKeyboard()), "ᄇ"));
    placeOnlyKey(*vk, key);

    // Not consumed: the Latin keysym reaches the IM, no commit.
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key q("q");
    FCITX_ASSERT((fx.keyEvents() == std::vector<KeyEventRecord>{
                     {false, 24, q.sym()}, {true, 24, q.sym()}}));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{q.sym(), q.sym()}));
    FCITX_ASSERT(fx.engine()->acceptedSyms.empty());
    FCITX_ASSERT(fx.context->commits.empty());

    // Consumed by the IM: same received counts, both accepted, still no
    // commit from the keyboard.
    fx.engine()->consumeCodes.insert(24);
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{q.sym(), q.sym()}));
    FCITX_ASSERT((fx.engine()->acceptedSyms ==
                  std::vector<KeySym>{q.sym(), q.sym()}));
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->consumeCodes.clear();
    ++cases;
}

// 6. Shift display and dispatch on the real data: with the keyboard's shift
// state on the label switches to the Hangul upperLabel "ᄈ", while the
// dispatched key is the shift-converted Latin keysym (upperName "Q").
// Unprocessed, its character "Q" is committed once on press (never the
// Hangul label); when the IM consumes it, nothing is committed.
void checkShiftDisplayAndDispatch(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ko.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.ko(*vk);
    auto *key = vk->keys()[0].get();
    placeOnlyKey(*vk, key);
    vk->toggleShift();
    FCITX_ASSERT(!strcmp(key->label(vk.get()), "ᄈ"));

    // Not consumed: press commits the converted keysym character once.
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    const Key shift("SHIFT_Shift_R");
    const Key Q("SHIFT_Q");
    FCITX_ASSERT((fx.keyEvents() == std::vector<KeyEventRecord>{
                     {false, 62, shift.sym()}, {false, 24, Q.sym()},
                     {true, 62, shift.sym()}}));
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"Q"}));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"Q"}));

    // Consumed by the IM: the accepted key event is filtered before the
    // InputMethod-phase watcher can record it, so only the surrounding
    // SHIFT_Shift_R modifier events are observed there; the engine's own
    // counts show the key itself was received and accepted, and no commit
    // happens at all.
    fx.engine()->consumeSyms.insert(Q.sym());
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    const std::vector<KeyEventRecord> modifiers{
        {false, 62, shift.sym()}, {true, 62, shift.sym()}};
    FCITX_ASSERT(fx.keyEvents() == modifiers);
    FCITX_ASSERT(std::count(fx.engine()->receivedSyms.begin(),
                            fx.engine()->receivedSyms.end(), Q.sym()) == 1);
    FCITX_ASSERT((fx.engine()->acceptedSyms == std::vector<KeySym>{Q.sym()}));
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->consumeSyms.clear();
    vk->toggleShift();
    ++cases;
}

// 7. The five ko.json MarkKeys that spell "keyname" in lowercase: the
// current loader reads only "keyName", so these keys carry neither a name
// nor a code and stay label-only. A press commits the label once, the
// release never commits again, and no KeyEvent at all is dispatched from
// them (watcher and engine both record nothing). The built-in Text array
// wires the same five labels with correct keyNames, so it does dispatch
// key events: the contrast shows the lowercase spelling is ignored, not
// honored.
void checkLowercaseKeynameMarkKeysLabelOnly(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ko.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    // The five items identified from the real data: Text-layer MarkKeys
    // with lowercase "keyname" minus, comma, period, exclam, question.
    const char *labels[] = {"-", ",", ".", "!", "?"};
    {
        auto vk = fx.keyboard();
        fx.ko(*vk);
        for (const char *label : labels) {
            auto *key = findLabel(fx.labelKeyboard(), vk->keys(), label);
            FCITX_ASSERT(dynamic_cast<MarkKey *>(key));
            placeOnlyKey(*vk, key);
            fx.clearKeyEvents();
            fx.clearCommits();
            fx.engine()->clearObservations();
            FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
            FCITX_ASSERT(fx.keyEvents().empty()); // no key event at all
            FCITX_ASSERT(fx.virtualEvents().empty());
            FCITX_ASSERT(fx.engine()->receivedSyms.empty());
            FCITX_ASSERT(fx.engine()->acceptedSyms.empty());
            FCITX_ASSERT((fx.context->commits ==
                          std::vector<std::string>{label}));
            FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
            FCITX_ASSERT(fx.keyEvents().empty());
            FCITX_ASSERT(fx.virtualEvents().empty());
            FCITX_ASSERT(fx.engine()->receivedSyms.empty());
            FCITX_ASSERT((fx.context->commits ==
                          std::vector<std::string>{label}));
        }
    }
    // Contrast: the built-in Text array (no file) wires the same labels
    // with correct keyNames, so its first "-" press does dispatch a key
    // event that the engine receives.
    fx.clearLayouts();
    {
        auto vk = fx.keyboard();
        fx.ko(*vk);
        auto *key = findLabel(fx.labelKeyboard(), vk->keys(), "-");
        FCITX_ASSERT(dynamic_cast<MarkKey *>(key));
        placeOnlyKey(*vk, key);
        fx.clearKeyEvents();
        fx.clearCommits();
        fx.engine()->clearObservations();
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
        const Key minus("minus");
        FCITX_ASSERT(fx.keyEvents().empty());
        FCITX_ASSERT((fx.virtualEvents() == std::vector<KeyEventRecord>{
                         {false, 0, minus.sym()}}));
        FCITX_ASSERT((fx.engine()->receivedSyms ==
                      std::vector<KeySym>{minus.sym()}));
        FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"-"}));
    }
    ++cases;
}

// 8. A fixture MarkKey with the correctly spelled "keyName" is distinct
// from the label-only keys above: its press and release reach the IM (the
// engine records both). Unprocessed, the press still commits the label
// once; when the IM consumes it, no commit happens at all.
void checkCorrectKeyNameFixtureDistinct(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    auto vk = fx.keyboard();
    auto *keyboard = fx.ko(*vk);
    keyboard->switchMode(); // fixture Mark layer
    auto *key = findLabel(fx.labelKeyboard(), vk->keys(), "k,");
    FCITX_ASSERT(dynamic_cast<MarkKey *>(key));
    placeOnlyKey(*vk, key);
    const Key comma("comma");

    // Not consumed: two events received, none accepted, one commit.
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{comma.sym(), comma.sym()}));
    FCITX_ASSERT(fx.engine()->acceptedSyms.empty());
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"k,"}));

    // Consumed: same received counts, both accepted, zero commits.
    fx.engine()->consumeSyms.insert(comma.sym());
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{comma.sym(), comma.sym()}));
    FCITX_ASSERT((fx.engine()->acceptedSyms ==
                  std::vector<KeySym>{comma.sym(), comma.sym()}));
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->consumeSyms.clear();
    ++cases;
}

// 9. Invalid syntax and invalid metadata both fall back to the built-in
// arrays; the mode stays as requested.
void checkInvalidData(Fixture &fx) {
    const char *invalid[] = {"not JSON", badMetadataLayout};
    for (const char *text : invalid) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 10. Classes KO must not adopt: language-specific keys, CustomModeSwitchKey,
// an unknown class and a case variant. The Text layer falls back to the
// built-in array while the untouched Mark layer still comes from JSON.
void checkDisallowedKeyClasses(Fixture &fx) {
    const char *bad[] = {pinyinKeyLayout, customSwitchKeyLayout,
                         unknownClassLayout, lowercaseClassLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "k "));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "kC"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "kX"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Mark);
        FCITX_ASSERT(keyboard.keys().size() == 2);
        FCITX_ASSERT(dynamic_cast<MarkKey *>(keyboard.keys()[0].get()) &&
                     !strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "k,"));
        FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 11. Text loads from JSON but Mark is broken (an unknown class or a layer
// offset pointing at an empty row): Mark falls back to its own built-in
// array while mode() stays Mark, and switching back still works.
void checkTextOkMarkFallback(Fixture &fx) {
    const char *markBroken[] = {unknownMarkClassLayout, missingMarkLayout};
    for (const char *text : markBroken) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text); // only layer 1 is broken
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
    }
    ++cases;
}

// 12. An invalid user file must not fall through to a valid lower-priority
// file with the same name, and an adopted keyboard keeps its parsed
// snapshot: rewriting the file under it does not change the arrays of an
// existing object.
void checkInvalidUserBeatsLowerAndSnapshot(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.systemLayout(), validLayout);
    fx.write(fx.userLayout(), "not JSON");
    {
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
    }
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
        fx.write(fx.userLayout(), variantLayout);
        keyboard.switchMode();
        FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "k,"));
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "v1") &&
                     !hasLabel(fx.labelKeyboard(), keyboard.keys(), "v,"));
    }
    ++cases;
}

// 13. Ownership and destruction order: each layer switch replaces the whole
// key vector and destroys the previous keys before the JSON snapshot they
// may borrow strings from, and destroying the keyboard after several layer
// switches must not touch a destroyed key. The self-destroying callback
// (a ModeSwitchKey release deleting itself) is covered by case 4's
// !pushingKey() check. Run under ASan/UBSan this exercises the order.
void checkOwnershipDestructionOrder(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
        keyboard.switchMode(); // old Text keys destroyed before the old owner
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k,"));
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1"));
    } // ~HangulKeyboard clears keys_ before destroying loader_
    ++cases;
}

// The fetch and layer work of the real data file must complete quickly; a
// blocking read is bounded by alarm(5) and abnormal termination is a
// failure, never a success.
void checkRealDataBounded(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ko.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        HangulKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Text);
        FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == HangulKeyboardMode::Mark);
        FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
        // _exit(): the inherited Core allocations are not reported as leaks.
        _exit(0);
    }
    int status = 0;
    FCITX_ASSERT(waitpid(pid, &status, 0) == pid);
    FCITX_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    ++cases;
}

} // namespace

int main() {
    Fixture fx;
    checkBuiltinFallback(fx);
    checkFixtureAdoption(fx);
    checkRealDataAdoption(fx);
    checkRealModeSwitchClick(fx);
    checkHangulLabelVersusLatinKeysym(fx);
    checkShiftDisplayAndDispatch(fx);
    checkLowercaseKeynameMarkKeysLabelOnly(fx);
    checkCorrectKeyNameFixtureDistinct(fx);
    checkInvalidData(fx);
    checkDisallowedKeyClasses(fx);
    checkTextOkMarkFallback(fx);
    checkInvalidUserBeatsLowerAndSnapshot(fx);
    checkOwnershipDestructionOrder(fx);
    checkRealDataBounded(fx);
    std::cout << "testkeyboardko: " << cases << " cases passed" << std::endl;
    return 0;
}
