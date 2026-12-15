/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The Pinyin language keyboard connected to the standard zh_CN layout JSON
 * (path A). Headless: a temporary user PkgData directory, the real selection
 * path through syncState() (the Pinyin keyboard is wired to the IM named
 * "pinyin", see imeNames in virtualkeyboardi18n.h), direct updateKeys()/
 * switchMode()/toggleMark() calls and real key dispatch through
 * VirtualKeyboard::click. No window, no installed prefix and no user
 * configuration outside the test environment are used.
 *
 * The built-in arrays and the bundled zh_CN.json carry the same labels and
 * the same 57 keys per layer (the data was generated from the arrays), so
 * JSON adoption is identified by the metadata default width 60.0 on the
 * Text-layer NormalKeys and by the generic EnterKey that only the JSON Mark
 * layer carries; the built-in arrays wire PinyinEnterKey instead. The JSON
 * AdditionalMark layer is behaviorally identical to the built-in array, so
 * the three-layer state mapping is proven separately with a fixture whose
 * layers have distinct labels. Exhaustive fetch and parse coverage lives in
 * testkeyboardfetch.cpp and testkeyboardus.cpp; this file covers the
 * Pinyin-specific connection: mode and toggle to layer mapping, the Pinyin
 * allowed-class set, per-layer fallback and recovery, the preedit-dependent
 * PinyinSpaceKey/PinyinEnterKey labels driven through the real Core input
 * panel, and the generic EnterKey versus PinyinEnterKey label and dispatch
 * comparison. The constructor preconditions of the specific keys are covered
 * by testkeyboardlanguagekeys.cpp.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardpinyin.h"
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/text.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json-c/json.h>
#include <set>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace stdfs = std::filesystem;

namespace {

int cases = 0;

// A three-layer Pinyin layout with distinct labels per layer, so a
// JSON-generated array can never be confused with the built-in Text/Mark/
// AdditionalMark arrays and the state-to-layer mapping is directly visible.
// layerOffset [1,2,3]: rows 1, 2 and 3 are layers 0, 1 and 2. The metadata
// default width 60.0 marks the Text layer as JSON-generated.
const char *validLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

// Same structure, different labels: used to prove that an adopted keyboard
// keeps its parsed snapshot and never re-reads the file.
const char *variantLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1001,"upperLabel":"V1","keyName":"q","upperName":"Q"},"v1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"v,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"va",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

// Metadata defect: Keyboard is not an object.
const char *badMetadataLayout = R"JSON([
  {"Keyboard":"CN"},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

// Text-layer defects. Each one must fall back to the built-in Text array
// while the untouched Mark layer still comes from JSON:
// - ChewingNumberKey: another language's specific key
// - generic ModeSwitchKey: its switchState()/currentIndex() wire only ru/us/ko
// - CustomModeSwitchKey: requires CustomKeyboard's own state
// - unknown class and a case variant
// - NormalKey with a negative code and MarkKey with a negative width:
//   arguments the constructors and the geometry must not receive
const char *chewingKeyLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"ChewingNumberKey","code":10,"keyName":"1"},"p9",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *genericModeSwitchLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *customSwitchKeyLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"CustomModeSwitchKey"},"pC"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *unknownClassLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"NoSuchKeyClass"},"pX",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *lowercaseClassLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"normalkey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *negativeCodeLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":-1,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *negativeWidthLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q","width":-5},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

// Mark-layer defects only: an unknown class, and a layerOffset pointing at
// an empty row. The valid Text and AdditionalMark layers stay JSON while
// Mark falls back to its own built-in array, and the next valid layer
// resumes JSON.
const char *unknownMarkClassLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [{"class":"NoSuchKeyClass"},"p,",
   {"class":"PinyinMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

const char *missingMarkLayout = R"JSON([
  {"Keyboard":{"label":"CN","languageCode":"zh_CN","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"P1","keyName":"q","upperName":"Q"},"p1",
   {"class":"PinyinModeSwitchKey"},"A#"],
  [],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"PinyinEnterKey"},"\u786e\u8ba4"]
])JSON";

// Records what reaches the IM and what the IM accepts, so consumed and
// unconsumed dispatch can be compared by counts, not by watcher absence.
// It also drives the preedit state: when preeditText is set, every key
// event writes it into the context's input panel through the real Core
// path (InputPanel::setPreedit + InputContext::updateUserInterface), which
// is exactly what VirtualKeyboard::isPreediting() reads.
class TestEngine : public InputMethodEngine {
public:
    std::vector<uint32_t> receivedCodes;
    std::vector<KeySym> receivedSyms;
    std::vector<KeySym> acceptedSyms;
    std::set<uint32_t> consumeCodes;
    std::set<KeySym> consumeSyms;
    std::string preeditText;
    bool clearPreedit = false;
    void keyEvent(const InputMethodEntry &, KeyEvent &keyEvent) override {
        const auto key = keyEvent.rawKey();
        receivedCodes.push_back(key.code());
        receivedSyms.push_back(key.sym());
        if (consumeCodes.count(key.code()) || consumeSyms.count(key.sym())) {
            keyEvent.filterAndAccept();
            acceptedSyms.push_back(key.sym());
        }
        auto *inputContext = keyEvent.inputContext();
        if (!preeditText.empty()) {
            inputContext->inputPanel().setPreedit(Text(preeditText));
            inputContext->updateUserInterface(
                UserInterfaceComponent::InputPanel);
        } else if (clearPreedit) {
            inputContext->inputPanel().setPreedit(Text());
            inputContext->updateUserInterface(
                UserInterfaceComponent::InputPanel);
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
    const char *frontend() const override { return "keyboard-pinyin-test"; }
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
    Fixture() : factory(), registry{{"pinyin-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/pinyin-test.conf",
              "[Addon]\nName=Pinyin test\nType=StaticLibrary\n"
              "Library=pinyin-test\nCategory=InputMethod\nOnDemand=True\n");
        // The Pinyin keyboard is wired to the IM named "pinyin" (an add-on
        // IM, not a simple keyboard-*): see imeNames in virtualkeyboardi18n.h.
        // 0647956 corrected this initial selection; the fixture below is the
        // regression check that the "pinyin" name still selects it.
        write(environment.data() + "/inputmethod/pinyin.conf",
              "[InputMethod]\nName=pinyin\nLangCode=zh_CN\nAddon=pinyin-test\n");
        char program[] = "testkeyboardpinyin";
        char disable[] = "--disable=all";
        char enable[] = "--enable=pinyin-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Main");
        InputMethodGroup group("Main");
        group.setDefaultLayout("zh_CN");
        group.inputMethodList().emplace_back("pinyin");
        group.setDefaultInputMethod("pinyin");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Main");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("pinyin");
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
                                  "virtualkeyboardui-zh_CN.json";
    }
    // A lower-priority system location with the same file name.
    std::string systemLayout() const {
        return environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "virtualkeyboardui-zh_CN.json";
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
    PinyinKeyboard *pinyin(VirtualKeyboard &vk) {
        FCITX_ASSERT(vk.i18nKeyboard()->type() == KeyboardType::Pinyin);
        return vk.i18nKeyboard<PinyinKeyboard>();
    }
    VirtualKeyboard *labelKeyboard() { return labelVk_.get(); }
    TestEngine *engine() { return factory.engine(); }
    void clearKeyEvents() { keyEvents_.clear(); }
    void clearCommits() { context->commits.clear(); }
    const std::vector<KeyEventRecord> &keyEvents() const { return keyEvents_; }

    KeyboardTestEnvironment environment; // Outlives Core and its path cache.
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;
    std::unique_ptr<VirtualKeyboard> labelVk_;

private:
    std::unique_ptr<HandlerTableEntry<EventHandler>> keyWatcher_;
    std::vector<KeyEventRecord> keyEvents_;
};

std::string readSourceFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    FCITX_ASSERT(in.is_open() && !in.bad());
    return out.str();
}

// Fixture oracle for the real data file: the loader generates exactly one
// key per string element plus one per DummyKey property object. zh_CN.json
// groups four rows per layer through layerOffset [1, 5, 9].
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

// JSON adoption marker for the Mark layer: the generic EnterKey. The
// built-in arrays wire PinyinEnterKey, an EnterKey subclass, so the plain
// form appears only in the JSON Mark layer.
bool hasGenericEnter(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    return std::any_of(keys.begin(), keys.end(), [](const auto &key) {
        return dynamic_cast<EnterKey *>(key.get()) &&
               !dynamic_cast<PinyinEnterKey *>(key.get());
    });
}

size_t pinyinSwitchKeyIndex(
    const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    for (size_t i = 0; i < keys.size(); ++i) {
        if (dynamic_cast<PinyinModeSwitchKey *>(keys[i].get())) return i;
    }
    FCITX_ASSERT(false);
    return 0;
}

// The built-in fallback arrays are identified by their first key ("q" for
// Text, the left double quotation mark for Mark, "[" for AdditionalMark)
// and by the absence of the JSON-only generic EnterKey. JSON fixtures
// never use these labels; the real zh_CN.json does, so there the markers
// are the metadata default width and the generic EnterKey, checked
// separately.
void expectBuiltinText(VirtualKeyboard *vk, PinyinKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "q"));
    FCITX_ASSERT(!hasGenericEnter(keyboard.keys()));
}
void expectBuiltinMark(VirtualKeyboard *vk, PinyinKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "\u201c"));
    FCITX_ASSERT(!hasGenericEnter(keyboard.keys()));
}
void expectBuiltinAdditional(VirtualKeyboard *vk, PinyinKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "["));
    FCITX_ASSERT(!hasGenericEnter(keyboard.keys()));
}

// Park every key outside the click point, then place just this one, so
// findClickedKey() cannot hit a previous iteration's key.
void placeOnlyKey(VirtualKeyboard &vk, VirtualKey *key) {
    for (auto &k : vk.keys()) k->setRegion(-1000, -1000);
    key->setRegion(0, 0);
}

// 1. No layout file anywhere: the built-in arrays and their mode and toggle
// switching are kept, exactly as in the ENABLE_CUSTOM_LAYOUT=OFF build.
void checkBuiltinFallback(Fixture &fx) {
    fx.clearLayouts();
    PinyinKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    expectBuiltinAdditional(fx.labelKeyboard(), keyboard);
    keyboard.toggleMark();
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    ++cases;
}

// 2. A valid three-layer JSON file: Text maps to layer 0, Mark to layer 1
// and Mark with the toggle on to layer 2, in both switch directions.
void checkFixtureLayerMapping(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    PinyinKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    keyboard.toggleMark();
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    ++cases;
}

// 3. The real zh_CN.json through the full selection path: all three layers
// are adopted with the file's own key counts. The Text layer carries the
// metadata default width 60.0 (the built-in NormalKeys do not), the Mark
// layer carries the generic EnterKey (the built-in array wires
// PinyinEnterKey), and the AdditionalMark layer is the only Mark-mode page
// without that generic EnterKey. Its content is behaviorally identical to
// the built-in array, so the case-to-layer mapping itself is proven by
// case 2; here the counts and the two markers prove all three layers load.
void checkRealDataAdoption(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);
    const size_t additionalCount = layerKeyCount(source, 2);
    FCITX_ASSERT(textCount > 0 && markCount > 0 && additionalCount > 0);

    auto vk = fx.keyboard();
    auto *keyboard = fx.pinyin(*vk);
    FCITX_ASSERT(keyboard->mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    auto *first = dynamic_cast<NormalKey *>(vk->keys()[0].get());
    FCITX_ASSERT(first && !strcmp(first->label(fx.labelKeyboard()), "q"));
    FCITX_ASSERT(first->width() == 60.0); // JSON metadata default
    keyboard->switchMode();
    FCITX_ASSERT(keyboard->mode() == PinyinKeyboardMode::Mark);
    FCITX_ASSERT(!keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == markCount);
    FCITX_ASSERT(hasGenericEnter(vk->keys())); // JSON-only marker
    keyboard->toggleMark();
    FCITX_ASSERT(keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == additionalCount);
    FCITX_ASSERT(!hasGenericEnter(vk->keys())); // layer 2, not layer 1
    FCITX_ASSERT(std::any_of(vk->keys().begin(), vk->keys().end(),
                             [](const auto &key) {
                                 return dynamic_cast<PinyinMarkToggleKey *>(
                                            key.get()) != nullptr;
                             }));
    ++cases;
}

// 4. The real PinyinModeSwitchKey click path: press alone must not switch,
// the release must switch layers (and the clicked key is deleted by the
// switch it triggers), and the Mark layer's own switch key switches back.
void checkRealModeSwitchClick(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);

    auto vk = fx.keyboard();
    auto *keyboard = fx.pinyin(*vk);
    FCITX_ASSERT(vk->keys().size() == textCount);

    auto *switchKey = vk->keys()[pinyinSwitchKeyIndex(vk->keys())].get();
    switchKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(keyboard->mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    // Release: the clicked key is deleted by the switch it triggers.
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->mode() == PinyinKeyboardMode::Mark);
    FCITX_ASSERT(vk->keys().size() == markCount);
    auto *backKey = vk->keys()[pinyinSwitchKeyIndex(vk->keys())].get();
    backKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(keyboard->mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    ++cases;
}

// 5. The real PinyinMarkToggleKey click path: press alone must not toggle,
// the release turns the additional-mark page on, and another press and
// release turn it off again.
void checkRealMarkToggleClick(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t markCount = layerKeyCount(source, 1);
    const size_t additionalCount = layerKeyCount(source, 2);

    auto vk = fx.keyboard();
    auto *keyboard = fx.pinyin(*vk);
    keyboard->switchMode();
    FCITX_ASSERT(vk->keys().size() == markCount);
    FCITX_ASSERT(hasGenericEnter(vk->keys()));

    auto *toggleKey = findLabel(fx.labelKeyboard(), vk->keys(), "\u66f4\u591a");
    FCITX_ASSERT(dynamic_cast<PinyinMarkToggleKey *>(toggleKey));
    placeOnlyKey(*vk, toggleKey);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(!keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == markCount);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == additionalCount);
    auto *backKey = findLabel(fx.labelKeyboard(), vk->keys(), "\u66f4\u591a");
    placeOnlyKey(*vk, backKey);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == markCount);
    ++cases;
}

// 6. The toggle flag stays set while the keyboard is in Text mode and is
// applied again when Mark returns, matching the pre-connection behaviour:
// toggle on in Mark, switch to Text (Text keys, flag kept), switch back to
// Mark (the additional-mark page comes back).
void checkToggleHeldDuringText(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    PinyinKeyboard keyboard;
    keyboard.switchMode();
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    keyboard.switchMode(); // back to Text
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
    FCITX_ASSERT(keyboard.isAdditionalMarkOn()); // kept, as before
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    keyboard.switchMode(); // Mark again
    FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    ++cases;
}

// 7. The preedit-dependent labels of PinyinSpaceKey and PinyinEnterKey,
// driven through the real Core input panel by the test engine: without a
// preedit they show the plain action, with a preedit the commit action.
void checkPreeditLabels(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.pinyin(*vk);
    auto *spaceKey = findLabel(vk.get(), vk->keys(), "\u7a7a\u683c"); // space
    auto *enterKey = findLabel(vk.get(), vk->keys(), "\u6362\u884c"); // newline
    FCITX_ASSERT(dynamic_cast<PinyinSpaceKey *>(spaceKey));
    FCITX_ASSERT(dynamic_cast<PinyinEnterKey *>(enterKey));
    FCITX_ASSERT(!vk->isPreediting());

    // A real key press while the engine writes a preedit: the panel update
    // goes through InputContext, so isPreediting() and both labels follow.
    auto *normalKey = findLabel(fx.labelKeyboard(), vk->keys(), "q");
    placeOnlyKey(*vk, normalKey);
    fx.engine()->preeditText = "\u4f60"; // ni
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(vk->isPreediting());
    FCITX_ASSERT(!strcmp(spaceKey->label(vk.get()), "\u9009\u5b9a")); // select
    FCITX_ASSERT(!strcmp(enterKey->label(vk.get()), "\u786e\u8ba4")); // confirm

    // Clearing the preedit restores the plain labels.
    fx.engine()->preeditText.clear();
    fx.engine()->clearPreedit = true;
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(!vk->isPreediting());
    FCITX_ASSERT(!strcmp(spaceKey->label(vk.get()), "\u7a7a\u683c"));
    FCITX_ASSERT(!strcmp(enterKey->label(vk.get()), "\u6362\u884c"));
    fx.engine()->clearPreedit = false;
    ++cases;
}

// 8. The known data difference: the JSON Mark layer wires a generic
// EnterKey where the built-in array wires PinyinEnterKey. The label
// differs (EnterKey shows "Enter" always, PinyinEnterKey shows the
// preedit-dependent Chinese labels), but PinyinEnterKey only overrides
// label(): through the real click path both dispatch the same Return key
// event, so the dispatch is identical.
void checkGenericVersusPinyinEnter(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    auto *keyboard = fx.pinyin(*vk);

    // Text layer: the PinyinEnterKey label is the preedit-dependent one.
    auto *pinyinEnter =
        findLabel(vk.get(), vk->keys(), "\u6362\u884c"); // newline
    FCITX_ASSERT(dynamic_cast<PinyinEnterKey *>(pinyinEnter));
    placeOnlyKey(*vk, pinyinEnter);
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key returnKey("Return");
    const std::vector<KeyEventRecord> enterEvents{
        {false, 36, returnKey.sym()}, {true, 36, returnKey.sym()}};
    const std::vector<KeySym> enterSyms{returnKey.sym(), returnKey.sym()};
    FCITX_ASSERT(fx.keyEvents() == enterEvents);
    FCITX_ASSERT(fx.engine()->receivedCodes ==
                 std::vector<uint32_t>{36, 36});
    FCITX_ASSERT(fx.engine()->receivedSyms == enterSyms);
    FCITX_ASSERT(fx.engine()->acceptedSyms.empty());

    // Mark layer: the generic EnterKey shows "Enter" and dispatches the
    // same two events.
    keyboard->switchMode();
    auto *genericEnter = findLabel(vk.get(), vk->keys(), "Enter");
    FCITX_ASSERT(dynamic_cast<EnterKey *>(genericEnter));
    FCITX_ASSERT(!dynamic_cast<PinyinEnterKey *>(genericEnter));
    placeOnlyKey(*vk, genericEnter);
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(fx.keyEvents() == enterEvents);
    FCITX_ASSERT(fx.engine()->receivedCodes ==
                 std::vector<uint32_t>{36, 36});
    FCITX_ASSERT(fx.engine()->receivedSyms == enterSyms);
    FCITX_ASSERT(fx.engine()->acceptedSyms.empty());
    ++cases;
}

// 9. Representative dispatch on the real data with the engine's received
// and accepted counts: the Text-layer NormalKey "q" dispatches its declared
// code 24 with the "q" keysym (unprocessed: nothing commits; consumed: the
// engine accepted both events and nothing commits), the NumberKey "1"
// commits its label once on press, and the Text-layer MarkKey with a real
// keyName dispatches the comma keysym while committing its label once.
void checkDispatchRepresentative(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.pinyin(*vk);

    auto *normalKey = findLabel(fx.labelKeyboard(), vk->keys(), "q");
    placeOnlyKey(*vk, normalKey);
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

    // NumberKey "1": the zh_CN items declare no code, so the event carries
    // the "1" keysym with code 0; the press commits "1" exactly once.
    auto *numberKey = findLabel(fx.labelKeyboard(), vk->keys(), "1");
    placeOnlyKey(*vk, numberKey);
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key one("1");
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{one.sym(), one.sym()}));
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"1"}));

    // Text-layer MarkKey "，" with the declared keyName "comma": both
    // events reach the IM and the press commits the label once.
    auto *markKey = findLabel(fx.labelKeyboard(), vk->keys(),
                              "\uff0c"); // fullwidth comma
    FCITX_ASSERT(dynamic_cast<MarkKey *>(markKey));
    placeOnlyKey(*vk, markKey);
    fx.clearKeyEvents();
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key comma("comma");
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{comma.sym(), comma.sym()}));
    FCITX_ASSERT((fx.context->commits ==
                  std::vector<std::string>{"\uff0c"}));
    ++cases;
}

// 10. Invalid syntax and invalid metadata both fall back to the built-in
// arrays; the mode and toggle state stay as requested.
void checkInvalidData(Fixture &fx) {
    const char *invalid[] = {"not JSON", badMetadataLayout};
    for (const char *text : invalid) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.toggleMark();
        FCITX_ASSERT(keyboard.isAdditionalMarkOn());
        expectBuiltinAdditional(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 11. Classes and arguments Pinyin must not adopt: another language's
// specific key, the generic ModeSwitchKey (it wires only ru/us/ko),
// CustomModeSwitchKey, an unknown class, a case variant, a negative code
// and a negative width. The Text layer falls back to the built-in array
// while the untouched Mark layer still comes from JSON.
void checkDisallowedKeyClasses(Fixture &fx) {
    const char *bad[] = {chewingKeyLayout, genericModeSwitchLayout,
                         customSwitchKeyLayout, unknownClassLayout,
                         lowercaseClassLayout, negativeCodeLayout,
                         negativeWidthLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p9"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pC"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pX"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
        FCITX_ASSERT(keyboard.keys().size() == 2);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 12. Text and AdditionalMark load from JSON but Mark is broken (an
// unknown class, or a layer offset pointing at an empty row): Mark falls
// back to its own built-in array while mode() stays Mark, and the next
// valid layer resumes JSON.
void checkMarkOnlyFallbackThenRecovery(Fixture &fx) {
    const char *markBroken[] = {unknownMarkClassLayout, missingMarkLayout};
    for (const char *text : markBroken) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text); // only layer 1 is broken
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.toggleMark();
        FCITX_ASSERT(keyboard.isAdditionalMarkOn());
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
        keyboard.toggleMark();
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    }
    ++cases;
}

// 13. An invalid user file must not fall through to a valid lower-priority
// file with the same name, and an adopted keyboard keeps its parsed
// snapshot: rewriting the file under it does not change the arrays of an
// existing object.
void checkInvalidUserBeatsLowerAndSnapshot(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.systemLayout(), validLayout);
    fx.write(fx.userLayout(), "not JSON");
    {
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    }
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        fx.write(fx.userLayout(), variantLayout);
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.toggleMark();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "v1") &&
                     !hasLabel(fx.labelKeyboard(), keyboard.keys(), "v,") &&
                     !hasLabel(fx.labelKeyboard(), keyboard.keys(), "va"));
    }
    ++cases;
}

// 14. Ownership and destruction order: each layer switch replaces the whole
// key vector and destroys the previous keys before the JSON snapshot they
// may borrow strings from, and destroying the keyboard after several layer
// switches must not touch a destroyed key. The self-destroying callback (a
// PinyinModeSwitchKey release deleting itself) is covered by case 4's
// !pushingKey() check. Run under ASan/UBSan this exercises the order.
void checkOwnershipDestructionOrder(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        keyboard.switchMode(); // old Text keys destroyed before the old owner
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.toggleMark();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
        keyboard.toggleMark();
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    } // ~PinyinKeyboard clears keys_ before destroying loader_
    ++cases;
}

// 15. The initial IM selection correction of 0647956: the IM named
// "pinyin" selects the Pinyin keyboard through the real selection path,
// with its own label and language code.
void checkPinyinImSelection(Fixture &fx) {
    auto vk = fx.keyboard();
    auto *keyboard = fx.pinyin(*vk);
    FCITX_ASSERT(!strcmp(keyboard->label(), "CN"));
    LanguageSwitchKey languageKey;
    FCITX_ASSERT(!strcmp(languageKey.label(vk.get()), "CN"));
    FCITX_ASSERT(keyboard->languageCode() == "zh_CN");
    FCITX_ASSERT(vk->languageCode() == "zh_CN");
    ++cases;
}

// The fetch and layer work of the real data file must complete quickly; a
// blocking read is bounded by alarm(5) and abnormal termination is a
// failure, never a success.
void checkRealDataBounded(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_CN.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        PinyinKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Text);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == PinyinKeyboardMode::Mark);
        keyboard.toggleMark();
        FCITX_ASSERT(keyboard.isAdditionalMarkOn());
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
    checkFixtureLayerMapping(fx);
    checkRealDataAdoption(fx);
    checkRealModeSwitchClick(fx);
    checkRealMarkToggleClick(fx);
    checkToggleHeldDuringText(fx);
    checkPreeditLabels(fx);
    checkGenericVersusPinyinEnter(fx);
    checkDispatchRepresentative(fx);
    checkInvalidData(fx);
    checkDisallowedKeyClasses(fx);
    checkMarkOnlyFallbackThenRecovery(fx);
    checkInvalidUserBeatsLowerAndSnapshot(fx);
    checkOwnershipDestructionOrder(fx);
    checkPinyinImSelection(fx);
    checkRealDataBounded(fx);
    std::cout << "testkeyboardpinyin: " << cases << " cases passed"
              << std::endl;
    return 0;
}
