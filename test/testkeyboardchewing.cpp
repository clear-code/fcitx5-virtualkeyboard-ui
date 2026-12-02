/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The Chewing language keyboard connected to the standard zh_TW layout JSON
 * (path A). Headless: a temporary user PkgData directory, the real selection
 * path through syncState() (the Chewing keyboard is wired to the IM named
 * "chewing", see imeNames in virtualkeyboardi18n.h), direct updateKeys()/
 * switchMode()/toggleMark() calls and real key dispatch through
 * VirtualKeyboard::click. No window, no installed prefix and no user
 * configuration outside the test environment are used.
 *
 * The built-in arrays and the bundled zh_TW.json carry the same key counts
 * (69/57/57) and the same labels, so JSON adoption is identified by the
 * known data difference: the zh_TW Text layer wires the 9th and 10th
 * Bopomofo keys ("ㄞ" and "ㄢ") as plain NormalKeys (keyName "9"/"0"),
 * while the built-in array wires ChewingNumberKeys there. The JSON Mark and
 * AdditionalMark layers are behaviorally identical to the built-in arrays,
 * so the three-layer state mapping is proven separately with a fixture whose
 * layers have distinct labels. Exhaustive fetch and parse coverage lives in
 * testkeyboardfetch.cpp and testkeyboardus.cpp; this file covers the
 * Chewing-specific connection: mode and toggle to layer mapping, the Chewing
 * allowed-class set, per-layer fallback and recovery, the candidate-mode
 * label of ChewingNumberKey, the candidate-dependent dispatch of
 * ChewingNumPadKey and ChewingEnterKey, the preedit-dependent labels of
 * ChewingEnterKey/ChewingSpaceKey, the updateInputPanel() request of
 * ChewingModeSwitchKey observed as a real InputContextUpdateUIEvent, and
 * the NormalKey versus ChewingNumberKey comparison for the zh_TW 9/0 keys
 * (label, keysym, code, Engine received/consumed, commit and forward). The
 * constructor preconditions of the specific keys are covered by
 * testkeyboardlanguagekeys.cpp.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardchewing.h"
#include "virtualkeyboardlayout.h"
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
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

// A three-layer Chewing layout with distinct labels per layer, so a
// JSON-generated array can never be confused with the built-in Text/Mark/
// AdditionalMark arrays and the state-to-layer mapping is directly visible.
// layerOffset [1,2,3]: rows 1, 2 and 3 are layers 0, 1 and 2.
const char *validLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

// Same structure, different labels: used to prove that an adopted keyboard
// keeps its parsed snapshot and never re-reads the file.
const char *variantLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"v1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"v,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"va",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

// Metadata defect: Keyboard is not an object.
const char *badMetadataLayout = R"JSON([
  {"Keyboard":"TW"},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

// Text-layer defects. Each one must fall back to the built-in Text array
// while the untouched Mark layer still comes from JSON:
// - PinyinModeSwitchKey: another language's specific key
// - generic ModeSwitchKey: its switchState()/currentIndex() wire only ru/us/ko
// - CustomModeSwitchKey: requires CustomKeyboard's own state
// - unknown class and a case variant
// - ChewingNumberKey with an empty keyName, a missing keyName and a
//   negative code: the constructor preconditions checked by
//   testkeyboardlanguagekeys.cpp must stay enforced
const char *pinyinKeyLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"PinyinModeSwitchKey"},"pY",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *genericModeSwitchLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ModeSwitchKey"},"pM"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *customSwitchKeyLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"CustomModeSwitchKey"},"pC"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *unknownClassLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"NoSuchKeyClass"},"pX",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *lowercaseClassLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"chewingnumberkey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *emptyKeynameLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":""},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *missingKeynameLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *negativeCodeLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":-1,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

// Mark-layer defects only: an unknown class, and a layerOffset pointing at
// an empty row. The valid Text and AdditionalMark layers stay JSON while
// Mark falls back to its own built-in array, and the next valid layer
// resumes JSON.
const char *unknownMarkClassLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"NoSuchKeyClass"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

const char *missingMarkLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

// Records what reaches the IM, what the IM accepts, and what is forwarded
// to the application, so consumed and unconsumed dispatch can be compared
// by counts, not by watcher absence. It also drives the preedit state and
// the candidate-selection state through the real Core input panel:
// InputPanel::setPreedit / InputPanel::setCandidateList plus
// InputContext::updateUserInterface, which is exactly what
// VirtualKeyboard::isPreediting() and isSelectingCandidates() read.
class TestEngine : public InputMethodEngine {
public:
    std::vector<uint32_t> receivedCodes;
    std::vector<KeySym> receivedSyms;
    std::vector<KeySym> acceptedSyms;
    std::set<uint32_t> consumeCodes;
    std::set<KeySym> consumeSyms;
    std::string preeditText;
    bool clearPreedit = false;
    bool withCandidates = false;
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
        } else if (clearPreedit) {
            inputContext->inputPanel().setPreedit(Text());
        }
        if (withCandidates) {
            auto list = std::make_unique<DisplayOnlyCandidateList>();
            list->setContent(std::vector<std::string>{"\u4e2d", "\u6587"});
            inputContext->inputPanel().setCandidateList(std::move(list));
        } else {
            // Without this the previous list would linger and
            // isSelectingCandidates() could never become false again.
            inputContext->inputPanel().setCandidateList(nullptr);
        }
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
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
    const char *frontend() const override { return "keyboard-chewing-test"; }
    void commitStringImpl(const std::string &text) override {
        commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        const auto key = event.rawKey();
        forwards.push_back({key.sym(), key.code()});
    }
    void updatePreeditImpl() override {}
    std::vector<std::string> commits;
    std::vector<std::pair<KeySym, uint32_t>> forwards;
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
    Fixture() : factory(), registry{{"chewing-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/chewing-test.conf",
              "[Addon]\nName=Chewing test\nType=StaticLibrary\n"
              "Library=chewing-test\nCategory=InputMethod\nOnDemand=True\n");
        // The Chewing keyboard is wired to the IM named "chewing" (an add-on
        // IM, not a simple keyboard-*): see imeNames in virtualkeyboardi18n.h.
        // 0647956 corrected this initial selection; the fixture below is the
        // regression check that the "chewing" name still selects it.
        write(environment.data() + "/inputmethod/chewing.conf",
              "[InputMethod]\nName=chewing\nLangCode=zh_TW\nAddon=chewing-test\n");
        char program[] = "testkeyboardchewing";
        char disable[] = "--disable=all";
        char enable[] = "--enable=chewing-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Main");
        InputMethodGroup group("Main");
        group.setDefaultLayout("zh_TW");
        group.inputMethodList().emplace_back("chewing");
        group.setDefaultInputMethod("chewing");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Main");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("chewing");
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
        // updateInputPanel() requests are observed as the real Core event
        // that InputContext::updateUserInterface() emits. The count is a
        // request observation, not a rendered-display confirmation.
        uiWatcher_ = instance->watchEvent(
            EventType::InputContextUpdateUI, EventWatcherPhase::Default,
            [this](Event &event) {
                auto &updateEvent = static_cast<InputContextUpdateUIEvent &>(event);
                uiUpdates_.push_back(updateEvent.component());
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
                                  "virtualkeyboardui-zh_TW.json";
    }
    // A lower-priority system location with the same file name.
    std::string systemLayout() const {
        return environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "virtualkeyboardui-zh_TW.json";
    }
    void clearLayouts() {
        std::error_code ignored;
        stdfs::remove(userLayout(), ignored);
        stdfs::remove(systemLayout(), ignored);
    }
    std::unique_ptr<VirtualKeyboard> keyboard() {
        // All tests share this one TestContext, so the input panel must be
        // cleared here: a previous test's preedit or candidate list would
        // otherwise leak into isPreediting()/isSelectingCandidates().
        context->inputPanel().reset();
        auto result = std::make_unique<VirtualKeyboard>(instance.get(),
                                                        pango.get());
        result->setInputContext(context.get());
        return result;
    }
    ChewingKeyboard *chewing(VirtualKeyboard &vk) {
        FCITX_ASSERT(vk.i18nKeyboard()->type() == KeyboardType::Chewing);
        return vk.i18nKeyboard<ChewingKeyboard>();
    }
    VirtualKeyboard *labelKeyboard() { return labelVk_.get(); }
    TestEngine *engine() { return factory.engine(); }
    void clearKeyEvents() { keyEvents_.clear(); }
    void clearUIUpdates() { uiUpdates_.clear(); }
    void clearCommits() {
        context->commits.clear();
        context->forwards.clear();
    }
    const std::vector<KeyEventRecord> &keyEvents() const { return keyEvents_; }
    const std::vector<UserInterfaceComponent> &uiUpdates() const {
        return uiUpdates_;
    }

    KeyboardTestEnvironment environment; // Outlives Core and its path cache.
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;
    std::unique_ptr<VirtualKeyboard> labelVk_;

private:
    std::unique_ptr<HandlerTableEntry<EventHandler>> keyWatcher_;
    std::unique_ptr<HandlerTableEntry<EventHandler>> uiWatcher_;
    std::vector<KeyEventRecord> keyEvents_;
    std::vector<UserInterfaceComponent> uiUpdates_;
};

std::string readSourceFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    FCITX_ASSERT(in.is_open() && !in.bad());
    return out.str();
}

// Fixture oracle for the real data file: the loader generates exactly one
// key per string element plus one per DummyKey property object. zh_TW.json
// groups its rows through layerOffset [1, 6, 10].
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

template <typename T>
VirtualKey *findByType(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    for (const auto &key : keys) {
        if (dynamic_cast<T *>(key.get())) return key.get();
    }
    FCITX_ASSERT(false);
    return nullptr;
}

template <typename T>
size_t countType(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    return std::count_if(keys.begin(), keys.end(), [](const auto &key) {
        return dynamic_cast<T *>(key.get()) != nullptr;
    });
}

// The built-in fallback arrays are identified by their first key ("\u3105"
// for Text, the left double quotation mark for Mark, "[" for
// AdditionalMark) and, for Text, by the ChewingNumberKey type of the
// "\u311e" key (the JSON Text layer wires it as a plain NormalKey).
void expectBuiltinText(VirtualKeyboard *vk, ChewingKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "\u3105")); // ㄅ
    auto *key = findLabel(vk, keyboard.keys(), "\u311e"); // ㄞ
    FCITX_ASSERT(dynamic_cast<ChewingNumberKey *>(key));
}
void expectBuiltinMark(VirtualKeyboard *vk, ChewingKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "\u201c"));
}
void expectBuiltinAdditional(VirtualKeyboard *vk, ChewingKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "["));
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
    ChewingKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    expectBuiltinAdditional(fx.labelKeyboard(), keyboard);
    keyboard.toggleMark();
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    ++cases;
}

// 2. A valid three-layer JSON file: Text maps to layer 0, Mark to layer 1
// and Mark with the toggle on to layer 2, in both switch directions.
void checkFixtureLayerMapping(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    ChewingKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    keyboard.toggleMark();
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    ++cases;
}

// 3. The real zh_TW.json through the full selection path: all three layers
// are adopted with the file's own key counts. The Text layer carries the
// known data difference: the "\u311e" and "\u3122" keys are plain
// NormalKeys there (the built-in array wires ChewingNumberKeys), and the
// JSON Text layer has 8 ChewingNumberKeys where the built-in array has 10.
// The Mark and AdditionalMark layers are content-identical to the built-in
// arrays, so their case-to-layer mapping is proven by case 2; here the
// counts and the specific-key types prove all three layers load.
void checkRealDataAdoption(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);
    const size_t additionalCount = layerKeyCount(source, 2);
    FCITX_ASSERT(textCount == 69 && markCount == 57 && additionalCount == 57);

    auto vk = fx.keyboard();
    auto *keyboard = fx.chewing(*vk);
    FCITX_ASSERT(keyboard->mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    // The known 9/0 difference: JSON wires plain NormalKeys (keyName
    // "9"/"0", code 18/19) where the built-in array wires ChewingNumberKeys.
    auto *nine = findLabel(fx.labelKeyboard(), vk->keys(), "\u311e"); // ㄞ
    FCITX_ASSERT(dynamic_cast<NormalKey *>(nine));
    FCITX_ASSERT(!dynamic_cast<ChewingNumberKey *>(nine));
    auto *zero = findLabel(fx.labelKeyboard(), vk->keys(), "\u3122"); // ㄢ
    FCITX_ASSERT(dynamic_cast<NormalKey *>(zero));
    FCITX_ASSERT(!dynamic_cast<ChewingNumberKey *>(zero));
    FCITX_ASSERT(countType<ChewingNumberKey>(vk->keys()) == 8);
    FCITX_ASSERT(countType<ChewingNumPadKey>(vk->keys()) == 10);
    keyboard->switchMode();
    FCITX_ASSERT(keyboard->mode() == ChewingKeyboardMode::Mark);
    FCITX_ASSERT(!keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == markCount);
    FCITX_ASSERT(countType<ChewingMarkToggleKey>(vk->keys()) == 1);
    FCITX_ASSERT(countType<ChewingNumPadKey>(vk->keys()) == 10);
    FCITX_ASSERT(countType<ChewingEnterKey>(vk->keys()) == 1);
    keyboard->toggleMark();
    FCITX_ASSERT(keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == additionalCount);
    FCITX_ASSERT(countType<ChewingMarkToggleKey>(vk->keys()) == 1);
    FCITX_ASSERT(countType<MarkKey>(vk->keys()) == 32);
    ++cases;
}

// 4. The real ChewingModeSwitchKey click path: press alone must not switch,
// the release must switch layers (and the clicked key is deleted by the
// switch it triggers), the Mark layer's own switch key switches back, and
// the release asks for the input-panel update through the real Core
// updateUserInterface() path (observed as an InputContextUpdateUIEvent;
// this is the request, not a rendered-display confirmation).
void checkRealModeSwitchClick(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);

    auto vk = fx.keyboard();
    auto *keyboard = fx.chewing(*vk);
    FCITX_ASSERT(vk->keys().size() == textCount);

    auto *switchKey = findByType<ChewingModeSwitchKey>(vk->keys());
    switchKey->setRegion(0, 0);
    fx.clearUIUpdates();
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(keyboard->mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    FCITX_ASSERT(fx.uiUpdates().empty()); // press: no switch, no request
    // Release: the clicked key is deleted by the switch it triggers.
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->mode() == ChewingKeyboardMode::Mark);
    FCITX_ASSERT(vk->keys().size() == markCount);
    FCITX_ASSERT(!fx.uiUpdates().empty()); // switchState() requested the update
    FCITX_ASSERT(fx.uiUpdates().front() == UserInterfaceComponent::InputPanel);
    auto *backKey = findByType<ChewingModeSwitchKey>(vk->keys());
    backKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(keyboard->mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    ++cases;
}

// 5. The real ChewingMarkToggleKey click path: press alone must not toggle,
// the release turns the additional-mark page on, and another press and
// release turn it off again.
void checkRealMarkToggleClick(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t markCount = layerKeyCount(source, 1);
    const size_t additionalCount = layerKeyCount(source, 2);

    auto vk = fx.keyboard();
    auto *keyboard = fx.chewing(*vk);
    keyboard->switchMode();
    FCITX_ASSERT(vk->keys().size() == markCount);

    auto *toggleKey = findByType<ChewingMarkToggleKey>(vk->keys());
    placeOnlyKey(*vk, toggleKey);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(!keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == markCount);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->isAdditionalMarkOn());
    FCITX_ASSERT(vk->keys().size() == additionalCount);
    auto *backKey = findByType<ChewingMarkToggleKey>(vk->keys());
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
    ChewingKeyboard keyboard;
    keyboard.switchMode();
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    keyboard.switchMode(); // back to Text
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(keyboard.isAdditionalMarkOn()); // kept, as before
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    keyboard.switchMode(); // Mark again
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    ++cases;
}

// 7. ChewingNumberKey label: the Bopomofo label normally, the number label
// while the context has a candidate list (the real isSelectingCandidates()
// path driven by the test engine). The key keeps dispatching the number
// either way; only the display changes.
void checkNumberKeyLabel(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.chewing(*vk);
    auto *numberKey = findByType<ChewingNumberKey>(vk->keys());
    FCITX_ASSERT(!strcmp(numberKey->label(vk.get()), "\u3105")); // ㄅ
    FCITX_ASSERT(!vk->isSelectingCandidates());

    // A real key press while the engine attaches a candidate list: the
    // panel update goes through InputContext, so isSelectingCandidates()
    // and the label follow.
    auto *normalKey = findLabel(fx.labelKeyboard(), vk->keys(), "\u3126"); // ㄦ
    placeOnlyKey(*vk, normalKey);
    fx.engine()->withCandidates = true;
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(vk->isSelectingCandidates());
    FCITX_ASSERT(!strcmp(numberKey->label(vk.get()), "1"));

    // Removing the candidate list restores the Bopomofo label.
    fx.engine()->withCandidates = false;
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(!vk->isSelectingCandidates());
    FCITX_ASSERT(!strcmp(numberKey->label(vk.get()), "\u3105"));
    ++cases;
}

// 8. ChewingNumPadKey dispatch by candidate state: without a candidate list
// no key event reaches the IM and the press commits the number once; with a
// candidate list both press and release are dispatched as key events (the
// number keysym, code 0) and nothing commits, so the IM can select a
// candidate. When the IM consumes them, the counts show acceptance and
// still no commit.
void checkNumPadDispatch(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    auto vk = fx.keyboard();
    fx.chewing(*vk);
    // The fixture Text layer has no ChewingNumPadKey; the Mark layer gets
    // one through a second fixture file.
    const char *numPadLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"ChewingNumPadKey"},"7",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a",
   {"class":"MarkKey","keyName":"comma"},"p,"],
  [{"class":"MarkKey","keyName":"period"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";
    fx.write(fx.userLayout(), numPadLayout);
    // The snapshot is pinned per keyboard object, so a new object is needed
    // for the new file; the snapshot behaviour itself is case 14.
    auto vk2 = fx.keyboard();
    auto *keyboard = fx.chewing(*vk2);
    keyboard->switchMode();
    auto *numPad = findByType<ChewingNumPadKey>(vk2->keys());
    FCITX_ASSERT(!strcmp(numPad->label(fx.labelKeyboard()), "7"));

    // Not selecting: press commits the label once, release does nothing,
    // and no key event reaches the IM.
    placeOnlyKey(*vk2, numPad);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(fx.engine()->receivedSyms.empty());
    FCITX_ASSERT((fx.context->commits == std::vector<std::string>{"7"}));

    // Selecting: both events are dispatched (the number keysym, code 0),
    // nothing commits.
    auto *other = findLabel(fx.labelKeyboard(), vk2->keys(), "p,");
    placeOnlyKey(*vk2, other);
    fx.engine()->withCandidates = true;
    fx.clearCommits();
    fx.engine()->clearObservations();
    // Press and release the plain MarkKey: its key event makes the engine
    // attach the candidate list. Both events are released here so that
    // VirtualKeyboard::click() cannot emit a stray release event when the
    // num-pad key is pressed next (an unreleased pushing key is released
    // first, and MarkKey forwards releases to the IM too).
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, false)); // sets the list
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, true));
    placeOnlyKey(*vk2, numPad);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, true));
    const Key seven("7");
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{seven.sym(), seven.sym()}));
    FCITX_ASSERT((fx.engine()->receivedCodes ==
                  std::vector<uint32_t>{0, 0}));
    FCITX_ASSERT(fx.context->commits.empty());

    // Consumed by the IM: accepted, still no commit.
    fx.engine()->consumeSyms.insert(seven.sym());
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk2->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->acceptedSyms ==
                  std::vector<KeySym>{seven.sym(), seven.sym()}));
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->consumeSyms.clear();
    fx.engine()->withCandidates = false;
    ++cases;
}

// 9. ChewingEnterKey: the preedit-dependent label (換行/確認) and the
// candidate-mode dispatch. Without a candidate list it dispatches Return
// like the generic EnterKey; while selecting it sends Up instead, as the
// existing implementation does.
void checkEnterLabelAndUp(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.chewing(*vk);
    auto *enterKey = findByType<ChewingEnterKey>(vk->keys());
    FCITX_ASSERT(!strcmp(enterKey->label(vk.get()), "\u63db\u884c")); // 換行
    FCITX_ASSERT(!vk->isPreediting());

    // Preedit on: the label becomes 確認.
    auto *normalKey = findLabel(fx.labelKeyboard(), vk->keys(), "\u3126"); // ㄦ
    placeOnlyKey(*vk, normalKey);
    fx.engine()->preeditText = "\u4e2d"; // zhong
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(vk->isPreediting());
    FCITX_ASSERT(!strcmp(enterKey->label(vk.get()), "\u78ba\u8a8d")); // 確認

    // Preedit on but no candidates: the normal Return dispatch.
    placeOnlyKey(*vk, enterKey);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key returnKey("Return");
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{returnKey.sym(), returnKey.sym()}));
    FCITX_ASSERT((fx.engine()->receivedCodes ==
                  std::vector<uint32_t>{36, 36}));

    // While selecting candidates: Up is sent on press and release instead,
    // and nothing commits.
    fx.engine()->withCandidates = true;
    placeOnlyKey(*vk, normalKey);
    fx.engine()->clearObservations();
    // Press and release: an unreleased pushing key would otherwise emit a
    // stray Bopomofo release event when the Enter key is pressed next.
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false)); // sets the list
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    placeOnlyKey(*vk, enterKey);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key upKey("Up");
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{upKey.sym(), upKey.sym()}));
    FCITX_ASSERT((fx.engine()->receivedCodes ==
                  std::vector<uint32_t>{0, 0}));
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->withCandidates = false;
    fx.engine()->preeditText.clear();
    fx.engine()->clearPreedit = true;
    placeOnlyKey(*vk, normalKey);
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    fx.engine()->clearPreedit = false;
    FCITX_ASSERT(!vk->isPreediting());
    FCITX_ASSERT(!strcmp(enterKey->label(vk.get()), "\u63db\u884c"));
    ++cases;
}

// 10. ChewingSpaceKey: the preedit-dependent label (空格/一聲變換) and the
// existing space dispatch (the SpaceKey base: keysym space, code 65).
void checkSpaceLabelAndDispatch(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    fx.chewing(*vk);
    auto *spaceKey = findByType<ChewingSpaceKey>(vk->keys());
    FCITX_ASSERT(!strcmp(spaceKey->label(vk.get()), "\u7a7a\u683c")); // 空格

    auto *normalKey = findLabel(fx.labelKeyboard(), vk->keys(), "\u3126"); // ㄦ
    placeOnlyKey(*vk, normalKey);
    fx.engine()->preeditText = "\u4e2d";
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(vk->isPreediting());
    FCITX_ASSERT(!strcmp(spaceKey->label(vk.get()),
                         "\u4e00\u8072/\u8b8a\u63db")); // 一聲/變換

    placeOnlyKey(*vk, spaceKey);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key spaceKey_("space");
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{spaceKey_.sym(), spaceKey_.sym()}));
    FCITX_ASSERT((fx.engine()->receivedCodes ==
                  std::vector<uint32_t>{65, 65}));
    fx.engine()->preeditText.clear();
    fx.engine()->clearPreedit = true;
    placeOnlyKey(*vk, normalKey);
    fx.engine()->clearObservations();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    fx.engine()->clearPreedit = false;
    FCITX_ASSERT(!vk->isPreediting());
    FCITX_ASSERT(!strcmp(spaceKey->label(vk.get()), "\u7a7a\u683c"));
    ++cases;
}

// 11. The known data difference in behaviour: the zh_TW 9/0 keys are plain
// NormalKeys in the JSON (keyName "9"/"0", code 18/19) and ChewingNumberKeys
// in the built-in array, where the number doubles as the key name with the
// same code. The dispatch is therefore identical: both send the "9" keysym
// with keycode 18, unconsumed both are forwarded to the application with
// that keysym, and when the IM consumes by keycode neither is forwarded and
// neither commits. The only observable difference is the display: normally
// both show the Bopomofo label, but while a candidate list is present the
// built-in ChewingNumberKey switches its label to the number and the JSON
// NormalKey does not. The type difference alone does not make candidate
// selection impossible, and this does not claim the real chewing add-on's
// matching behaviour (runtime unverified).
void checkNineZeroDifference(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";

    // JSON side.
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    auto vkJson = fx.keyboard();
    fx.chewing(*vkJson);
    auto *jsonNine = findLabel(fx.labelKeyboard(), vkJson->keys(),
                               "\u311e"); // ㄞ, plain NormalKey
    FCITX_ASSERT(!dynamic_cast<ChewingNumberKey *>(jsonNine));
    FCITX_ASSERT(!strcmp(jsonNine->label(fx.labelKeyboard()), "\u311e"));

    // Built-in side (no layout file).
    fx.clearLayouts();
    auto vkBuiltin = fx.keyboard();
    fx.chewing(*vkBuiltin);
    auto *builtinNine = findLabel(fx.labelKeyboard(), vkBuiltin->keys(),
                                  "\u311e"); // ㄞ, ChewingNumberKey
    FCITX_ASSERT(dynamic_cast<ChewingNumberKey *>(builtinNine));
    FCITX_ASSERT(!strcmp(builtinNine->label(fx.labelKeyboard()), "\u311e"));

    const Key nineKey("9");

    // Unconsumed dispatch: identical keysym and keycode on both sides, and
    // both are forwarded; neither commits.
    placeOnlyKey(*vkJson, jsonNine);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vkJson->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vkJson->click(fx.context.get(), 10, 10, true));
    const auto jsonReceived = fx.engine()->receivedSyms;
    const auto jsonCodes = fx.engine()->receivedCodes;
    const auto jsonForwards = fx.context->forwards;
    FCITX_ASSERT((jsonReceived ==
                  std::vector<KeySym>{nineKey.sym(), nineKey.sym()}));
    FCITX_ASSERT((jsonCodes == std::vector<uint32_t>{18, 18}));
    FCITX_ASSERT((jsonForwards ==
                  std::vector<std::pair<KeySym, uint32_t>>{
                      {nineKey.sym(), 18}, {nineKey.sym(), 18}}));
    FCITX_ASSERT(fx.context->commits.empty());

    placeOnlyKey(*vkBuiltin, builtinNine);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vkBuiltin->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vkBuiltin->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->receivedSyms ==
                  std::vector<KeySym>{nineKey.sym(), nineKey.sym()}));
    FCITX_ASSERT((fx.engine()->receivedCodes ==
                  std::vector<uint32_t>{18, 18}));
    FCITX_ASSERT((fx.context->forwards ==
                  std::vector<std::pair<KeySym, uint32_t>>{
                      {nineKey.sym(), 18}, {nineKey.sym(), 18}}));
    FCITX_ASSERT(fx.context->commits.empty());

    // Consumed by the IM: identical observable behaviour (accepted, no
    // forward, no commit), which is what candidate selection relies on.
    fx.engine()->consumeCodes.insert(18);
    placeOnlyKey(*vkJson, jsonNine);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vkJson->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vkJson->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->acceptedSyms ==
                  std::vector<KeySym>{nineKey.sym(), nineKey.sym()}));
    FCITX_ASSERT(fx.context->forwards.empty());
    FCITX_ASSERT(fx.context->commits.empty());

    placeOnlyKey(*vkBuiltin, builtinNine);
    fx.clearCommits();
    fx.engine()->clearObservations();
    FCITX_ASSERT(vkBuiltin->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vkBuiltin->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT((fx.engine()->acceptedSyms ==
                  std::vector<KeySym>{nineKey.sym(), nineKey.sym()}));
    FCITX_ASSERT(fx.context->forwards.empty());
    FCITX_ASSERT(fx.context->commits.empty());
    fx.engine()->consumeCodes.clear();

    // The display difference: only the built-in ChewingNumberKey switches
    // its label to the number while a candidate list is present.
    // The built-in 9 key dispatches a key event, so the engine attaches
    // the candidate list through this keyboard's context.
    placeOnlyKey(*vkBuiltin, builtinNine);
    fx.engine()->withCandidates = true;
    fx.engine()->clearObservations();
    FCITX_ASSERT(vkBuiltin->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vkBuiltin->click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(vkBuiltin->isSelectingCandidates());
    FCITX_ASSERT(!strcmp(builtinNine->label(vkBuiltin.get()), "9"));
    FCITX_ASSERT(!strcmp(jsonNine->label(vkJson.get()), "\u311e"));
    fx.engine()->withCandidates = false;
    ++cases;
}

// 12. Invalid syntax and invalid metadata both fall back to the built-in
// arrays; the mode and toggle state stay as requested.
void checkInvalidData(Fixture &fx) {
    const char *invalid[] = {"not JSON", badMetadataLayout};
    for (const char *text : invalid) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        ChewingKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.toggleMark();
        FCITX_ASSERT(keyboard.isAdditionalMarkOn());
        expectBuiltinAdditional(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 13. Classes and arguments Chewing must not adopt: another language's
// specific key, the generic ModeSwitchKey (it wires only ru/us/ko),
// CustomModeSwitchKey, an unknown class, a case variant, and the
// ChewingNumberKey constructor defects (empty keyName, missing keyName,
// negative code). The Text layer falls back to the built-in array while
// the untouched Mark layer still comes from JSON.
void checkDisallowedKeyClasses(Fixture &fx) {
    const char *bad[] = {pinyinKeyLayout, genericModeSwitchLayout,
                         customSwitchKeyLayout, unknownClassLayout,
                         lowercaseClassLayout, emptyKeynameLayout,
                         missingKeynameLayout, negativeCodeLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        ChewingKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pY"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pM"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pC"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pX"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
        FCITX_ASSERT(keyboard.keys().size() == 2);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// AdditionalMark-layer defect only: an unknown class in layer 2. The valid
// Text and Mark layers stay JSON while the additional-mark page falls back
// to its own built-in array, and the next valid layer resumes JSON.
const char *unknownAdditionalClassLayout = R"JSON([
  {"Keyboard":{"label":"TW","languageCode":"zh_TW","numberOfLayers":3,"layerOffset":[1,2,3]},
   "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["\u6ce8","#"]},
   "NormalKey":{"width":60.0}},
  [{"class":"ChewingNumberKey","code":10,"keyName":"1"},"p1",
   {"class":"ChewingModeSwitchKey"},"\u6ce8#"],
  [{"class":"MarkKey","keyName":"comma"},"p,",
   {"class":"ChewingMarkToggleKey"},"\u66f4\u591a"],
  [{"class":"NoSuchKeyClass"},"pa",
   {"class":"ChewingEnterKey"},"\u63db\u884c"]
])JSON";

// 14. Text and AdditionalMark load from JSON but Mark is broken (an
// unknown class, or a layer offset pointing at an empty row): Mark falls
// back to its own built-in array while mode() stays Mark, and the next
// valid layer resumes JSON.
void checkMarkOnlyFallbackThenRecovery(Fixture &fx) {
    const char *markBroken[] = {unknownMarkClassLayout, missingMarkLayout};
    for (const char *text : markBroken) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text); // only layer 1 is broken
        ChewingKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.toggleMark();
        FCITX_ASSERT(keyboard.isAdditionalMarkOn());
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
        keyboard.toggleMark();
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    }
    ++cases;
}

// 14b. Text and Mark load from JSON but AdditionalMark is broken (an
// unknown class in layer 2): the additional-mark page falls back to its
// own built-in array while isAdditionalMarkOn_ stays on, the toggle back
// resumes the JSON Mark layer, and Text stays JSON throughout.
void checkAdditionalOnlyFallbackThenRecovery(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), unknownAdditionalClassLayout);
    ChewingKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
    keyboard.toggleMark();
    FCITX_ASSERT(keyboard.isAdditionalMarkOn());
    expectBuiltinAdditional(fx.labelKeyboard(), keyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
    keyboard.toggleMark();
    FCITX_ASSERT(!keyboard.isAdditionalMarkOn());
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    ++cases;
}

// 15. An invalid user file must not fall through to a valid lower-priority
// file with the same name, and an adopted keyboard keeps its parsed
// snapshot: rewriting the file under it does not change the arrays of an
// existing object.
void checkInvalidUserBeatsLowerAndSnapshot(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.systemLayout(), validLayout);
    fx.write(fx.userLayout(), "not JSON");
    {
        ChewingKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    }
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        ChewingKeyboard keyboard;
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

// 16. Ownership and destruction order: each layer switch replaces the whole
// key vector and destroys the previous keys before the JSON snapshot they
// may borrow strings from, and destroying the keyboard after several layer
// switches must not touch a destroyed key. The self-destroying callback (a
// ChewingModeSwitchKey release deleting itself) is covered by case 4's
// !pushingKey() check. Run under ASan/UBSan this exercises the order.
void checkOwnershipDestructionOrder(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    {
        ChewingKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
        keyboard.switchMode(); // old Text keys destroyed before the old owner
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p,"));
        keyboard.toggleMark();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "pa"));
        keyboard.toggleMark();
        keyboard.switchMode();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "p1"));
    } // ~ChewingKeyboard clears keys_ before destroying loader_
    ++cases;
}

// 17. The initial IM selection correction of 0647956: the IM named
// "chewing" selects the Chewing keyboard through the real selection path,
// with its own label and language code.
void checkChewingImSelection(Fixture &fx) {
    auto vk = fx.keyboard();
    auto *keyboard = fx.chewing(*vk);
    FCITX_ASSERT(!strcmp(keyboard->label(), "TW"));
    FCITX_ASSERT(keyboard->languageCode() == "zh_TW");
    FCITX_ASSERT(vk->languageCode() == "zh_TW");
    ++cases;
}

// The fetch and layer work of the real data file must complete quickly; a
// blocking read is bounded by alarm(5) and abnormal termination is a
// failure, never a success.
void checkRealDataBounded(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-zh_TW.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        ChewingKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Text);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == ChewingKeyboardMode::Mark);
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
    checkNumberKeyLabel(fx);
    checkNumPadDispatch(fx);
    checkEnterLabelAndUp(fx);
    checkSpaceLabelAndDispatch(fx);
    checkNineZeroDifference(fx);
    checkInvalidData(fx);
    checkDisallowedKeyClasses(fx);
    checkMarkOnlyFallbackThenRecovery(fx);
    checkAdditionalOnlyFallbackThenRecovery(fx);
    checkInvalidUserBeatsLowerAndSnapshot(fx);
    checkOwnershipDestructionOrder(fx);
    checkChewingImSelection(fx);
    checkRealDataBounded(fx);
    std::cout << "testkeyboardchewing: " << cases << " cases passed"
              << std::endl;
    return 0;
}
