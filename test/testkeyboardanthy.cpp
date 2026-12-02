/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The Anthy language keyboard connected to the standard ja layout JSON
 * (path A). Headless: a temporary user PkgData directory, the real selection
 * path through syncState() (the Anthy keyboard is wired to the IM named
 * "anthy", see imeNames in virtualkeyboardi18n.h, and its
 * otherNecessaryImeList() only accepts a group that also carries
 * "keyboard-us"), real key dispatch through VirtualKeyboard::click and the
 * real IM action names fcitx5-anthy registers. No window, no installed
 * prefix and no real fcitx5-anthy add-on are used.
 *
 * The connection is what this file covers; the content of the bundled data
 * is covered by testkeyboardanthydata.cpp. The built-in arrays and the
 * bundled ja.json differ in shape: the JSON splits what the built-in arrays
 * branch on internally into six layers, one per numpad mode, and the
 * built-in arrays carry the same labels as the JSON layers, so the
 * state-to-layer mapping is proven with a fixture whose six layers carry
 * distinct marker labels and are reached through the real click path
 * (SwitchKey and ToggleKey releases). The six real layers are then adopted
 * through the selection path and compared against the file as an oracle:
 * key counts and the class multiset of every layer. The expected layer of a
 * state is an explicit table in the test; the production mapping is never
 * recomputed here.
 *
 * What is observed: the AnthyInputMode cycle selects no layer and requests
 * no input-panel update; Mark mode keeps this keyboard's typing method while
 * the IM is fixed to Romaji, and syncState() must not touch it there; the
 * Anthy*SwitchKey classes switch on key-release only; the candidate-list
 * dependent label of AnthyKanaKey and the candidate-dependent dispatch of
 * AnthyKanaNumPadKey; the hankaku Kana page (the Romaji page, as the
 * built-in arrays draw it); the allowed-class set and per-layer fallback and
 * recovery; one lookup and one in-memory snapshot per keyboard object; the
 * destruction order of keys and their JSON owner; and the four conditions
 * under which the comma key reaches the application, is consumed or is
 * filtered by Core's customXkbState() re-derivation.
 *
 * The last group is a Core behaviour, not an Anthy one: it is asserted here
 * because the half-width comma dispatch of the connected keyboard depends on
 * it. The real fcitx5-anthy add-on's own state machine (Romaji conversion,
 * candidate selection) is only reproduced through the input panel and the
 * IM key-event answer, so nothing here confirms the real Anthy add-on
 * behaviour on a device.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardanthy.h"
#include "virtualkeyboardlayout.h"
#include <fcitx/action.h>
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
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json-c/json.h>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

namespace {

int cases = 0;

constexpr size_t layerCount = 6;

std::string jaPath() {
    return std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
           "virtualkeyboardui-ja.json";
}

std::string readSourceFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    FCITX_ASSERT(in.is_open() && !in.bad());
    return out.str();
}

// ---------------------------------------------------------------------------
// The bundled ja.json read as an oracle: the loader generates exactly one key
// per string element (with the class of the properties object that precedes
// it in the same row) plus one per DummyKey or EmptyKey properties object.
// ja.json groups its rows through layerOffset [1, 5, 9, 13, 17, 22].
// ---------------------------------------------------------------------------

std::pair<size_t, size_t> layerRange(json_object *root, size_t layer) {
    auto *keyboard = json_object_object_get(json_object_array_get_idx(root, 0),
                                            "Keyboard");
    auto *offsets = json_object_object_get(keyboard, "layerOffset");
    FCITX_ASSERT(offsets && json_object_is_type(offsets, json_type_array) &&
                 layer < static_cast<size_t>(json_object_array_length(offsets)));
    const size_t start =
        json_object_get_int64(json_object_array_get_idx(offsets, layer));
    const size_t end = layer + 1 < static_cast<size_t>(json_object_array_length(offsets))
        ? json_object_get_int64(json_object_array_get_idx(offsets, layer + 1))
        : static_cast<size_t>(json_object_array_length(root));
    return {start, end};
}

std::map<std::string, size_t> oracleClassCounts(const std::string &path,
                                                size_t layer) {
    json_object *root = json_object_from_file(path.c_str());
    FCITX_ASSERT(root && json_object_is_type(root, json_type_array));
    std::map<std::string, size_t> counts;
    const auto [start, end] = layerRange(root, layer);
    for (size_t row = start; row < end; ++row) {
        auto *elements = json_object_array_get_idx(root, row);
        FCITX_ASSERT(elements && json_object_is_type(elements, json_type_array));
        // loadKeyLayout() keeps the class of the last properties object for
        // the string keys that follow it.
        std::string pending;
        for (size_t i = 0; i < static_cast<size_t>(json_object_array_length(elements)); ++i) {
            auto *item = json_object_array_get_idx(elements, i);
            if (json_object_is_type(item, json_type_string)) {
                counts[pending.empty() ? "NormalKey" : pending]++;
            } else if (json_object_is_type(item, json_type_object)) {
                auto *klass = json_object_object_get(item, "class");
                const char *name = klass && json_object_is_type(klass, json_type_string)
                    ? json_object_get_string(klass) : "NormalKey";
                pending = name;
                if (!strcmp(name, "DummyKey") || !strcmp(name, "EmptyKey")) {
                    counts[name]++;
                }
            } else {
                FCITX_ASSERT(false);
            }
        }
    }
    json_object_put(root);
    return counts;
}

size_t oracleKeyCount(const std::string &path, size_t layer) {
    size_t total = 0;
    for (const auto &item : oracleClassCounts(path, layer)) total += item.second;
    return total;
}

// The generated key's class, most-derived first.
std::string classNameOfKey(VirtualKey *key) {
    if (dynamic_cast<AnthyKanaKey *>(key)) return "AnthyKanaKey";
    if (dynamic_cast<AnthyKanaNumPadKey *>(key)) return "AnthyKanaNumPadKey";
    if (dynamic_cast<AnthyMarkKey *>(key)) return "AnthyMarkKey";
    if (dynamic_cast<ZenkakuHankakuKey *>(key)) return "ZenkakuHankakuKey";
    if (dynamic_cast<AnthyModeSwitchKey *>(key)) return "AnthyModeSwitchKey";
    if (dynamic_cast<AnthyNumpadModeSwitchKey *>(key))
        return "AnthyNumpadModeSwitchKey";
    if (dynamic_cast<AnthyTypingMethodSwitchKey *>(key))
        return "AnthyTypingMethodSwitchKey";
    if (dynamic_cast<AnthyInputModeSwitchKey *>(key))
        return "AnthyInputModeSwitchKey";
    if (dynamic_cast<SpaceKey *>(key)) return "SpaceKey";
    if (dynamic_cast<EnterKey *>(key)) return "EnterKey";
    if (dynamic_cast<BackSpaceKey *>(key)) return "BackSpaceKey";
    if (dynamic_cast<UpKey *>(key)) return "UpKey";
    if (dynamic_cast<DownKey *>(key)) return "DownKey";
    if (dynamic_cast<LeftKey *>(key)) return "LeftKey";
    if (dynamic_cast<RightKey *>(key)) return "RightKey";
    if (dynamic_cast<ShiftToggleKey *>(key)) return "ShiftToggleKey";
    if (dynamic_cast<LanguageSwitchKey *>(key)) return "LanguageSwitchKey";
    if (dynamic_cast<DummyKey *>(key)) return "DummyKey";
    if (dynamic_cast<EmptyKey *>(key)) return "EmptyKey";
    if (dynamic_cast<MarkKey *>(key)) return "MarkKey";
    if (dynamic_cast<NumberKey *>(key)) return "NumberKey";
    if (dynamic_cast<NormalKey *>(key)) return "NormalKey";
    return "Unknown";
}

std::map<std::string, size_t> observedClassCounts(
    const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    std::map<std::string, size_t> counts;
    for (const auto &key : keys) counts[classNameOfKey(key.get())]++;
    return counts;
}

bool hasLabel(VirtualKeyboard *vk,
              const std::vector<std::unique_ptr<VirtualKey>> &keys,
              const char *label) {
    return std::any_of(keys.begin(), keys.end(), [&](const auto &key) {
        return !strcmp(key->label(vk), label);
    });
}

VirtualKey *findByLabel(VirtualKeyboard *vk,
                        const std::vector<std::unique_ptr<VirtualKey>> &keys,
                        const char *label) {
    for (const auto &key : keys) {
        if (!strcmp(key->label(vk), label)) return key.get();
    }
    return nullptr;
}

template <class T>
VirtualKey *findByType(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    for (const auto &key : keys) {
        if (dynamic_cast<T *>(key.get())) return key.get();
    }
    FCITX_ASSERT(false);
    return nullptr;
}

template <class T>
size_t countType(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    size_t count = 0;
    for (const auto &key : keys) {
        if (dynamic_cast<T *>(key.get())) ++count;
    }
    return count;
}

void placeOnlyKey(VirtualKeyboard &vk, VirtualKey *key) {
    for (auto &other : vk.keys()) other->setRegion(-1000, -1000);
    key->setRegion(0, 0);
}

// ---------------------------------------------------------------------------
// The six-layer identification fixture. Every layer is one row carrying the
// five Anthy switch classes, so every one of the six states is reachable
// through the real click path, plus one plain MarkKey whose label is
// prefix+layer, which is what identifies the layer that was drawn. The
// metadata carries no ModeSwitchKey block: that is the shape the Anthy
// metadata policy accepts, and the Anthy*SwitchKey classes read this
// keyboard's own state instead of any stateLabel list.
// ---------------------------------------------------------------------------

std::string fixtureRow(size_t layer, const std::string &prefix,
                       const std::string &badClass) {
    const std::string marker = prefix + std::to_string(layer);
    std::ostringstream out;
    out << "[{\"class\":\"AnthyModeSwitchKey\"},\"m\","
        << "{\"class\":\"AnthyNumpadModeSwitchKey\"},\"n\","
        << "{\"class\":\"ZenkakuHankakuKey\"},\"z\","
        << "{\"class\":\"AnthyTypingMethodSwitchKey\"},\"t\","
        << "{\"class\":\"AnthyInputModeSwitchKey\"},\"i\","
        << "{\"class\":\"" << (badClass.empty() ? "MarkKey" : badClass)
        << "\"";
    // The marker key is a plain MarkKey, whose label() is the row string
    // that identifies the layer. A NormalKey would need the upperLabel and
    // code members its constructor takes, which is not what this fixture is
    // about.
    if (badClass.empty()) {
        out << ",\"keyName\":\"comma\"";
    }
    out << "},\"" << marker << "\"]";
    return out.str();
}

std::string fixtureLayout(const std::map<size_t, std::string> &badClasses = {},
                          const std::string &prefix = "l",
                          bool withModeSwitchKey = false) {
    std::ostringstream out;
    out << "[{\"Keyboard\":{\"label\":\"JP\",\"languageCode\":\"ja\","
        << "\"numberOfLayers\":6,\"layerOffset\":[1,2,3,4,5,6]";
    if (withModeSwitchKey) {
        out << "},\"ModeSwitchKey\":{\"numberOfStates\":2,"
               "\"stateLabel\":[\"a\",\"b\"]";
    }
    out << "}}";
    for (size_t layer = 0; layer < layerCount; ++layer) {
        const auto it = badClasses.find(layer);
        out << "," << fixtureRow(layer, prefix,
                                it == badClasses.end() ? std::string() : it->second);
    }
    out << "]";
    return out.str();
}

// The marker labels of the fixture are the only way its layers are told
// apart, so exactly one of them may be present after a state change.
void expectFixtureLayer(VirtualKeyboard &vk, size_t layer,
                        const std::string &prefix = "l") {
    for (size_t i = 0; i < layerCount; ++i) {
        const std::string marker = prefix + std::to_string(i);
        FCITX_ASSERT(hasLabel(&vk, vk.keys(), marker.c_str()) == (i == layer));
    }
}

// No layer of this fixture was adopted at all: the built-in arrays are drawn.
void expectNoFixtureLayer(VirtualKeyboard &vk,
                          const std::string &prefix = "l") {
    for (size_t i = 0; i < layerCount; ++i) {
        const std::string marker = prefix + std::to_string(i);
        FCITX_ASSERT(!hasLabel(&vk, vk.keys(), marker.c_str()));
    }
}

// ---------------------------------------------------------------------------
// Test IM: one engine for both the "anthy" and the "keyboard-us" entry, as
// AnthyKeyboard::otherNecessaryImeList() requires both in the same group.
// ---------------------------------------------------------------------------

struct ReceivedKey {
    bool release;
    uint32_t code;
    KeySym sym;
};

class TestEngine : public InputMethodEngine {
public:
    std::vector<ReceivedKey> received;
    std::vector<ReceivedKey> accepted;
    std::set<KeySym> consumeSyms;
    bool withCandidates = false;
    void keyEvent(const InputMethodEntry &, KeyEvent &keyEvent) override {
        const auto key = keyEvent.rawKey();
        ReceivedKey record{keyEvent.isRelease(), static_cast<uint32_t>(key.code()),
                           key.sym()};
        received.push_back(record);
        if (consumeSyms.count(key.sym())) {
            keyEvent.filterAndAccept();
            accepted.push_back(record);
        }
        auto *inputContext = keyEvent.inputContext();
        if (withCandidates) {
            auto list = std::make_unique<DisplayOnlyCandidateList>();
            list->setContent(std::vector<std::string>{"\u3042", "\u3044"});
            inputContext->inputPanel().setCandidateList(std::move(list));
        } else {
            // Without this the previous list would linger and
            // isSelectingCandidates() could never become false again.
            inputContext->inputPanel().setCandidateList(nullptr);
        }
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
    }
    void clearObservations() {
        received.clear();
        accepted.clear();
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

// The state-display actions fcitx5-anthy registers: AnthyKeyboard reads
// their longText() in syncTypingMethod() and syncInputMode().
class TestTextAction : public SimpleAction {
public:
    std::string shortText(InputContext *) const override { return text; }
    std::string longText(InputContext *) const override { return text; }
    std::string icon(InputContext *) const override { return {}; }
    std::string text;
};

// The switch actions fcitx5-anthy registers: AnthyKeyboard activates them by
// name. Recording the order is how the IM-side calls are observed, and each
// one moves its paired state-display text, which is what the real add-on
// does and what keeps a later syncState() consistent with the state the
// keyboard asked for.
class TestActivateAction : public SimpleAction {
public:
    TestActivateAction(std::vector<std::string> &log, std::string name,
                       TestTextAction *paired, std::string pairedText)
        : log_(log), name_(std::move(name)), paired_(paired),
          pairedText_(std::move(pairedText)) {}
    std::string shortText(InputContext *) const override { return name_; }
    std::string longText(InputContext *) const override { return name_; }
    std::string icon(InputContext *) const override { return {}; }
    void activate(InputContext *) override {
        log_.push_back(name_);
        paired_->text = pairedText_;
    }

private:
    std::vector<std::string> &log_;
    std::string name_;
    TestTextAction *paired_;
    std::string pairedText_;
};

class TestContext : public InputContext {
public:
    explicit TestContext(InputContextManager &manager) : InputContext(manager) {
        created();
    }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "keyboard-anthy-test"; }
    void commitStringImpl(const std::string &text) override {
        commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        const auto key = event.rawKey();
        forwards.push_back({false, static_cast<uint32_t>(key.code()), key.sym()});
    }
    void updatePreeditImpl() override {}
    std::vector<std::string> commits;
    std::vector<ReceivedKey> forwards;
};

class Fixture {
public:
    Fixture() : factory(), registry{{"anthy-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/anthy-test.conf",
              "[Addon]\nName=Anthy test\nType=StaticLibrary\n"
              "Library=anthy-test\nCategory=InputMethod\nOnDemand=True\n");
        // The Anthy keyboard is wired to the IM named "anthy" (imeNames in
        // virtualkeyboardi18n.h), and otherNecessaryImeList() only accepts a
        // group that also carries "keyboard-us", so both IMs are registered.
        // The real fcitx5-anthy add-on is not used.
        write(environment.data() + "/inputmethod/anthy.conf",
              "[InputMethod]\nName=anthy\nLangCode=ja\nAddon=anthy-test\n");
        write(environment.data() + "/inputmethod/keyboard-us.conf",
              "[InputMethod]\nName=keyboard-us\nLangCode=en\n"
              "Addon=anthy-test\n");
        char program[] = "testkeyboardanthy";
        char disable[] = "--disable=all";
        char enable[] = "--enable=anthy-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        setDefaultLayout("ja");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("anthy");
        pango.reset(pango_context_new());
        // The IM actions are registered after initialize(): the names are the
        // ones fcitx5-anthy uses, so the production code paths reach them.
        // translateDomain() has no fcitx5-anthy catalogue here, so the
        // translated names stay "Kana", "Katakana" and
        // "Half width katakana", which is what the paired texts below carry.
        registerAction(actionNameOfAnthyTypingMethod, typingMethodAction_);
        typingMethodAction_.text = "Romaji";
        registerAction(actionNameOfAnthyInputMode, inputModeAction_);
        inputModeAction_.text = "Hiragana";
        romajiAction_ = std::make_unique<TestActivateAction>(
            actionLog_, actionNameOfAnthyRomaji, &typingMethodAction_, "Romaji");
        kanaAction_ = std::make_unique<TestActivateAction>(
            actionLog_, actionNameOfAnthyKana, &typingMethodAction_, "Kana");
        hiraganaAction_ = std::make_unique<TestActivateAction>(
            actionLog_, actionNameOfAnthyHiragana, &inputModeAction_, "Hiragana");
        katakanaAction_ = std::make_unique<TestActivateAction>(
            actionLog_, actionNameOfAnthyKatakana, &inputModeAction_, "Katakana");
        halfKatakanaAction_ = std::make_unique<TestActivateAction>(
            actionLog_, actionNameOfAnthyHalfKatakana, &inputModeAction_,
            "Half width katakana");
        registerAction(actionNameOfAnthyRomaji, *romajiAction_);
        registerAction(actionNameOfAnthyKana, *kanaAction_);
        registerAction(actionNameOfAnthyHiragana, *hiraganaAction_);
        registerAction(actionNameOfAnthyKatakana, *katakanaAction_);
        registerAction(actionNameOfAnthyHalfKatakana, *halfKatakanaAction_);
        // updateInputPanel() requests are observed as the real Core event
        // that InputContext::updateUserInterface() emits. The count is a
        // request observation, not a rendered-display confirmation.
        uiWatcher_ = instance->watchEvent(
            EventType::InputContextUpdateUI, EventWatcherPhase::Default,
            [this](Event &event) {
                auto &updateEvent =
                    static_cast<InputContextUpdateUIEvent &>(event);
                uiUpdates_.push_back(updateEvent.component());
            });
    }
    ~Fixture() {
        instance->userInterfaceManager().unregisterAction(&typingMethodAction_);
        instance->userInterfaceManager().unregisterAction(&inputModeAction_);
        instance->userInterfaceManager().unregisterAction(romajiAction_.get());
        instance->userInterfaceManager().unregisterAction(kanaAction_.get());
        instance->userInterfaceManager().unregisterAction(hiraganaAction_.get());
        instance->userInterfaceManager().unregisterAction(katakanaAction_.get());
        instance->userInterfaceManager().unregisterAction(
            halfKatakanaAction_.get());
        context->focusOut();
    }

    void write(const std::string &path, const std::string &text) {
        FCITX_ASSERT(path.compare(0, environment.root.size() + 1,
                                  environment.root + "/") == 0);
        std::filesystem::create_directories(
            std::filesystem::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(text.data(), text.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    std::string userLayout() const {
        return environment.data() + "/virtualkeyboardui/"
                                  "virtualkeyboardui-ja.json";
    }
    // A lower-priority system location with the same file name.
    std::string systemLayout() const {
        return environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "virtualkeyboardui-ja.json";
    }
    void clearLayouts() {
        std::error_code ignored;
        std::filesystem::remove(userLayout(), ignored);
        std::filesystem::remove(systemLayout(), ignored);
    }
    // The group's default layout decides, together with the current IM's
    // layout, whether Core builds a customXkbState() for a key event (see
    // Instance::InputState::customXkbState()). The comma cases need both
    // sides of that comparison.
    void setDefaultLayout(const std::string &layout) {
        InputMethodGroup group("Anthy");
        group.setDefaultLayout(layout);
        group.inputMethodList().emplace_back("keyboard-us");
        group.inputMethodList().emplace_back("anthy");
        group.setDefaultInputMethod("anthy");
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Anthy");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Anthy");
        FCITX_ASSERT(manager.entry("anthy"));
        FCITX_ASSERT(manager.entry("keyboard-us"));
    }
    // A keyboard whose I18nKeyboard is the real AnthyKeyboard selected
    // through the current group. Its constructor already ran syncState() and
    // updateKeys(), so the layer of the initial state is in place.
    std::unique_ptr<VirtualKeyboard> keyboard() {
        // All tests share this one TestContext, so the input panel must be
        // cleared here: a previous test's candidate list would otherwise
        // leak into isSelectingCandidates().
        context->inputPanel().reset();
        auto result = std::make_unique<VirtualKeyboard>(instance.get(),
                                                        pango.get());
        result->setInputContext(context.get());
        FCITX_ASSERT(result->i18nKeyboard());
        FCITX_ASSERT(result->i18nKeyboard()->type() == KeyboardType::Anthy);
        FCITX_ASSERT(result->i18nKeyboard<AnthyKeyboard>());
        return result;
    }
    AnthyKeyboard *anthy(VirtualKeyboard &vk) {
        auto *keyboard = vk.i18nKeyboard<AnthyKeyboard>();
        FCITX_ASSERT(keyboard);
        return keyboard;
    }
    TestEngine *engine() { return factory.engine(); }
    void clearCommits() {
        context->commits.clear();
        context->forwards.clear();
    }
    const std::vector<std::string> &commits() const { return context->commits; }
    const std::vector<ReceivedKey> &forwards() const {
        return context->forwards;
    }
    void clearUIUpdates() { uiUpdates_.clear(); }
    const std::vector<UserInterfaceComponent> &uiUpdates() const {
        return uiUpdates_;
    }
    void clearActionLog() { actionLog_.clear(); }
    const std::vector<std::string> &actionLog() const { return actionLog_; }
    void setTypingMethodText(const std::string &text) {
        typingMethodAction_.text = text;
    }
    void setInputModeText(const std::string &text) {
        inputModeAction_.text = text;
    }
    std::unique_ptr<VirtualKeyboard> clickTarget; // kept alive for click()

    KeyboardTestEnvironment environment; // Outlives Core and its path cache.
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;

private:
    void registerAction(const std::string &name, Action &action) {
        FCITX_ASSERT(instance->userInterfaceManager().registerAction(name,
                                                                    &action));
    }
    std::unique_ptr<HandlerTableEntry<EventHandler>> uiWatcher_;
    std::vector<UserInterfaceComponent> uiUpdates_;
    std::vector<std::string> actionLog_;
    TestTextAction typingMethodAction_;
    TestTextAction inputModeAction_;
    std::unique_ptr<TestActivateAction> romajiAction_;
    std::unique_ptr<TestActivateAction> kanaAction_;
    std::unique_ptr<TestActivateAction> hiraganaAction_;
    std::unique_ptr<TestActivateAction> katakanaAction_;
    std::unique_ptr<TestActivateAction> halfKatakanaAction_;
};

// Clicks a switch or toggle key through the real hit-test path. Returns
// after the press so a case can observe that nothing switched yet; the
// release is what SwitchKey::click() and ToggleKey::click() act on, and it
// may delete the clicked key, so the pointer is not used again.
VirtualKey *pressSwitch(Fixture &fx, VirtualKeyboard &vk, VirtualKey *key) {
    placeOnlyKey(vk, key);
    FCITX_ASSERT(vk.click(fx.context.get(), 10, 10, false));
    return key;
}

void releaseSwitch(Fixture &fx, VirtualKeyboard &vk) {
    FCITX_ASSERT(vk.click(fx.context.get(), 10, 10, true));
    FCITX_ASSERT(!vk.pushingKey());
}

void clickKey(Fixture &fx, VirtualKeyboard &vk, VirtualKey *key,
              bool isRelease) {
    placeOnlyKey(vk, key);
    FCITX_ASSERT(vk.click(fx.context.get(), 10, 10, isRelease));
}

// ---------------------------------------------------------------------------
// 1. No layout file anywhere: the built-in arrays and their state switching
// are kept, exactly as in the ENABLE_CUSTOM_LAYOUT=OFF build. The built-in
// arrays carry no numpad pages of their own: they branch on the numpad state
// inside one array, so there is nothing to fall back to per layer.
// ---------------------------------------------------------------------------
void checkBuiltinFallback(Fixture &fx) {
    fx.clearLayouts();
    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Number);
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
    const size_t numberCount = vk->keys().size();
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\uff17")); // ７
    FCITX_ASSERT(countType<AnthyTypingMethodSwitchKey>(vk->keys()) == 0);
    keyboard->switchNumpadMode();
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Setting);
    // The same built-in array with its number block replaced by the two
    // switch keys: still the built-in array, still the q row.
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
    FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(), "\uff17")); // ７
    FCITX_ASSERT(countType<AnthyTypingMethodSwitchKey>(vk->keys()) == 1);
    FCITX_ASSERT(countType<AnthyInputModeSwitchKey>(vk->keys()) == 1);
    keyboard->switchNumpadMode();
    FCITX_ASSERT(vk->keys().size() == numberCount);
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\uff17")); // ７
    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u300c")); // 「
    FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(), "q"));
    // Kana typing is kept while Mark, and the JIS-kana page is drawn only
    // after returning to Text with zenkaku on.
    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u300c"));
    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u306c")); // ぬ
    // Hankaku draws the Romaji page even in Kana typing: the built-in
    // arrays do that, and the connection keeps it.
    keyboard->toggleZenkakuHankaku(vk.get());
    FCITX_ASSERT(!keyboard->isZenkakuOn());
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
    keyboard->toggleZenkakuHankaku(vk.get());
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u306c"));
    ++cases;
}

// ---------------------------------------------------------------------------
// 2. The six-layer identification fixture, reached only through the real
// click path. The expected layer of each state is written out here as a
// table; the production mapping is not recomputed.
//
// Text/Romaji/zenkaku/Number -> layer 0, Numpad switch -> layer 1,
// TypingMethod switch -> Kana -> layer 5, Zenkaku/Hankaku -> hankaku ->
// layer 1, Mode switch -> Mark -> layer 3, Numpad -> layer 2, Mode -> Text
// with Kana typing and hankaku -> layer 0, Zenkaku/Hankaku -> zenkaku ->
// layer 4, Numpad -> layer 5, TypingMethod -> Romaji -> layer 1.
// ---------------------------------------------------------------------------
void checkFixtureLayerMapping(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), fixtureLayout());

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    fx.clearActionLog();
    expectFixtureLayer(*vk, 0);

    pressSwitch(fx, *vk, findByType<AnthyNumpadModeSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Setting);
    expectFixtureLayer(*vk, 1);

    pressSwitch(fx, *vk, findByType<AnthyTypingMethodSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    expectFixtureLayer(*vk, 5);

    pressSwitch(fx, *vk, findByType<ZenkakuHankakuKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(!keyboard->isZenkakuOn());
    expectFixtureLayer(*vk, 1);

    pressSwitch(fx, *vk, findByType<AnthyModeSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
    expectFixtureLayer(*vk, 3);

    pressSwitch(fx, *vk, findByType<AnthyNumpadModeSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    expectFixtureLayer(*vk, 2);

    pressSwitch(fx, *vk, findByType<AnthyModeSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    expectFixtureLayer(*vk, 0);

    pressSwitch(fx, *vk, findByType<ZenkakuHankakuKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->isZenkakuOn());
    expectFixtureLayer(*vk, 4);

    pressSwitch(fx, *vk, findByType<AnthyNumpadModeSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    expectFixtureLayer(*vk, 5);

    pressSwitch(fx, *vk, findByType<AnthyTypingMethodSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    expectFixtureLayer(*vk, 1);

    // The IM-side calls the switches asked for, in order: Kana on entering
    // the Kana page, Romaji while Mark fixes the IM, Kana again on leaving
    // Mark, and Romaji on leaving the Kana page.
    FCITX_ASSERT(fx.actionLog() ==
                 std::vector<std::string>{actionNameOfAnthyKana,
                                          actionNameOfAnthyRomaji,
                                          actionNameOfAnthyKana,
                                          actionNameOfAnthyRomaji});
    ++cases;
}

// ---------------------------------------------------------------------------
// 3. The real ja.json through the full selection path: all six layers are
// adopted, each with the file's own key count and class multiset. The state
// of each step is asserted next to the layer it must have drawn, so the
// mapping of the real data is pinned as well.
// ---------------------------------------------------------------------------
void checkRealDataAdoption(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    std::vector<size_t> counts;
    std::vector<std::map<std::string, size_t>> classes;
    for (size_t layer = 0; layer < layerCount; ++layer) {
        counts.push_back(oracleKeyCount(source, layer));
        classes.push_back(oracleClassCounts(source, layer));
    }
    FCITX_ASSERT(counts == std::vector<size_t>{59, 52, 59, 52, 79, 72});

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    const auto expectLayer = [&](size_t layer) {
        FCITX_ASSERT(vk->keys().size() == counts[layer]);
        FCITX_ASSERT(observedClassCounts(vk->keys()) == classes[layer]);
    };

    // Text / Romaji / zenkaku / Number
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Number);
    expectLayer(0);

    keyboard->switchNumpadMode();
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Setting);
    expectLayer(1);

    keyboard->switchNumpadMode();
    expectLayer(0);

    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
    expectLayer(2);

    keyboard->switchNumpadMode();
    expectLayer(3);

    keyboard->switchNumpadMode();
    expectLayer(2);

    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    expectLayer(0);

    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(keyboard->isZenkakuOn());
    expectLayer(4);
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 48);
    FCITX_ASSERT(countType<AnthyKanaNumPadKey>(vk->keys()) == 10);

    keyboard->switchNumpadMode();
    expectLayer(5);
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 48);
    FCITX_ASSERT(countType<AnthyKanaNumPadKey>(vk->keys()) == 0);

    keyboard->switchNumpadMode();
    expectLayer(4);

    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    expectLayer(0);
    ++cases;
}

// ---------------------------------------------------------------------------
// 4. AnthyInputMode selects no layer. The switch lives in the Setting layers
// only; its press must not switch, its release cycles the IM input mode
// through the real IM actions, the keys stay the same objects, and no
// input-panel update is requested (unlike the mode, numpad and typing-method
// switches). A later syncState() keeps the mode the IM reports and still
// changes nothing.
// ---------------------------------------------------------------------------
void checkInputModeSelectsNoLayer(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t settingCount = oracleKeyCount(source, 1);

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    keyboard->switchNumpadMode();
    FCITX_ASSERT(vk->keys().size() == settingCount);

    auto *switchKey = findByType<AnthyInputModeSwitchKey>(vk->keys());
    fx.clearActionLog();
    fx.clearUIUpdates();
    pressSwitch(fx, *vk, switchKey);
    FCITX_ASSERT(keyboard->inputMode() == AnthyInputMode::Hiragana);
    FCITX_ASSERT(vk->keys().size() == settingCount);
    FCITX_ASSERT(fx.actionLog().empty());
    FCITX_ASSERT(fx.uiUpdates().empty());

    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->inputMode() == AnthyInputMode::Katakana);
    FCITX_ASSERT(vk->keys().size() == settingCount);
    FCITX_ASSERT(observedClassCounts(vk->keys()) ==
                 oracleClassCounts(source, 1));
    FCITX_ASSERT(fx.actionLog() ==
                 std::vector<std::string>{actionNameOfAnthyKatakana});
    FCITX_ASSERT(fx.uiUpdates().empty());

    // The same key object is still in the list: switchInputMode() neither
    // regenerates the keys nor replaces the layer.
    pressSwitch(fx, *vk, switchKey);
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->inputMode() == AnthyInputMode::HalfKatakana);
    pressSwitch(fx, *vk, switchKey);
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->inputMode() == AnthyInputMode::Hiragana);
    FCITX_ASSERT(vk->keys().size() == settingCount);
    FCITX_ASSERT(fx.actionLog() ==
                 std::vector<std::string>{actionNameOfAnthyKatakana,
                                          actionNameOfAnthyHalfKatakana,
                                          actionNameOfAnthyHiragana});
    FCITX_ASSERT(fx.uiUpdates().empty());

    // The IM now reports Katakana: syncState() follows it and still selects
    // no layer.
    fx.setInputModeText("Katakana");
    vk->syncState();
    FCITX_ASSERT(keyboard->inputMode() == AnthyInputMode::Katakana);
    FCITX_ASSERT(vk->keys().size() == settingCount);
    ++cases;
}

// ---------------------------------------------------------------------------
// 5. Mark mode fixes the IM to Romaji but keeps this keyboard's typing
// method, and syncState() must not change it while Mark is on. Returning to
// Text puts the IM back to Kana and draws the Kana page again.
// ---------------------------------------------------------------------------
void checkMarkKeepsTypingMethod(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const std::vector<size_t> counts{oracleKeyCount(source, 0),
                                     oracleKeyCount(source, 2),
                                     oracleKeyCount(source, 3),
                                     oracleKeyCount(source, 4)};

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    FCITX_ASSERT(vk->keys().size() == counts[0]);

    fx.clearActionLog();
    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[3]); // Kana / Number

    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[1]); // Mark / Number
    // The IM is fixed to Romaji while Mark is on.
    FCITX_ASSERT(fx.actionLog() ==
                 std::vector<std::string>{actionNameOfAnthyKana,
                                          actionNameOfAnthyRomaji});

    // syncState() in Mark mode must not read the typing-method state: the
    // IM reports Romaji, and the keyboard keeps Kana.
    fx.setTypingMethodText("Romaji");
    vk->syncState();
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[1]);

    // The Mark page keeps its typing method across a numpad switch too.
    keyboard->switchNumpadMode();
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[2]); // Mark / Setting
    keyboard->switchNumpadMode();
    FCITX_ASSERT(vk->keys().size() == counts[1]);

    // Back to Text: the IM is put back to Kana and the Kana page returns.
    fx.clearActionLog();
    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[3]);
    FCITX_ASSERT(fx.actionLog() == std::vector<std::string>{
                                       actionNameOfAnthyKana});
    ++cases;
}

// ---------------------------------------------------------------------------
// 6. syncState() over the connected keyboard: the typing-method state the IM
// reports switches the layer, the input-mode state does not, and the
// zenkaku state taken from the current IM does not regenerate the keys.
// That last part is the existing behaviour of AnthyKeyboard::syncState() and
// is kept by the connection; it is asserted here so the connection cannot
// change it by accident.
// ---------------------------------------------------------------------------
void checkSyncStatePath(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const std::vector<size_t> counts{oracleKeyCount(source, 0),
                                     oracleKeyCount(source, 4)};

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    FCITX_ASSERT(vk->keys().size() == counts[0]);

    // The IM switched to Kana: syncState() follows it into the Kana page.
    fx.setTypingMethodText("Kana");
    vk->syncState();
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[1]);

    // The IM switched to Katakana: the input mode changes, the layer does
    // not.
    fx.setInputModeText("Katakana");
    vk->syncState();
    FCITX_ASSERT(keyboard->inputMode() == AnthyInputMode::Katakana);
    FCITX_ASSERT(vk->keys().size() == counts[1]);

    // The current IM becomes the hankaku one while the IM still reports
    // Kana: the zenkaku state follows and the keys stay as they are.
    // syncState() has no updateKeys() for the zenkaku state alone; that is
    // the existing behaviour of AnthyKeyboard::syncState() and the
    // connection keeps it.
    fx.instance->setCurrentInputMethod("keyboard-us");
    vk->syncState();
    FCITX_ASSERT(!keyboard->isZenkakuOn());
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[1]);

    // The IM reports Romaji now: syncTypingMethod() regenerates the keys,
    // and the hankaku state selects the Romaji page, as the built-in arrays
    // do.
    fx.setTypingMethodText("Romaji");
    vk->syncState();
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    FCITX_ASSERT(vk->keys().size() == counts[0]);

    // Back to the anthy IM: the zenkaku state follows again without
    // regenerating anything, and the Romaji page is the same page for both.
    fx.instance->setCurrentInputMethod("anthy");
    vk->syncState();
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(vk->keys().size() == counts[0]);
    ++cases;
}

// ---------------------------------------------------------------------------
// 7. The real AnthyModeSwitchKey, AnthyNumpadModeSwitchKey and
// ZenkakuHankakuKey click paths: press alone must not switch, the release
// switches layers (and the clicked key is deleted by the switch it
// triggers). The mode and zenkaku switches ask for an input-panel update,
// the numpad switch does not. The Mark layers ignore the zenkaku state, as
// the built-in arrays do.
// ---------------------------------------------------------------------------
void checkRealSwitchClicks(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const std::vector<size_t> counts{oracleKeyCount(source, 0),
                                     oracleKeyCount(source, 2),
                                     oracleKeyCount(source, 3)};

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    FCITX_ASSERT(vk->keys().size() == counts[0]);

    fx.clearUIUpdates();
    pressSwitch(fx, *vk, findByType<AnthyModeSwitchKey>(vk->keys()));
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == counts[0]);
    FCITX_ASSERT(fx.uiUpdates().empty()); // press: no switch, no request
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
    FCITX_ASSERT(vk->keys().size() == counts[1]);
    FCITX_ASSERT(!fx.uiUpdates().empty()); // switchState() requested the update
    FCITX_ASSERT(fx.uiUpdates().front() == UserInterfaceComponent::InputPanel);

    fx.clearUIUpdates();
    pressSwitch(fx, *vk, findByType<AnthyNumpadModeSwitchKey>(vk->keys()));
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Number);
    FCITX_ASSERT(vk->keys().size() == counts[1]);
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Setting);
    FCITX_ASSERT(vk->keys().size() == counts[2]);
    FCITX_ASSERT(fx.uiUpdates().empty()); // no input-panel request here

    fx.clearUIUpdates();
    pressSwitch(fx, *vk, findByType<ZenkakuHankakuKey>(vk->keys()));
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(vk->keys().size() == counts[2]);
    FCITX_ASSERT(fx.uiUpdates().empty());
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(!keyboard->isZenkakuOn());
    // The toggle also moves the current IM to the hankaku one, and the Mark
    // page does not change with the zenkaku state.
    FCITX_ASSERT(fx.instance->currentInputMethod() == hankakuImeName);
    FCITX_ASSERT(vk->keys().size() == counts[2]);
    FCITX_ASSERT(!fx.uiUpdates().empty()); // toggle() requested the update
    pressSwitch(fx, *vk, findByType<ZenkakuHankakuKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(fx.instance->currentInputMethod() == "anthy");
    FCITX_ASSERT(vk->keys().size() == counts[2]);
    ++cases;
}

// ---------------------------------------------------------------------------
// 8. The real AnthyTypingMethodSwitchKey click path: press alone must not
// switch, the release switches the typing method, asks the IM for Kana and
// draws the Kana Setting layer; the second release returns to Romaji.
// ---------------------------------------------------------------------------
void checkRealTypingMethodClick(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const std::vector<size_t> counts{oracleKeyCount(source, 1),
                                     oracleKeyCount(source, 5)};

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    keyboard->switchNumpadMode();
    FCITX_ASSERT(vk->keys().size() == counts[0]);

    fx.clearActionLog();
    fx.clearUIUpdates();
    pressSwitch(fx, *vk, findByType<AnthyTypingMethodSwitchKey>(vk->keys()));
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    FCITX_ASSERT(vk->keys().size() == counts[0]);
    FCITX_ASSERT(fx.actionLog().empty());
    FCITX_ASSERT(fx.uiUpdates().empty());
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == counts[1]);
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 48);
    FCITX_ASSERT(fx.actionLog() ==
                 std::vector<std::string>{actionNameOfAnthyKana});
    FCITX_ASSERT(!fx.uiUpdates().empty());

    pressSwitch(fx, *vk, findByType<AnthyTypingMethodSwitchKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Romaji);
    FCITX_ASSERT(vk->keys().size() == counts[0]);
    ++cases;
}

// ---------------------------------------------------------------------------
// 9. The comma key of the connected keyboard, in the four conditions that
// decide what the application sees. Core's ReservedFirst watcher re-derives
// the raw key from its keycode whenever the current IM's layout differs from
// the group's default layout (Instance::InputState::customXkbState()); a
// virtual key has keycode 0, so the re-derived keysym is None and the
// ReservedLast watcher filters the event. Without that re-derivation the
// keysym reaches the IM unchanged.
//
// A. zenkaku, current IM anthy (no layout) -> no re-derivation, IM does not
//    consume -> the press commits the zenkaku mark.
// B. same, IM consumes -> no commit, nothing forwarded.
// C. hankaku, current IM keyboard-us with the group's default layout "us"
//    (the same layout) -> no re-derivation, IM does not consume -> the press
//    commits the hankaku mark.
// D. hankaku, current IM keyboard-us with the group's default layout "ja"
//    (a different layout) -> re-derived to None and filtered -> no commit,
//    nothing forwarded.
// ---------------------------------------------------------------------------
void checkCommaDispatchConditions(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    auto *engine = fx.engine();
    const KeySym commaSym = Key("comma").sym();

    // The comma key of the adopted Text layer. Its label is the zenkaku
    // mark while zenkaku is on; the key object itself is not replaced by
    // the zenkaku toggle, which does not regenerate the keys in Romaji
    // typing.
    auto *comma = findByLabel(vk.get(), vk->keys(), "\u3001"); // 、
    FCITX_ASSERT(comma);
    FCITX_ASSERT(dynamic_cast<AnthyMarkKey *>(comma));

    // A. No re-derivation, not consumed: the mark is committed.
    engine->consumeSyms.clear();
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->received[0].sym == commaSym);
    FCITX_ASSERT(engine->received[0].code == 0);
    FCITX_ASSERT(engine->accepted.empty());
    FCITX_ASSERT(fx.commits() == std::vector<std::string>{"\u3001"}); // 、
    FCITX_ASSERT(fx.forwards().empty());
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, true);
    FCITX_ASSERT(fx.commits().empty()); // the release never commits
    FCITX_ASSERT(fx.forwards().empty());

    // B. Consumed by the IM: nothing is committed and nothing forwarded.
    engine->consumeSyms = {commaSym};
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->accepted.size() == 1);
    FCITX_ASSERT(fx.commits().empty());
    FCITX_ASSERT(fx.forwards().empty());
    engine->consumeSyms.clear();
    clickKey(fx, *vk, comma, true);

    // C. Hankaku with the same layout: no re-derivation, the hankaku mark
    // is committed.
    fx.setDefaultLayout("us");
    pressSwitch(fx, *vk, findByType<ZenkakuHankakuKey>(vk->keys()));
    releaseSwitch(fx, *vk);
    FCITX_ASSERT(!keyboard->isZenkakuOn());
    FCITX_ASSERT(fx.instance->currentInputMethod() == hankakuImeName);
    FCITX_ASSERT(!strcmp(comma->label(vk.get()), ","));
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->received[0].sym == commaSym);
    FCITX_ASSERT(fx.commits() == std::vector<std::string>{","});
    FCITX_ASSERT(fx.forwards().empty());
    clickKey(fx, *vk, comma, true);

    // D. Hankaku with a different default layout: the raw key is re-derived
    // from keycode 0, so the IM sees the None keysym and Core filters the
    // event. Nothing reaches the application and nothing is committed.
    fx.setDefaultLayout("ja");
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->received[0].sym == 0);
    FCITX_ASSERT(fx.commits().empty());
    FCITX_ASSERT(fx.forwards().empty());
    clickKey(fx, *vk, comma, true);
    FCITX_ASSERT(fx.commits().empty());
    FCITX_ASSERT(fx.forwards().empty());
    ++cases;
}

// ---------------------------------------------------------------------------
// 10. AnthyKanaKey label while a candidate list is shown: the keys whose
// isNumberKey is set (the corrected codes 17/18/19 of the ja.json kana row)
// show their number label only while the IM has attached a candidate list.
// ---------------------------------------------------------------------------
void checkKanaCandidateLabels(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 48);
    FCITX_ASSERT(!vk->isSelectingCandidates());

    struct Case {
        const char *label;
        const char *number;
        uint32_t code;
    };
    const std::vector<Case> cases2{
        {"\u3086", "8", 17}, // ゆ
        {"\u3088", "9", 18}, // よ
        {"\u308f", "0", 19}, // わ
    };
    std::vector<VirtualKey *> keys;
    for (const auto &item : cases2) {
        auto *key = findByLabel(vk.get(), vk->keys(), item.label);
        FCITX_ASSERT(key && dynamic_cast<AnthyKanaKey *>(key));
        keys.push_back(key);
    }

    fx.engine()->withCandidates = true;
    for (size_t i = 0; i < cases2.size(); ++i) {
        fx.engine()->clearObservations();
        clickKey(fx, *vk, keys[i], false);
        FCITX_ASSERT(vk->isSelectingCandidates());
        // The key that carries the candidate-selection number is the one
        // with the corrected code, not a key that only looks alike.
        FCITX_ASSERT(!fx.engine()->received.empty());
        FCITX_ASSERT(fx.engine()->received[0].code == cases2[i].code);
        FCITX_ASSERT(fx.engine()->received[0].sym == Key(cases2[i].number).sym());
        FCITX_ASSERT(!strcmp(keys[i]->label(vk.get()), cases2[i].number));
        // Every press is paired with its release: VirtualKeyboard::click()
        // keeps the pressed key as pushingKey_, and an unpaired press would
        // make the next click release that key instead of its own.
        fx.engine()->clearObservations();
        clickKey(fx, *vk, keys[i], true);
        FCITX_ASSERT(!vk->pushingKey());
    }
    fx.engine()->withCandidates = false;
    fx.engine()->clearObservations();
    clickKey(fx, *vk, keys[0], false);
    FCITX_ASSERT(!vk->isSelectingCandidates());
    clickKey(fx, *vk, keys[0], true);
    for (const auto &item : cases2) {
        auto *key = findByLabel(vk.get(), vk->keys(), item.label);
        FCITX_ASSERT(key && !strcmp(key->label(vk.get()), item.label));
    }
    ++cases;
}

// ---------------------------------------------------------------------------
// 11. AnthyKanaNumPadKey dispatch by candidate state: without a candidate
// list the press commits the number and the IM sees no key event at all;
// while a candidate list is shown, press and release go to the IM as number
// key events (keycode 0) and nothing is committed.
// ---------------------------------------------------------------------------
void checkKanaNumPadDispatch(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(countType<AnthyKanaNumPadKey>(vk->keys()) == 10);

    auto *numPad = findByType<AnthyKanaNumPadKey>(vk->keys());
    FCITX_ASSERT(!strcmp(numPad->label(vk.get()), "7"));

    fx.engine()->withCandidates = false;
    fx.clearCommits();
    fx.engine()->clearObservations();
    clickKey(fx, *vk, numPad, false);
    FCITX_ASSERT(fx.engine()->received.empty());
    FCITX_ASSERT(fx.commits() == std::vector<std::string>{"7"});
    FCITX_ASSERT(fx.forwards().empty());
    fx.clearCommits();
    clickKey(fx, *vk, numPad, true);
    FCITX_ASSERT(fx.engine()->received.empty());
    FCITX_ASSERT(fx.commits().empty());

    // The candidate state is something the IM puts the keyboard into by
    // answering a key, so one kana key press first attaches the list; from
    // there the numpad key's press and release go to the IM as number key
    // events (keycode 0) and nothing is committed.
    fx.engine()->withCandidates = true;
    auto *kana = findByType<AnthyKanaKey>(vk->keys());
    fx.clearCommits();
    fx.engine()->clearObservations();
    clickKey(fx, *vk, kana, false);
    clickKey(fx, *vk, kana, true);
    FCITX_ASSERT(vk->isSelectingCandidates());

    fx.clearCommits();
    fx.engine()->clearObservations();
    clickKey(fx, *vk, numPad, false);
    FCITX_ASSERT(vk->isSelectingCandidates());
    FCITX_ASSERT(fx.engine()->received.size() == 1);
    FCITX_ASSERT(fx.engine()->received[0].sym == Key("7").sym());
    FCITX_ASSERT(fx.engine()->received[0].code == 0);
    FCITX_ASSERT(!fx.engine()->received[0].release);
    FCITX_ASSERT(fx.commits().empty());
    FCITX_ASSERT(fx.forwards().empty());
    fx.engine()->clearObservations();
    clickKey(fx, *vk, numPad, true);
    FCITX_ASSERT(fx.engine()->received.size() == 1);
    FCITX_ASSERT(fx.engine()->received[0].release);
    FCITX_ASSERT(fx.commits().empty());
    fx.engine()->withCandidates = false;
    ++cases;
}

// ---------------------------------------------------------------------------
// 12. One lookup per keyboard object: a keyboard built without any layout
// file keeps the built-in arrays after a file appears, and does not retry
// on every state switch. A new keyboard does see the new file.
// ---------------------------------------------------------------------------
void checkNoRetryAfterMissingLookup(Fixture &fx) {
    fx.clearLayouts();
    auto vk = fx.keyboard();
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));

    fx.write(fx.userLayout(), fixtureLayout());
    fx.anthy(*vk)->updateKeys();
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
    expectNoFixtureLayer(*vk); // no fixture marker at all
    fx.anthy(*vk)->switchNumpadMode();
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
    fx.anthy(*vk)->switchMode(vk.get());
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u300c")); // 「

    auto fresh = fx.keyboard();
    expectFixtureLayer(*fresh, 0);
    ++cases;
}

// ---------------------------------------------------------------------------
// 13. Invalid syntax, invalid metadata and the metadata shape the Anthy
// policy rejects (a ModeSwitchKey block) all fall back to the built-in
// arrays, and the state stays as requested.
// ---------------------------------------------------------------------------
void checkInvalidData(Fixture &fx) {
    const std::vector<std::string> invalid{
        "not JSON",
        "[]",
        "[{\"Keyboard\":{\"label\":\"JP\",\"numberOfLayers\":6,"
        "\"layerOffset\":[1,2,3,4,5,6]}}," + fixtureRow(0, "l", "") + "," +
            fixtureRow(1, "l", "") + "," + fixtureRow(2, "l", "") + "," +
            fixtureRow(3, "l", "") + "," + fixtureRow(4, "l", "") + "," +
            fixtureRow(5, "l", "") + "]",
        // numberOfLayers does not match layerOffset.
        "[{\"Keyboard\":{\"label\":\"JP\",\"languageCode\":\"ja\","
        "\"numberOfLayers\":4,\"layerOffset\":[1,2,3,4,5,6]}}," +
            fixtureRow(0, "l", "") + "," + fixtureRow(1, "l", "") + "," +
            fixtureRow(2, "l", "") + "," + fixtureRow(3, "l", "") + "," +
            fixtureRow(4, "l", "") + "," + fixtureRow(5, "l", "") + "]",
        // A ModeSwitchKey metadata block is outside the Anthy shape.
        fixtureLayout({}, "l", true),
    };
    for (const auto &text : invalid) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        auto vk = fx.keyboard();
        auto *keyboard = fx.anthy(*vk);
        FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
        FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(), "l0"));
        keyboard->switchMode(vk.get());
        FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
        FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u300c")); // 「
        keyboard->switchMode(vk.get());
        FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
    }
    ++cases;
}

// ---------------------------------------------------------------------------
// 14. Classes and arguments Anthy must not adopt: another language's keys,
// the generic ModeSwitchKey, CustomModeSwitchKey, a class name that is not
// one of the loader's classes, and a case variant of an allowed name. The
// layer falls back to its built-in array; the next valid layer still loads
// from JSON.
// ---------------------------------------------------------------------------
void checkDisallowedKeyClasses(Fixture &fx) {
    const std::vector<std::string> bad{
        "PinyinModeSwitchKey", "PinyinNumPadKey", "ChewingNumberKey",
        "ChewingNumPadKey",    "CustomModeSwitchKey", "ModeSwitchKey",
        "UnknownKey",           "normalkey", "Normalkey", "MARKKEY",
    };
    for (const auto &badClass : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), fixtureLayout({{0, badClass}}));
        auto vk = fx.keyboard();
        auto *keyboard = fx.anthy(*vk);
        // Layer 0 falls back to the built-in Romaji array; the state stays
        // as requested.
        FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));
        FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(), "l0"));
        FCITX_ASSERT(keyboard->numpadMode() == AnthyNumpadMode::Number);
        // Layer 1 is unaffected.
        keyboard->switchNumpadMode();
        expectFixtureLayer(*vk, 1);
    }
    ++cases;
}

// ---------------------------------------------------------------------------
// 15. Only one layer is broken (an unknown class in the Mark / Number
// layer): that page falls back to its own built-in array while the mode and
// numpad states stay as requested, and the next valid layer resumes JSON.
// ---------------------------------------------------------------------------
void checkMarkOnlyFallbackThenRecovery(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), fixtureLayout({{2, "PinyinModeSwitchKey"}}));
    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    expectFixtureLayer(*vk, 0);

    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Mark);
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u300c")); // built-in Mark
    FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(), "l2"));

    keyboard->switchNumpadMode();
    expectFixtureLayer(*vk, 3);

    keyboard->switchNumpadMode();
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "\u300c"));
    FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(), "l2"));

    keyboard->switchMode(vk.get());
    FCITX_ASSERT(keyboard->mode() == AnthyKeyboardMode::Text);
    expectFixtureLayer(*vk, 0);
    ++cases;
}

// ---------------------------------------------------------------------------
// 16. The snapshot is read once: an adopted keyboard keeps using the parsed
// document, so rewriting the file under it and then removing it changes
// nothing for that object.
// ---------------------------------------------------------------------------
void checkSnapshotNotReloaded(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), fixtureLayout());
    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    expectFixtureLayer(*vk, 0);

    fx.write(fx.userLayout(), fixtureLayout({}, "v"));
    keyboard->switchNumpadMode();
    expectFixtureLayer(*vk, 1);
    keyboard->switchMode(vk.get());
    expectFixtureLayer(*vk, 3);
    keyboard->switchMode(vk.get());
    keyboard->switchNumpadMode();
    keyboard->switchTypingMethod(vk.get());
    expectFixtureLayer(*vk, 4);
    for (size_t layer = 0; layer < layerCount; ++layer) {
        FCITX_ASSERT(!hasLabel(vk.get(), vk->keys(),
                               ("v" + std::to_string(layer)).c_str()));
    }

    std::error_code ignored;
    std::filesystem::remove(fx.userLayout(), ignored);
    keyboard->switchTypingMethod(vk.get());
    keyboard->switchNumpadMode();
    expectFixtureLayer(*vk, 1);
    ++cases;
}

// ---------------------------------------------------------------------------
// 17. The IM named "anthy" selects the Anthy keyboard through the real
// selection path, with its own label and language code.
// ---------------------------------------------------------------------------
void checkAnthyImSelection(Fixture &fx) {
    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    FCITX_ASSERT(!strcmp(keyboard->label(), "JP"));
    FCITX_ASSERT(keyboard->languageCode() == "ja");
    FCITX_ASSERT(vk->languageCode() == "ja");
    ++cases;
}

// ---------------------------------------------------------------------------
// 18. Ownership and destruction order: each layer switch replaces the whole
// key vector and destroys the previous keys before the JSON snapshot they
// borrow labels from, and destroying the keyboard after several layer
// switches must not touch a destroyed key. ~AnthyKeyboard clears keys_
// before loader_ is destroyed. Run under ASan/UBSan this exercises the
// order. The labels are not read here: the keys of a standalone
// AnthyKeyboard are only identified by the layer's own key count.
// ---------------------------------------------------------------------------
void checkOwnershipDestructionOrder(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const std::vector<size_t> counts{oracleKeyCount(source, 0),
                                     oracleKeyCount(source, 1),
                                     oracleKeyCount(source, 2),
                                     oracleKeyCount(source, 3)};
    {
        AnthyKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.keys().size() == counts[0]);
        keyboard.switchNumpadMode(); // old Text keys destroyed before the owner
        FCITX_ASSERT(keyboard.keys().size() == counts[1]);
        // Romaji typing: switchMode() needs no VirtualKeyboard here, it does
        // not touch the argument in this state.
        keyboard.switchMode(nullptr);
        FCITX_ASSERT(keyboard.mode() == AnthyKeyboardMode::Mark);
        FCITX_ASSERT(keyboard.keys().size() == counts[3]);
        keyboard.switchNumpadMode();
        FCITX_ASSERT(keyboard.keys().size() == counts[2]);
    } // ~AnthyKeyboard clears keys_ before destroying loader_
    ++cases;
}

// ---------------------------------------------------------------------------
// 19. The fetch and layer work of the real data file must complete quickly;
// a blocking read is bounded by alarm(5) and abnormal termination is a
// failure, never a success.
// ---------------------------------------------------------------------------
void checkRealDataBounded(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = oracleKeyCount(source, 0);
    const size_t settingCount = oracleKeyCount(source, 1);
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        AnthyKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.keys().size() == textCount);
        keyboard.switchNumpadMode();
        FCITX_ASSERT(keyboard.keys().size() == settingCount);
        // _exit(): the inherited Core allocations are not reported as leaks.
        _exit(0);
    }
    int status = 0;
    FCITX_ASSERT(waitpid(pid, &status, 0) == pid);
    FCITX_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    ++cases;
}

// ---------------------------------------------------------------------------
// 20. Kana typing with the hankaku state draws the Romaji page, as the
// built-in arrays do, and the Kana page returns with zenkaku. The toggle
// also moves the current IM to the hankaku one and back.
// ---------------------------------------------------------------------------
void checkHankakuKanaDrawsRomajiPage(Fixture &fx) {
    const std::string source = jaPath();
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t romajiCount = oracleKeyCount(source, 0);
    const size_t kanaCount = oracleKeyCount(source, 4);

    auto vk = fx.keyboard();
    auto *keyboard = fx.anthy(*vk);
    FCITX_ASSERT(vk->keys().size() == romajiCount);

    keyboard->switchTypingMethod(vk.get());
    FCITX_ASSERT(keyboard->typingMethod() == AnthyTypingMethod::Kana);
    FCITX_ASSERT(vk->keys().size() == kanaCount);
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 48);

    keyboard->toggleZenkakuHankaku(vk.get());
    FCITX_ASSERT(!keyboard->isZenkakuOn());
    FCITX_ASSERT(fx.instance->currentInputMethod() == hankakuImeName);
    FCITX_ASSERT(vk->keys().size() == romajiCount);
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 0);
    FCITX_ASSERT(hasLabel(vk.get(), vk->keys(), "q"));

    keyboard->toggleZenkakuHankaku(vk.get());
    FCITX_ASSERT(keyboard->isZenkakuOn());
    FCITX_ASSERT(fx.instance->currentInputMethod() == "anthy");
    FCITX_ASSERT(vk->keys().size() == kanaCount);
    FCITX_ASSERT(countType<AnthyKanaKey>(vk->keys()) == 48);
    ++cases;
}

} // namespace

int main() {
    Fixture fx;
    checkBuiltinFallback(fx);
    checkFixtureLayerMapping(fx);
    checkRealDataAdoption(fx);
    checkInputModeSelectsNoLayer(fx);
    checkMarkKeepsTypingMethod(fx);
    checkSyncStatePath(fx);
    checkRealSwitchClicks(fx);
    checkRealTypingMethodClick(fx);
    checkCommaDispatchConditions(fx);
    checkKanaCandidateLabels(fx);
    checkKanaNumPadDispatch(fx);
    checkNoRetryAfterMissingLookup(fx);
    checkInvalidData(fx);
    checkDisallowedKeyClasses(fx);
    checkMarkOnlyFallbackThenRecovery(fx);
    checkSnapshotNotReloaded(fx);
    checkAnthyImSelection(fx);
    checkOwnershipDestructionOrder(fx);
    checkRealDataBounded(fx);
    checkHankakuKanaDrawsRomajiPage(fx);
    std::cout << "testkeyboardanthy: " << cases << " cases passed"
              << std::endl;
    return 0;
}
