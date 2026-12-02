/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The RU language keyboard connected to the standard layout JSON (path A).
 * Headless: a temporary user PkgData directory, the real selection path
 * through syncState(), direct updateKeys()/switchMode() calls and real key
 * dispatch through VirtualKeyboard::click. No window, no installed prefix and
 * no user configuration outside the test environment are used.
 *
 * The built-in RU arrays and the bundled ru.json start with the same labels
 * ("й" and "["), so JSON adoption is identified by the general ModeSwitchKey
 * (the built-in arrays wire RussianModeSwitchKey instead, which is a
 * SwitchKey but not a ModeSwitchKey) and by the layer key counts. Exhaustive
 * fetch and parse coverage lives in testkeyboardfetch.cpp and
 * testkeyboardus.cpp; this file covers the RU-specific connection: mode to
 * layer mapping, the RU allowed-class set, per-layer fallback, the keycode-
 * first MarkKey contract and the built-in arrays staying available with the
 * custom layout enabled.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardrussian.h"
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

// A minimal two-layer RU layout with distinctive labels, so a JSON-generated
// array can never be confused with the built-in Text/Mark arrays. layerOffset
// [1,2]: row 1 is layer 0 (Text), row 2 is layer 1 (Mark). The Mark layer
// uses the safe keycode-first MarkKey form (empty keyName + non-zero code),
// the same form the bundled ru.json relies on.
const char *validLayout = R"JSON([
 {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
  {"class":"NormalKey","code":25,"upperLabel":"R2","keyName":"w","upperName":"W"},"r2",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"","code":61,"withShift":true},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Same structure, different labels: used to prove that an adopted keyboard
// keeps its parsed snapshot and never re-reads the file.
const char *variantLayout = R"JSON([
 {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1001,"upperLabel":"K1","keyName":"q","upperName":"Q"},"k1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Metadata defect: Keyboard is not an object.
const char *badMetadataLayout = R"JSON([
  {"Keyboard":"RU"},
  [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Classes the general loader can build but RU must not wire: they need
// another I18nKeyboard subtype, or CustomKeyboard's own state. The defect
// sits in the Text layer, so Text must fall back while the valid Mark layer
// still comes from JSON.
const char *pinyinKeyLayout = R"JSON([
  {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"PinyinSpaceKey"},"r ",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *customSwitchKeyLayout = R"JSON([
  {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"CustomModeSwitchKey"},"rC",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Unknown class and a case variant: neither is adopted as a partial success.
const char *unknownClassLayout = R"JSON([
  {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"NoSuchKeyClass"},"rX",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *lowercaseClassLayout = R"JSON([
  {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"normalkey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"MarkKey","keyName":"comma"},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Mark-layer defects: an unknown class, and a layerOffset pointing past the
// last row. The valid Text layer stays JSON while Mark falls back.
const char *unknownMarkClassLayout = R"JSON([
  {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"ModeSwitchKey"},"A#"],
  [{"class":"NoSuchKeyClass"},"r,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *missingMarkLayout = R"JSON([
  {"Keyboard":{"label":"RU","languageCode":"ru","numberOfLayers":2,"layerOffset":[1,2]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
   "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
  [{"class":"NormalKey","code":1000,"upperLabel":"R1","keyName":"q","upperName":"Q"},"r1",
   {"class":"ModeSwitchKey"},"A#"],
  []
])JSON";

// Consumes key events with a declared code, so MarkKey::click() sees
// hasProcessedInIME and must not commit.
class TestEngine : public InputMethodEngine {
public:
    std::set<uint32_t> consumedCodes;
    void keyEvent(const InputMethodEntry &, KeyEvent &keyEvent) override {
        if (consumedCodes.count(keyEvent.rawKey().code())) {
            keyEvent.filterAndAccept();
        }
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
    const char *frontend() const override { return "keyboard-ru-test"; }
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
    Fixture() : factory(), registry{{"ru-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/ru-test.conf",
              "[Addon]\nName=RU test\nType=StaticLibrary\nLibrary=ru-test\n"
              "Category=InputMethod\nOnDemand=True\n");
        write(environment.data() + "/inputmethod/keyboard-ru.conf",
              "[InputMethod]\nName=keyboard-ru\nLangCode=ru\nAddon=ru-test\n");
        char program[] = "testkeyboardru";
        char disable[] = "--disable=all";
        char enable[] = "--enable=ru-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Main");
        InputMethodGroup group("Main");
        group.setDefaultLayout("ru");
        group.inputMethodList().emplace_back("keyboard-ru");
        group.setDefaultInputMethod("keyboard-ru");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Main");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("keyboard-ru");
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
                                  "virtualkeyboardui-ru.json";
    }
    // A lower-priority system location with the same file name.
    std::string systemLayout() const {
        return environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "virtualkeyboardui-ru.json";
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
    RussianKeyboard *ru(VirtualKeyboard &vk) {
        FCITX_ASSERT(vk.i18nKeyboard()->type() == KeyboardType::Russian);
        return vk.i18nKeyboard<RussianKeyboard>();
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
    FCITX_ASSERT(in.is_open());
    std::ostringstream out;
    out << in.rdbuf();
    FCITX_ASSERT(!in.bad());
    return out.str();
}

// Fixture oracle for the real data file: the loader generates exactly one
// key per string element plus one per DummyKey property object.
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
// RussianModeSwitchKey, a SwitchKey subclass that is not a ModeSwitchKey.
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

// The built-in fallback arrays are identified by their first key ("й" for
// Text, "[" for Mark) and by the absence of a JSON-generated ModeSwitchKey.
// JSON fixtures never use these labels; the real ru.json does, so there the
// marker is checked separately together with the layer counts.
void expectBuiltinText(VirtualKeyboard *vk, RussianKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "й"));
    FCITX_ASSERT(!hasModeSwitchKey(keyboard.keys()));
}
void expectBuiltinMark(VirtualKeyboard *vk, RussianKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "["));
    FCITX_ASSERT(!hasModeSwitchKey(keyboard.keys()));
}

// 1. No layout file anywhere: the built-in arrays and their switching are
// kept, exactly as in the ENABLE_CUSTOM_LAYOUT=OFF build.
void checkBuiltinFallback(Fixture &fx) {
    fx.clearLayouts();
    RussianKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    ++cases;
}

// 2. A valid JSON file generates both layers: Text/Mark map to layer 0/1,
// the safe keycode-first MarkKey form is accepted, and the general
// ModeSwitchKey is wired into both arrays.
void checkFixtureAdoption(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    RussianKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
    FCITX_ASSERT(keyboard.keys().size() == 3);
    auto *first = dynamic_cast<NormalKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(first && !strcmp(first->label(fx.labelKeyboard()), "r1"));
    FCITX_ASSERT(first->width() == 70.0);
    FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Mark);
    FCITX_ASSERT(keyboard.keys().size() == 2);
    auto *mark = dynamic_cast<MarkKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(mark && !strcmp(mark->label(fx.labelKeyboard()), "r,"));
    FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
    ++cases;
}

// 3. The real adopted data file through the full selection path: both layer
// counts match the file, the JSON ModeSwitchKey proves adoption (the
// built-in arrays would carry RussianModeSwitchKey), й keeps its code and
// upperLabel, the NumberKey code reaches a real key event, and the real
// ModeSwitchKey click path switches only on release.
void checkRealDataSelectionPath(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ru.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);
    FCITX_ASSERT(textCount > 0 && markCount > 0);

    auto vk = fx.keyboard();
    auto *keyboard = fx.ru(*vk);
    FCITX_ASSERT(keyboard->mode() == RussianKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    FCITX_ASSERT(hasModeSwitchKey(vk->keys())); // JSON, not built-in
    auto *first = dynamic_cast<NormalKey *>(vk->keys()[0].get());
    FCITX_ASSERT(first && !strcmp(first->label(fx.labelKeyboard()), "й"));
    // upperLabel reaches the label only with the keyboard's shift state on.
    fx.labelKeyboard()->toggleShift();
    FCITX_ASSERT(!strcmp(vk->keys()[0]->label(fx.labelKeyboard()), "Й"));
    fx.labelKeyboard()->toggleShift();

    // NumberKey "4" with the declared code 13: press dispatches the event
    // and commits once, release dispatches again without a second commit.
    auto *numberKey = findLabel(fx.labelKeyboard(), vk->keys(), "4");
    numberKey->setRegion(0, 0);
    fx.clearKeyEvents();
    fx.clearCommits();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key four("4");
    FCITX_ASSERT((fx.keyEvents() == std::vector<KeyEventRecord>{
                     {false, 13, four.sym()}, {true, 13, four.sym()}}));
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"4"}));
    ++cases;
}

// 4. The real ModeSwitchKey click path: press alone must not switch, the
// release must switch layers (and the clicked key is deleted by the switch
// it triggers), and the Mark layer's own ModeSwitchKey switches back.
void checkRealModeSwitchClick(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ru.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);

    auto vk = fx.keyboard();
    auto *keyboard = fx.ru(*vk);
    FCITX_ASSERT(vk->keys().size() == textCount);

    auto *switchKey = vk->keys()[switchKeyIndex(vk->keys())].get();
    switchKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(keyboard->mode() == RussianKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    // Release: the clicked key is deleted by the switch it triggers.
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->mode() == RussianKeyboardMode::Mark);
    FCITX_ASSERT(vk->keys().size() == markCount);
    auto *backKey = vk->keys()[switchKeyIndex(vk->keys())].get();
    backKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(keyboard->mode() == RussianKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    ++cases;
}

// 5. The four keycode-first MarkKeys of the real Text layer keep their
// declared codes and withShift flags through a real MarkKey::click: an empty
// keyName converts to the "None" keysym plus the declared code, and
// withShift wraps the key event in the SHIFT_Shift_R modifier events that
// sendShiftModifierToIM() dispatches. Each unprocessed press commits its
// label once; the release never commits again.
void checkRealMarkKeyCodeFirstClicks(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ru.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.ru(*vk);
    // The four keys are the MarkKeys with labels , . ! ? in the Text layer.
    struct Expected {
        const char *label;
        uint32_t code;
        bool withShift;
    };
    const Expected expected[] = {
        {",", 61, true}, {".", 61, false}, {"!", 10, true}, {"?", 16, true}};
    const Key none("None");
    const Key shift("SHIFT_Shift_R");
    for (const auto &exp : expected) {
        // Only one key may sit under the click point: park every key first,
        // then place just this one, so findClickedKey() cannot hit the
        // previous iteration's key.
        for (auto &k : vk->keys()) k->setRegion(-1000, -1000);
        auto *key = findLabel(fx.labelKeyboard(), vk->keys(), exp.label);
        FCITX_ASSERT(dynamic_cast<MarkKey *>(key));
        key->setRegion(0, 0);
        fx.clearKeyEvents();
        fx.clearCommits();
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
        std::vector<KeyEventRecord> press;
        if (exp.withShift) {
            press.push_back({false, 62, shift.sym()});
        }
        press.push_back({false, exp.code, none.sym()});
        if (exp.withShift) {
            press.push_back({true, 62, shift.sym()});
        }
        FCITX_ASSERT(fx.keyEvents() == press);
        FCITX_ASSERT((fx.context->commits ==
                      std::vector<std::string>{exp.label}));
        // Release: the same event shape, never a second commit.
        fx.clearKeyEvents();
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
        std::vector<KeyEventRecord> release;
        if (exp.withShift) {
            release.push_back({false, 62, shift.sym()});
        }
        release.push_back({true, exp.code, none.sym()});
        if (exp.withShift) {
            release.push_back({true, 62, shift.sym()});
        }
        FCITX_ASSERT(fx.keyEvents() == release);
        FCITX_ASSERT((fx.context->commits ==
                      std::vector<std::string>{exp.label}));
    }
    ++cases;
}

// 6. MarkKey::click() semantics:
// a) a label-only MarkKey (the built-in Mark array) commits its label once
//    on press and never dispatches a key event; the release does nothing;
// b) an unprocessed keycode-first MarkKey dispatches its event and commits
//    once on press;
// c) when the IM consumes the key, no commit happens at all.
void checkMarkKeyClickSemantics(Fixture &fx) {
    // a) Built-in label-only MarkKey through the selection path.
    fx.clearLayouts();
    {
        auto vk = fx.keyboard();
        auto *keyboard = fx.ru(*vk);
        keyboard->switchMode(); // built-in Mark array
        expectBuiltinMark(fx.labelKeyboard(), *keyboard);
        auto *key = findLabel(fx.labelKeyboard(), vk->keys(), "[");
        key->setRegion(0, 0);
        fx.clearKeyEvents();
        fx.clearCommits();
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
        FCITX_ASSERT(fx.keyEvents().empty()); // no key event for label-only
        FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"["}));
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
        FCITX_ASSERT(fx.keyEvents().empty());
        FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"["}));
    }
    // b) and c) The fixture Mark layer: keycode 61 with withShift.
    fx.write(fx.userLayout(), validLayout);
    {
        auto vk = fx.keyboard();
        auto *keyboard = fx.ru(*vk);
        keyboard->switchMode();
        auto *key = findLabel(fx.labelKeyboard(), vk->keys(), "r,");
        FCITX_ASSERT(dynamic_cast<MarkKey *>(key));
        key->setRegion(0, 0);
        const Key none("None");
        const Key shift("SHIFT_Shift_R");
        const std::vector<KeyEventRecord> press{
            {false, 62, shift.sym()}, {false, 61, none.sym()},
            {true, 62, shift.sym()}};

        // b) Not consumed: press commits the label once.
        fx.clearKeyEvents();
        fx.clearCommits();
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
        FCITX_ASSERT(fx.keyEvents() == press);
        FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"r,"}));

        // c) Consumed by the IM: no commit. The accepted key event is
        // filtered before the InputMethod-phase watcher can record it, so
        // only the surrounding SHIFT_Shift_R modifier events (which the IM
        // does not consume) are observed: that shape plus zero commits is
        // exactly the processed-in-IME branch of MarkKey::click().
        fx.engine()->consumedCodes.insert(61);
        fx.clearKeyEvents();
        fx.clearCommits();
        FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
        const std::vector<KeyEventRecord> consumed{
            {false, 62, shift.sym()}, {true, 62, shift.sym()}};
        FCITX_ASSERT(fx.keyEvents() == consumed);
        FCITX_ASSERT(fx.context->commits.empty());
        fx.engine()->consumedCodes.clear();
    }
    ++cases;
}

// 7. NormalKey dispatch through the real click path: the declared code and
// keysym reach the key events; with the keyboard's shift state on the label
// switches to upperLabel and the converted shift-only key commits its
// character once on press, wrapped in the SHIFT_Shift_R modifier events.
void checkNormalKeyDispatchShift(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    auto vk = fx.keyboard();
    auto *keyboard = fx.ru(*vk);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard->keys(), "r1"));
    auto *key = vk->keys()[0].get();
    key->setRegion(0, 0);

    // Shift off: press and release dispatch the declared key, no commit
    // (the key is forwarded, not a shift-only printable key).
    fx.clearKeyEvents();
    fx.clearCommits();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key q("q");
    FCITX_ASSERT((fx.keyEvents() == std::vector<KeyEventRecord>{
                     {false, 1000, q.sym()}, {true, 1000, q.sym()}}));
    FCITX_ASSERT(fx.context->commits.empty());

    // Shift on: upperLabel is displayed and the converted key commits "Q"
    // on press only.
    vk->toggleShift();
    FCITX_ASSERT(!strcmp(key->label(vk.get()), "R1"));
    fx.clearKeyEvents();
    fx.clearCommits();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    const Key shift("SHIFT_Shift_R");
    const Key Q("SHIFT_Q");
    FCITX_ASSERT((fx.keyEvents() == std::vector<KeyEventRecord>{
                     {false, 62, shift.sym()}, {false, 1000, Q.sym()},
                     {true, 62, shift.sym()}}));
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"Q"}));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"Q"}));
    vk->toggleShift();
    ++cases;
}

// 8. Invalid syntax and invalid metadata both fall back to the built-in
// arrays; the mode stays as requested.
void checkInvalidData(Fixture &fx) {
    const char *invalid[] = {"not JSON", badMetadataLayout};
    for (const char *text : invalid) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 9. Classes RU must not adopt: language-specific keys, CustomModeSwitchKey,
// an unknown class and a case variant. The Text layer falls back to the
// built-in array while the untouched Mark layer still comes from JSON.
void checkDisallowedKeyClasses(Fixture &fx) {
    const char *bad[] = {pinyinKeyLayout, customSwitchKeyLayout,
                         unknownClassLayout, lowercaseClassLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "r "));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "rC"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "rX"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Mark);
        FCITX_ASSERT(keyboard.keys().size() == 2);
        FCITX_ASSERT(dynamic_cast<MarkKey *>(keyboard.keys()[0].get()) &&
                     !strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "r,"));
        FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 10. Text loads from JSON but Mark is broken (an unknown class or a layer
// offset past the last row): Mark falls back to its own built-in array while
// mode() stays Mark, and switching back still works.
void checkTextOkMarkFallback(Fixture &fx) {
    const char *markBroken[] = {unknownMarkClassLayout, missingMarkLayout};
    for (const char *text : markBroken) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text); // only layer 1 is broken
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
    }
    ++cases;
}

// 11. An invalid user file must not fall through to a valid lower-priority
// file with the same name, and an adopted keyboard keeps its parsed
// snapshot: rewriting the file under it does not change the arrays of an
// existing object.
void checkInvalidUserBeatsLowerAndSnapshot(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.systemLayout(), validLayout);
    fx.write(fx.userLayout(), "not JSON");
    {
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
    }
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
        fx.write(fx.userLayout(), variantLayout);
        keyboard.switchMode();
        FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "r,"));
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1") &&
                     !hasLabel(fx.labelKeyboard(), keyboard.keys(), "k,"));
    }
    ++cases;
}

// 12. Ownership and destruction order: each layer switch replaces the whole
// key vector and destroys the previous keys before the JSON snapshot they
// may borrow strings from, and destroying the keyboard after several layer
// switches must not touch a destroyed key. The self-destroying callback
// (a ModeSwitchKey release deleting itself) is covered by case 4's
// !pushingKey() check. Run under ASan/UBSan this exercises the order.
void checkOwnershipDestructionOrder(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
        keyboard.switchMode(); // old Text keys destroyed before the old owner
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r,"));
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "r1"));
    } // ~RussianKeyboard clears keys_ before destroying loader_
    ++cases;
}

// The fetch and layer work of the real data file must complete quickly; a
// blocking read is bounded by alarm(5) and abnormal termination is a
// failure, never a success.
void checkRealDataBounded(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-ru.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        RussianKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Text);
        FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == RussianKeyboardMode::Mark);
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
    checkRealDataSelectionPath(fx);
    checkRealModeSwitchClick(fx);
    checkRealMarkKeyCodeFirstClicks(fx);
    checkMarkKeyClickSemantics(fx);
    checkNormalKeyDispatchShift(fx);
    checkInvalidData(fx);
    checkDisallowedKeyClasses(fx);
    checkTextOkMarkFallback(fx);
    checkInvalidUserBeatsLowerAndSnapshot(fx);
    checkOwnershipDestructionOrder(fx);
    checkRealDataBounded(fx);
    std::cout << "RU keyboard connection: " << cases << " cases passed\n";
    return 0;
}
