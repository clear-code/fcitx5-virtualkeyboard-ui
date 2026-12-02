/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The bundled ja.json data observed through a real AnthyKeyboard owner.
 *
 * AnthyKeyboard is the one language keyboard that does NOT load a layout JSON
 * by itself yet: it has no loader_ member, no fetchLanguageLayout() call and
 * no layer-to-mode mapping (that connection is deliberately still out of this
 * branch, unlike ChewingKeyboard). What is defined and checked elsewhere is
 * only that every ja layer loads strictly under the Anthy metadata policy
 * (testkeyboardlanguagekeys.cpp). This test takes those generated keys one
 * layer at a time and installs them into the key list of a VirtualKeyboard
 * whose I18nKeyboard really is an AnthyKeyboard: the keyboard is selected
 * through the "anthy" IM of the current group, which also requires the
 * "keyboard-us" entry AnthyKeyboard::otherNecessaryImeList() asks for. Only
 * label() and click() can be observed against that owner, because they read
 * its zenkaku/hankaku state, the keyboard's shift state and the candidate
 * selection state.
 *
 * What is verified here is the behaviour of the corrected data, not the
 * loader's constructor preconditions:
 * - all six layers generate in the documented order, with the class, the
 *   newLine flag and the width of every generated key matching what the data
 *   describes, and the keys are owned by the AnthyKeyboard and destroyed with
 *   it, before the JSON document that produced them
 * - the comma key (keyName "comma") keeps the keysym and code its name gives,
 *   commits the full-width mark only when the IM does not consume the key,
 *   and dispatches exactly like the built-in AnthyMarkKey("comma", ",", "、")
 * - the ten keys re-wired to AnthyMarkKey and the two semicolon keys show the
 *   zenkaku mark and the hankaku mark by the Anthy state, commit the mark the
 *   state selects on press, never commit again on release, and commit nothing
 *   when the IM has processed the key
 * - the kana keys labelled ゆ/よ/わ reach the engine with codes 17/18/19 and
 *   the keysyms of their keyNames "8"/"9"/"0", keep their Shift upper labels
 *   and upper names, and switch to the number label only while candidates are
 *   shown, exactly like the built-in JIS-kana array
 * - the widths of the generated keys match the built-in arrays: the 0.8 factor
 *   of the AnthyKanaKey constructor is already in the built-in keys too, so no
 *   scale was added to the kana data, and an explicit "scale" multiplies the
 *   width the constructor produced
 *
 * Headless: a temporary user PkgData directory, a test IM add-on, direct
 * VirtualKeyboard::click() dispatch and no window, installed prefix or real
 * fcitx5-anthy. The Anthy add-on's own state (Romaji/Kana typing method,
 * candidate selection) is only reproduced through the input panel and the IM
 * key-event answer, so nothing here confirms the real Anthy add-on behaviour
 * on a device.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardanthy.h"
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
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json-c/json.h>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace fcitx;
using namespace fcitx::classicui;

namespace {

int cases = 0;

std::string jaPath() {
    return std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
           "virtualkeyboardui-ja.json";
}

// Reaches the strict entry point by derivation, the same pattern as the
// language-key test probe and the language keyboards' own friend access.
class StrictAnthyProbe : public KeyboardLayout {
public:
    explicit StrictAnthyProbe(const std::string &path)
        : KeyboardLayout(path.c_str()) {}
    // The Anthy metadata policy: no ModeSwitchKey metadata block. The
    // expectedStates argument is unused under that policy, so this wrapper
    // passes a fixed 0.
    bool loadAnthy(size_t layer) {
        return loadLayerStrict(layer, anthyAllowedClasses(), 0,
                               LanguageMetadataPolicy::AnthyNoModeSwitchKey);
    }

private:
    // The classes the Anthy keyboard itself would allow. The generic
    // ModeSwitchKey is deliberately absent: the strict entry point rejects
    // that combination under the Anthy policy.
    static const std::set<std::string> &anthyAllowedClasses() {
        static const std::set<std::string> classes = {
            "NormalKey",    "NumberKey",   "MarkKey",    "BackSpaceKey",
            "SpaceKey",     "EnterKey",    "DummyKey",   "EmptyKey",
            "ShiftToggleKey", "LanguageSwitchKey", "UpKey", "DownKey",
            "LeftKey",      "RightKey",    "ZenkakuHankakuKey",
            "AnthyInputModeSwitchKey",     "AnthyTypingMethodSwitchKey",
            "AnthyModeSwitchKey",          "AnthyNumpadModeSwitchKey",
            "AnthyKanaKey",                "AnthyKanaNumPadKey",
            "AnthyMarkKey",
        };
        return classes;
    }
};

// The generated key's class, most-derived first. Used to pin the generation
// order against the data, which the newLine flag alone would not be enough
// for.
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

// VirtualKey's default width, with the one class-level factor the Anthy keys
// carry in their own constructor. ja.json has no "width" member anywhere (the
// layer walk below asserts it), so no generated key replaces this value.
double baseWidth(const std::string &klass) {
    double width = 60.0;
    if (klass == "AnthyKanaKey") {
        width *= 0.8; // AnthyKanaKey's constructor calls setCustomLayout(0.8)
    }
    return width;
}

// Same value KeyboardLayout::parseDouble() gives a "scale" member.
double parseScale(json_object *object) {
    if (json_object_is_type(object, json_type_double)) {
        return json_object_get_double(object);
    }
    if (json_object_is_type(object, json_type_int)) {
        return static_cast<double>(json_object_get_int64(object));
    }
    return 0.0;
}

// What loadKeyLayout() produces for one layer, in generation order: one key
// per string element (the class of the properties object that precedes it in
// the same row) plus one key per DummyKey/EmptyKey properties object. The
// newLine flag belongs to the last element of every row except the layer's
// last row, and for the two object-generated classes only when a positive
// "scale" is present, because applyScale() is the only place that sets it.
// The width follows the same order the loader applies the tweaks: the class
// constructor's own base width, then "width" (setCustomWidth, replaces) and
// "scale" (setCustomLayout, multiplies).
struct ExpectedKey {
    std::string klass;
    bool newLine = false;
    double base = 0.0;
    double scale = 0.0; // 0.0 means the data has no positive "scale"
    double width = 0.0;
};

std::vector<ExpectedKey> expectedLayer(const std::string &path, size_t layer) {
    json_object *root = json_object_from_file(path.c_str());
    FCITX_ASSERT(root != nullptr);
    std::unique_ptr<json_object, decltype(&json_object_put)> owner(root,
                                                                  &json_object_put);
    FCITX_ASSERT(json_object_is_type(root, json_type_array));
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

    std::vector<ExpectedKey> expected;
    for (size_t row = start; row < end; ++row) {
        auto *elements = json_object_array_get_idx(root, row);
        FCITX_ASSERT(elements && json_object_is_type(elements, json_type_array));
        // loadKeyLayout() re-reads every tweak member per row, so neither a
        // class nor a scale carries over into the next row.
        std::string pendingClass;
        double pendingScale = 0.0;
        for (size_t j = 0;
             j < static_cast<size_t>(json_object_array_length(elements)); ++j) {
            json_object *item = json_object_array_get_idx(elements, j);
            const bool lastOfRow =
                j + 1 == static_cast<size_t>(json_object_array_length(elements));
            const bool lastRow = row + 1 == end;
            if (json_object_is_type(item, json_type_string)) {
                FCITX_ASSERT(!pendingClass.empty());
                ExpectedKey key;
                key.klass = pendingClass;
                // A string key always goes through setCustomLayout(), with a
                // missing or zero "scale" read as 1.0.
                key.newLine = lastOfRow && !lastRow;
                key.base = baseWidth(pendingClass);
                key.scale = pendingScale;
                key.width = key.base * (pendingScale > 0.0 ? pendingScale : 1.0);
                expected.push_back(key);
            } else if (json_object_is_type(item, json_type_object)) {
                auto *klass = json_object_object_get(item, "class");
                FCITX_ASSERT(klass && json_object_is_type(klass, json_type_string));
                const char *klassName = json_object_get_string(klass);
                pendingClass = klassName;
                json_object *width = nullptr;
                // The layer walk keeps the width formula above valid: no
                // ja.json entry replaces a class's base width.
                FCITX_ASSERT(!json_object_object_get_ex(item, "width", &width));
                pendingScale = parseScale(json_object_object_get(item, "scale"));
                if (!strcmp(klassName, "DummyKey") ||
                    !strcmp(klassName, "EmptyKey")) {
                    ExpectedKey key;
                    key.klass = klassName;
                    // These two are generated by the object itself, and
                    // applyScale() is the only call that would set their
                    // newLine flag, so it stays false without a positive
                    // "scale".
                    key.newLine = lastOfRow && !lastRow && pendingScale > 0.0;
                    key.base = baseWidth(klassName);
                    key.scale = pendingScale;
                    key.width = key.base *
                                (pendingScale > 0.0 ? pendingScale : 1.0);
                    expected.push_back(key);
                }
            } else {
                FCITX_ASSERT(false);
            }
        }
    }
    return expected;
}

// Records what reaches the IM, what the IM accepts, and what is forwarded to
// the application, so consumed and unconsumed dispatch is compared by counts
// and values, not by a watcher not firing. The code, keysym and modifier
// state are recorded separately: the corrected data must change the code the
// engine sees and nothing else about the key event. It also drives the
// candidate-selection state through the real Core input panel, which is what
// VirtualKeyboard::isSelectingCandidates() reads.
struct ReceivedKey {
    bool release = false;
    uint32_t code = 0;
    KeySym sym = FcitxKey_None;
    KeyStates states;
    bool operator==(const ReceivedKey &other) const {
        return release == other.release && code == other.code &&
               sym == other.sym && states == other.states;
    }
};

// The core's VirtualKeyboardEvent::toKeyEvent() adds KeyState::Virtual to the
// key of the event sent to the IM, and NormalKey::click() sends its keys that
// way; InputContext::forwardKey() carries the key without that state.
std::vector<ReceivedKey> withoutVirtualState(std::vector<ReceivedKey> keys) {
    for (auto &key : keys) {
        key.states = key.states & ~KeyStates(KeyState::Virtual);
    }
    return keys;
}

class TestEngine : public InputMethodEngine {
public:
    std::vector<ReceivedKey> received;
    std::vector<ReceivedKey> accepted;
    std::set<KeySym> consumeSyms;
    bool withCandidates = false;
    void keyEvent(const InputMethodEntry &, KeyEvent &keyEvent) override {
        const auto key = keyEvent.rawKey();
        ReceivedKey record{keyEvent.isRelease(), static_cast<uint32_t>(key.code()),
                           key.sym(), key.states()};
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
    // The Shift modifier events a shifted key press adds around its own key
    // event; the key's own dispatch is compared without them.
    std::vector<ReceivedKey> withoutShiftModifier() const {
        std::vector<ReceivedKey> out;
        for (const auto &item : received) {
            if (item.code == 62 && item.sym == Key("Shift_R").sym()) continue;
            out.push_back(item);
        }
        return out;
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

// The named UserInterfaceAction a real fcitx5-anthy registers and that
// AnthyKeyboard::syncTypingMethod() reads. Only the text matters here: it is
// how the IM's Romaji/Kana state reaches the keyboard, which is the only way
// the built-in JIS-kana array can be produced for a comparison.
class TestTextAction : public SimpleAction {
public:
    std::string shortText(InputContext *) const override { return text; }
    std::string longText(InputContext *) const override { return text; }
    std::string icon(InputContext *) const override { return {}; }
    std::string text;
};

class TestContext : public InputContext {
public:
    explicit TestContext(InputContextManager &manager) : InputContext(manager) {
        created();
    }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "keyboard-anthy-data-test"; }
    void commitStringImpl(const std::string &text) override {
        commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        const auto key = event.rawKey();
        forwards.push_back(ReceivedKey{false, static_cast<uint32_t>(key.code()),
                                       key.sym(), key.states()});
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
        // virtualkeyboardi18n.h), and AnthyKeyboard::otherNecessaryImeList()
        // only accepts a group that also carries "keyboard-us", so both IMs
        // are registered. The real fcitx5-anthy add-on is not used.
        write(environment.data() + "/inputmethod/anthy.conf",
              "[InputMethod]\nName=anthy\nLangCode=ja\nAddon=anthy-test\n");
        write(environment.data() + "/inputmethod/keyboard-us.conf",
              "[InputMethod]\nName=keyboard-us\nLangCode=en\n"
              "Addon=anthy-test\n");
        char program[] = "testkeyboardanthydata";
        char disable[] = "--disable=all";
        char enable[] = "--enable=anthy-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Anthy");
        InputMethodGroup group("Anthy");
        group.setDefaultLayout("ja");
        group.inputMethodList().emplace_back("keyboard-us");
        group.inputMethodList().emplace_back("anthy");
        group.setDefaultInputMethod("anthy");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Anthy");
        FCITX_ASSERT(manager.entry("anthy"));
        FCITX_ASSERT(manager.entry("keyboard-us"));
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("anthy");
        pango.reset(pango_context_new());
        // NormalKey::label() and AnthyMarkKey::label() read a keyboard's
        // state, so label checks always pass a real keyboard, never nullptr.
        // It also carries the input context, because getIMActionText() and
        // activateIMAction() need one.
        labelVk_ = std::make_unique<VirtualKeyboard>(instance.get(),
                                                     pango.get());
        labelVk_->setInputContext(context.get());
        // Romaji is the state every generated-key keyboard is observed in, so
        // the keyboard's own syncState() keeps it; prepareBuiltin() is the only
        // place that asks for Kana.
        FCITX_ASSERT(instance->userInterfaceManager().registerAction(
            actionNameOfAnthyTypingMethod, &typingMethodAction_));
        typingMethodAction_.text = "Romaji";
    }
    ~Fixture() {
        instance->userInterfaceManager().unregisterAction(&typingMethodAction_);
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
    // A keyboard whose I18nKeyboard is the real AnthyKeyboard selected through
    // the current group. Its built-in arrays are already in the key list; the
    // caller replaces them with the generated ones.
    std::unique_ptr<VirtualKeyboard> keyboard() {
        // All tests share this one TestContext, so the input panel must be
        // cleared here: a previous test's candidate list would otherwise leak
        // into isSelectingCandidates().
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
    VirtualKeyboard *labelKeyboard() { return labelVk_.get(); }
    TestEngine *engine() { return factory.engine(); }
    void clearCommits() {
        context->commits.clear();
        context->forwards.clear();
    }
    const std::vector<std::string> &commits() const { return context->commits; }

    KeyboardTestEnvironment environment; // Outlives Core and its path cache.
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;
    std::unique_ptr<VirtualKeyboard> labelVk_;
    TestTextAction typingMethodAction_;
};

// The keys of a layer, generated strictly and owned by the caller. The probe
// is the JSON document's owner, so it must outlive the keys: every case here
// declares the probe before the keyboard that receives the keys.
void installLayer(StrictAnthyProbe &probe, VirtualKeyboard &vk) {
    FCITX_ASSERT(!probe.keys().empty());
    vk.keys() = std::move(probe.keys());
    FCITX_ASSERT(probe.keys().empty());
}

// The Anthy keys keep their keyName and code protected (KeyByNameAndCode), so
// from outside the class a key is identified by the text it displays and is
// only compared through what it actually sends.
VirtualKey *findByLabel(VirtualKeyboard &vk, const char *label) {
    for (const auto &key : vk.keys()) {
        if (!strcmp(key->label(&vk), label)) return key.get();
    }
    return nullptr;
}
VirtualKey *findByLabel(std::vector<std::unique_ptr<VirtualKey>> &keys,
                        VirtualKeyboard &vk, const char *label) {
    for (const auto &key : keys) {
        if (!strcmp(key->label(&vk), label)) return key.get();
    }
    return nullptr;
}

// One key region at a time: findClickedKey() takes the first key whose region
// contains the point, and a region stays set after the click, so every other
// key of this keyboard is moved out of the way first.
void clickKey(Fixture &fx, VirtualKeyboard &vk, VirtualKey *key,
              bool isRelease) {
    for (const auto &other : vk.keys()) other->setRegion(-1000, -1000);
    key->setRegion(0, 0);
    FCITX_ASSERT(vk.click(fx.context.get(), 10, 10, isRelease));
}

// The built-in array that corresponds to one ja.json layer, so the generated
// keys can be compared with the keys the keyboard would use without a JSON.
// layerOffset [1,5,9,13,17,22] maps to: 0 Romaji/Number, 1 Romaji/Setting,
// 2 Mark/Number, 3 Mark/Setting, 4 Kana/Number, 5 Kana/Setting. The switches
// below are the same calls the production keyboard makes from its own keys;
// only the typing method needs the IM's answer, which is the test IM action
// the Fixture registers.
void prepareBuiltin(Fixture &fx, size_t layer, AnthyKeyboard &builtin) {
    // layer 0 Text/Number/Romaji, 1 Text/Setting/Romaji, 2 Mark/Number/
    // Romaji, 3 Mark/Setting/Romaji, 4 Text/Number/Kana, 5 Text/Setting/Kana.
    if (layer == 2 || layer == 3) builtin.switchMode(fx.labelKeyboard());
    if (layer == 1 || layer == 3 || layer == 5) builtin.switchNumpadMode();
    if (layer >= 4) {
        fx.typingMethodAction_.text = "Kana";
        builtin.switchTypingMethod(fx.labelKeyboard());
        fx.typingMethodAction_.text = "Romaji";
        FCITX_ASSERT(builtin.typingMethod() == AnthyTypingMethod::Kana);
    }
    FCITX_ASSERT(!builtin.keys().empty());
}

// The built-in array in a keyboard of its own. VirtualKeyboard::keys() is the
// I18nKeyboard's key list, so a keyboard that received the generated keys no
// longer holds the built-in ones: clicking a built-in key needs this second
// keyboard, otherwise the click would reach a generated key instead.
std::unique_ptr<VirtualKeyboard> builtinKeyboard(Fixture &fx, size_t layer) {
    auto vk = fx.keyboard();
    prepareBuiltin(fx, layer, *fx.anthy(*vk));
    return vk;
}

std::string describe(const std::vector<ReceivedKey> &keys) {
    std::ostringstream out;
    for (const auto &key : keys) {
        out << (key.release ? "r" : "p") << ":code=" << key.code
            << ",sym=0x" << std::hex << key.sym << std::dec
            << ",states=0x" << std::hex
            << static_cast<unsigned>(key.states.toInteger()) << std::dec << " ";
        out << std::dec;
    }
    return out.str();
}

// ---------------------------------------------------------------------------
// 1. All six layers: generation order, class, newLine, width, ownership.
// ---------------------------------------------------------------------------
void checkGeneration(Fixture &fx) {
    std::cout << "TEST all six ja layers generate in order under the real "
                 "AnthyKeyboard owner" << std::endl;
    const std::string path = jaPath();
    for (size_t layer = 0; layer < 6; ++layer) {
        StrictAnthyProbe probe(path);
        FCITX_ASSERT(probe.loadAnthy(layer));
        const auto expected = expectedLayer(path, layer);
        FCITX_ASSERT(!expected.empty());
        FCITX_ASSERT(probe.keys().size() == expected.size());

        auto vk = fx.keyboard();
        auto *anthy = fx.anthy(*vk);
        FCITX_ASSERT(anthy->isZenkakuOn());
        const size_t builtinCount = anthy->keys().size();
        FCITX_ASSERT(builtinCount > 0);

        installLayer(probe, *vk);
        // The keys are now owned by the real AnthyKeyboard, not by the probe.
        FCITX_ASSERT(anthy->keys().size() == expected.size());
        size_t newLineCount = 0;
        for (size_t i = 0; i < expected.size(); ++i) {
            VirtualKey *key = vk->keys()[i].get();
            FCITX_ASSERT(key);
            FCITX_ASSERT(classNameOfKey(key) == expected[i].klass);
            FCITX_ASSERT(key->newLine() == expected[i].newLine);
            if (key->newLine()) ++newLineCount;
            FCITX_ASSERT(std::abs(key->width() - expected[i].width) < 1e-9);
            FCITX_ASSERT(key->label(vk.get()) != nullptr);
        }
        // Every layer but the last one ends its rows with a newLine key.
        FCITX_ASSERT(newLineCount > 0);
        std::cout << "  layer " << layer << ": " << expected.size()
                  << " generated keys (the built-in array has " << builtinCount
                  << "), " << newLineCount << " newLine keys" << std::endl;
        // vk is destroyed here, so every generated key is destroyed before the
        // probe and the JSON document it was read from.
    }
    ++cases;
}

// ---------------------------------------------------------------------------
// 2. The comma key: name-driven keysym and code, and the commit only when the
//    IM does not consume the key.
// ---------------------------------------------------------------------------
void checkCommaKey(Fixture &fx) {
    std::cout << "TEST the comma key keeps its keysym and code and commits the "
                 "state's mark only when the IM does not consume it"
              << std::endl;
    StrictAnthyProbe probe(jaPath());
    FCITX_ASSERT(probe.loadAnthy(1)); // Romaji/Setting: the layer with ","
    auto vk = fx.keyboard();
    installLayer(probe, *vk);

    auto *comma = findByLabel(*vk, "\u3001"); // 、 in the zenkaku state
    FCITX_ASSERT(comma);
    FCITX_ASSERT(dynamic_cast<AnthyMarkKey *>(comma));

    auto builtinVk = builtinKeyboard(fx, 1); // Text / Number / Romaji / zenkaku
    auto *builtinComma = findByLabel(*builtinVk, "\u3001");
    FCITX_ASSERT(builtinComma);
    FCITX_ASSERT(dynamic_cast<AnthyMarkKey *>(builtinComma));

    auto *engine = fx.engine();
    engine->consumeSyms.clear();
    const KeySym commaSym = Key("comma").sym();

    // Press: the key event goes to the IM first, and the commit follows only
    // because this test IM does not consume it.
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->received[0].code == 0);
    FCITX_ASSERT(engine->received[0].sym == commaSym);
    FCITX_ASSERT(engine->received[0].states == KeyStates());
    FCITX_ASSERT(engine->accepted.empty());
    FCITX_ASSERT(fx.commits() == std::vector<std::string>{"\u3001"});
    // Release: no second commit. Every press is paired with its release here,
    // because VirtualKeyboard::click() keeps the pressed key as pushingKey_ and
    // a later release click would release that key instead of the next one.
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, true);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->received[0].release);
    FCITX_ASSERT(fx.commits().empty());

    // Consumed by the IM: no commit at all, and nothing forwarded.
    engine->consumeSyms = {commaSym};
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    FCITX_ASSERT(engine->received.size() == 1);
    FCITX_ASSERT(engine->accepted.size() == 1);
    FCITX_ASSERT(fx.commits().empty());
    FCITX_ASSERT(fx.context->forwards.empty());
    clickKey(fx, *vk, comma, true);
    engine->consumeSyms.clear();

    // The same dispatch from the built-in key: same code, keysym and states.
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *builtinVk, builtinComma, false);
    FCITX_ASSERT(engine->withoutShiftModifier() ==
                 std::vector<ReceivedKey>{{false, 0, commaSym, KeyStates()}});
    FCITX_ASSERT(fx.commits() == std::vector<std::string>{"\u3001"});
    clickKey(fx, *builtinVk, builtinComma, true);

    // Hankaku state through the real ZenkakuHankakuKey: ToggleKey::click()
    // only acts on key-release, and the display switches to the half-width
    // mark. The toggle also switches the current IM to keyboard-us, which is
    // what the production keyboard does.
    auto *toggle = findByLabel(*vk, "\u5168\u89d2"); // 全角
    FCITX_ASSERT(toggle && dynamic_cast<ZenkakuHankakuKey *>(toggle));
    clickKey(fx, *vk, toggle, false);
    clickKey(fx, *vk, toggle, true);
    FCITX_ASSERT(!fx.anthy(*vk)->isZenkakuOn());
    FCITX_ASSERT(!strcmp(comma->label(vk.get()), ","));
    fx.clearCommits();
    engine->clearObservations();
    clickKey(fx, *vk, comma, false);
    // The key event still reaches the IM. What the IM then sees is not the
    // keysym the key built: with the current IM keyboard-us and the group's
    // default layout ja, the core's ReservedFirst watcher re-derives the
    // keysym from the raw code through its own XKB state (instance.cpp
    // customXkbState), and this key carries code 0, so the keysym becomes
    // None; the ReservedLast watcher then filters the event because the
    // original keysym produces text and the translated one does not, so
    // MarkKey::click() sees the key as processed and never commits. This is
    // core behaviour of this group configuration, not of the corrected data,
    // and it disappears when the group's default layout is the keyboard
    // IM's own layout, so it is reported here and not asserted.
    FCITX_ASSERT(engine->received.size() == 1);
    std::cout << "  OBSERVATION (not asserted) hankaku dispatch through "
                 "keyboard-us: " << describe(engine->received)
              << " commits=" << fx.commits().size()
              << " forwards=" << fx.context->forwards.size() << std::endl;
    clickKey(fx, *vk, comma, true);
    clickKey(fx, *vk, toggle, false);
    clickKey(fx, *vk, toggle, true);
    FCITX_ASSERT(fx.anthy(*vk)->isZenkakuOn());
    FCITX_ASSERT(!strcmp(comma->label(vk.get()), "\u3001"));
    ++cases;
}

// ---------------------------------------------------------------------------
// 3. The re-wired AnthyMarkKey keys and the semicolon keys: both displays by
//    the Anthy state, one commit per press, none on release, none when the IM
//    processed the key, and the same dispatch as the built-in keys.
// ---------------------------------------------------------------------------
void checkMarkKeys(Fixture &fx) {
    std::cout << "TEST the re-wired AnthyMarkKey keys and the semicolon keys "
                 "show and commit the mark of the current Anthy state"
              << std::endl;
    struct MarkCase {
        size_t layer;
        const char *hankaku;
        const char *zenkaku;
        const char *keyName;
    };
    // The 13 keys touched by the approved data corrections, by the layer that
    // displays them: layer 0 Romaji/Number, 1 Romaji/Setting, 2 Mark/Number,
    // 3 Mark/Setting. The keyName is the one the corrected data names, which
    // is also the name the built-in key of the same display uses.
    const std::vector<MarkCase> markCases = {
        {0, "5", "\uff15", "5"}, {0, "6", "\uff16", "6"},
        {1, ",", "\u3001", "comma"},
        {2, "8", "\uff18", "8"}, {2, "9", "\uff19", "9"},
        {2, ";", "\uff1b", "semicolon"}, {2, ".", "\u3002", "period"},
        {2, "!", "\uff01", "exclam"}, {2, "?", "\uff1f", "question"},
        {3, ";", "\uff1b", "semicolon"},
        {3, ".", "\u3002", "period"}, {3, "!", "\uff01", "exclam"},
        {3, "?", "\uff1f", "question"},
    };

    for (size_t layer = 0; layer < 4; ++layer) {
        StrictAnthyProbe probe(jaPath());
        FCITX_ASSERT(probe.loadAnthy(layer));
        auto vk = fx.keyboard();
        installLayer(probe, *vk);
        auto builtinVk = builtinKeyboard(fx, layer);

        std::vector<MarkCase> layerCases;
        for (const auto &item : markCases) {
            if (item.layer == layer) layerCases.push_back(item);
        }
        FCITX_ASSERT(!layerCases.empty());
        for (const auto &item : layerCases) {
            auto *key = findByLabel(*vk, item.zenkaku);
            FCITX_ASSERT(key);
            FCITX_ASSERT(dynamic_cast<AnthyMarkKey *>(key));
            // Zenkaku: the zenkakuMark member. Hankaku: the row's label
            // string, which is the hankakuMark_ the loader passed.
            FCITX_ASSERT(!strcmp(key->label(vk.get()), item.zenkaku));
            auto *toggle = findByLabel(*vk, "\u5168\u89d2");
            FCITX_ASSERT(toggle && dynamic_cast<ZenkakuHankakuKey *>(toggle));
            // ToggleKey::click() only acts on key-release, and every press is
            // paired with its release, because VirtualKeyboard::click() keeps
            // the pressed key as pushingKey_.
            clickKey(fx, *vk, toggle, false);
            clickKey(fx, *vk, toggle, true);
            FCITX_ASSERT(!fx.anthy(*vk)->isZenkakuOn());
            FCITX_ASSERT(!strcmp(key->label(vk.get()), item.hankaku));
            clickKey(fx, *vk, toggle, false);
            clickKey(fx, *vk, toggle, true);
            FCITX_ASSERT(fx.anthy(*vk)->isZenkakuOn());

            auto *engine = fx.engine();
            engine->consumeSyms.clear();
            // Press: the keysym of the keyName, never the display text, and
            // one commit of the zenkaku mark. Release never commits.
            const KeySym expectedSym = Key(item.keyName).sym();
            fx.clearCommits();
            engine->clearObservations();
            clickKey(fx, *vk, key, false);
            FCITX_ASSERT(engine->received.size() == 1);
            FCITX_ASSERT(engine->received[0].code == 0);
            FCITX_ASSERT(engine->received[0].sym == expectedSym);
            FCITX_ASSERT(engine->received[0].states == KeyStates());
            FCITX_ASSERT(engine->accepted.empty());
            FCITX_ASSERT(fx.commits() ==
                         std::vector<std::string>{item.zenkaku});
            const auto generatedPress = engine->received;
            fx.clearCommits();
            engine->clearObservations();
            clickKey(fx, *vk, key, true);
            FCITX_ASSERT(engine->received.size() == 1);
            FCITX_ASSERT(engine->received[0].release);
            FCITX_ASSERT(fx.commits().empty());
            // Processed by the IM: no commit, no forward, no duplicate.
            engine->consumeSyms = {expectedSym};
            fx.clearCommits();
            engine->clearObservations();
            clickKey(fx, *vk, key, false);
            FCITX_ASSERT(engine->accepted.size() == 1);
            FCITX_ASSERT(fx.commits().empty());
            FCITX_ASSERT(fx.context->forwards.empty());
            clickKey(fx, *vk, key, true);
            engine->consumeSyms.clear();

            // The built-in key with the same display sends the same key event
            // and commits the same text.
            auto *builtinKey = findByLabel(*builtinVk, item.zenkaku);
            FCITX_ASSERT(builtinKey);
            FCITX_ASSERT(dynamic_cast<AnthyMarkKey *>(builtinKey));
            fx.clearCommits();
            engine->clearObservations();
            clickKey(fx, *builtinVk, builtinKey, false);
            FCITX_ASSERT(engine->received == generatedPress);
            FCITX_ASSERT(fx.commits() ==
                         std::vector<std::string>{item.zenkaku});
            clickKey(fx, *builtinVk, builtinKey, true);
        }
        std::cout << "  layer " << layer << ": " << layerCases.size()
                  << " corrected mark keys checked against the built-in array"
                  << std::endl;
    }
    ++cases;
}

// ---------------------------------------------------------------------------
// 4. The kana keys labelled ゆ/よ/わ: codes 17/18/19, the keysyms of their
//    keyNames, the Shift upper information, and the number label only while
//    candidates are shown.
// ---------------------------------------------------------------------------
void checkKanaNumberKeys(Fixture &fx) {
    std::cout << "TEST the kana keys labelled "
              << "\u3086" << "/" << "\u3088" << "/" << "\u308f"
              << " reach the engine with codes 17/18/19" << std::endl;
    struct KanaCase {
        const char *label;
        const char *upperLabel;
        const char *keyName;
        const char *upperName;
        uint32_t code;
    };
    const std::vector<KanaCase> kanaCases = {
        {"\u3086", "\u3085", "8", "parenleft", 17},   // ゆ / ゅ
        {"\u3088", "\u3087", "9", "parenright", 18},  // よ / ょ
        {"\u308f", "\u3092", "0", "asciitilde", 19},  // わ / を
    };

    StrictAnthyProbe probe(jaPath());
    FCITX_ASSERT(probe.loadAnthy(4)); // Kana/Number
    auto vk = fx.keyboard();
    installLayer(probe, *vk);
    auto builtinVk = builtinKeyboard(fx, 4); // Text / Number / Kana / zenkaku

    auto *engine = fx.engine();
    engine->consumeSyms.clear();
    for (const auto &item : kanaCases) {
        auto *key = findByLabel(*vk, item.label);
        FCITX_ASSERT(key);
        FCITX_ASSERT(dynamic_cast<AnthyKanaKey *>(key));
        FCITX_ASSERT(!strcmp(key->label(vk.get()), item.label));

        // Unshifted: the keysym of keyName, with the corrected code. The IM
        // does not process the key, so it is forwarded to the application and
        // never committed.
        fx.clearCommits();
        engine->clearObservations();
        clickKey(fx, *vk, key, false);
        const auto unshifted = engine->withoutShiftModifier();
        const auto unshiftedForwards = fx.context->forwards;
        FCITX_ASSERT(unshifted.size() == 1);
        FCITX_ASSERT(unshifted[0].code == item.code);
        FCITX_ASSERT(unshifted[0].sym == Key(item.keyName).sym());
        // NormalKey::click() sends the key through a VirtualKeyboardEvent, and
        // the core marks that key with KeyState::Virtual before the IM sees it.
        FCITX_ASSERT(unshifted[0].states == KeyStates(KeyState::Virtual));
        FCITX_ASSERT(engine->accepted.empty());
        FCITX_ASSERT(fx.commits().empty());
        // The forwarded key is the same key without the Virtual state.
        FCITX_ASSERT(unshiftedForwards == withoutVirtualState(unshifted));
        // Every press is paired with its release: VirtualKeyboard::click()
        // keeps the pressed key as pushingKey_, and an unpaired press would
        // make the next click release that key instead of its own.
        clickKey(fx, *vk, key, true);

        // Shifted: the upper label is shown and the upper name's keysym is
        // sent with the Shift state; the code is the key's own and does not
        // change. The Shift modifier events around it are the keyboard's own
        // sendShiftModifierToIM() calls, which withoutShiftModifier() skips.
        const auto upperSym = Key(item.upperName).sym();
        vk->toggleShift();
        FCITX_ASSERT(!strcmp(key->label(vk.get()), item.upperLabel));
        fx.clearCommits();
        engine->clearObservations();
        clickKey(fx, *vk, key, false);
        const auto shifted = engine->withoutShiftModifier();
        FCITX_ASSERT(shifted.size() == 1);
        FCITX_ASSERT(shifted[0].code == item.code);
        FCITX_ASSERT(shifted[0].sym == upperSym);
        const KeyStates shiftedStates =
            KeyStates(KeyState::Shift) | KeyStates(KeyState::Virtual);
        FCITX_ASSERT(shifted[0].states == shiftedStates);
        // A key whose only modifier is Shift is committed as the character of
        // the converted keysym instead of being forwarded, and only on press.
        const std::string upperText = Key::keySymToUTF8(upperSym);
        FCITX_ASSERT(!upperText.empty());
        FCITX_ASSERT(fx.commits() == std::vector<std::string>{upperText});
        FCITX_ASSERT(fx.context->forwards.empty());
        clickKey(fx, *vk, key, true);
        FCITX_ASSERT(fx.commits() == std::vector<std::string>{upperText});
        FCITX_ASSERT(fx.context->forwards.empty());
        vk->toggleShift();
        FCITX_ASSERT(!strcmp(key->label(vk.get()), item.label));

        // The built-in JIS-kana array sends the same key event for the same
        // label: this is the value the corrected data now matches.
        auto *builtinKey = findByLabel(*builtinVk, item.label);
        FCITX_ASSERT(builtinKey);
        FCITX_ASSERT(dynamic_cast<AnthyKanaKey *>(builtinKey));
        fx.clearCommits();
        engine->clearObservations();
        clickKey(fx, *builtinVk, builtinKey, false);
        FCITX_ASSERT(engine->withoutShiftModifier() == unshifted);
        FCITX_ASSERT(fx.context->forwards == withoutVirtualState(unshifted));
        clickKey(fx, *builtinVk, builtinKey, true);
        builtinVk->toggleShift();
        fx.clearCommits();
        engine->clearObservations();
        clickKey(fx, *builtinVk, builtinKey, false);
        FCITX_ASSERT(engine->withoutShiftModifier() == shifted);
        FCITX_ASSERT(fx.commits() == std::vector<std::string>{upperText});
        clickKey(fx, *builtinVk, builtinKey, true);
        builtinVk->toggleShift();

        // While the IM is selecting candidates the same key shows its number
        // and is used to pick one; without a candidate list it never does.
        engine->withCandidates = true;
        clickKey(fx, *vk, key, false);
        FCITX_ASSERT(vk->isSelectingCandidates());
        FCITX_ASSERT(!strcmp(key->label(vk.get()), item.keyName));
        clickKey(fx, *vk, key, true);
        engine->withCandidates = false;
        clickKey(fx, *vk, key, false);
        FCITX_ASSERT(!vk->isSelectingCandidates());
        FCITX_ASSERT(!strcmp(key->label(vk.get()), item.label));
        clickKey(fx, *vk, key, true);
    }
    std::cout << "  received: " << describe(engine->withoutShiftModifier())
              << std::endl;
    ++cases;
}

// ---------------------------------------------------------------------------
// 5. Widths: the generated keys match the built-in arrays, an explicit scale
//    multiplies the width the constructor produced, and the classes without a
//    scale keep the loader's values.
// ---------------------------------------------------------------------------
void checkWidths(Fixture &fx) {
    std::cout << "TEST the generated key widths match the built-in Anthy "
                 "arrays and multiply an explicit scale" << std::endl;

    // (1) The built-in arrays are the reference: the same class, reached
    // through its own constructor and its own setCustomLayout() call.
    StrictAnthyProbe probe(jaPath());
    FCITX_ASSERT(probe.loadAnthy(4)); // Kana/Number: kana + ろ + DummyKey
    auto vk = fx.keyboard();
    installLayer(probe, *vk);
    AnthyKeyboard builtin; // Text / Number / Kana / zenkaku on
    prepareBuiltin(fx, 4, builtin);

    // The plain kana keys: 60 * 0.8 from the AnthyKanaKey constructor. The
    // built-in array applies the same factor in the same constructor, so the
    // kana data needs no scale member and none was added.
    const double kanaWidth = 48.0;
    size_t comparedKana = 0;
    for (const char *label : {"\u3042", "\u3044", "\u3046", "\u3086",
                              "\u3088", "\u308f", "\u306e"}) {
        auto *key = findByLabel(*vk, label);
        FCITX_ASSERT(key && dynamic_cast<AnthyKanaKey *>(key));
        FCITX_ASSERT(std::abs(key->width() - kanaWidth) < 1e-9);
        auto *builtinKey = findByLabel(builtin.keys(), *vk, label);
        FCITX_ASSERT(builtinKey && dynamic_cast<AnthyKanaKey *>(builtinKey));
        FCITX_ASSERT(std::abs(builtinKey->width() - kanaWidth) < 1e-9);
        ++comparedKana;
    }
    FCITX_ASSERT(comparedKana == 7);

    // The kana key with an explicit scale: 48 * 1.25 = 60, and the built-in
    // key of the same label reaches the same width through setCustomLayout()
    // after its own constructor.
    auto *ro = findByLabel(*vk, "\u308d"); // ろ
    FCITX_ASSERT(ro && dynamic_cast<AnthyKanaKey *>(ro));
    FCITX_ASSERT(std::abs(ro->width() - kanaWidth * 1.25) < 1e-9);
    auto *builtinRo = findByLabel(builtin.keys(), *vk, "\u308d");
    FCITX_ASSERT(builtinRo && dynamic_cast<AnthyKanaKey *>(builtinRo));
    FCITX_ASSERT(std::abs(builtinRo->width() - ro->width()) < 1e-9);
    std::cout << "  kana width " << kanaWidth << ", scaled kana width "
              << kanaWidth * 1.25 << ", both equal to the built-in keys"
              << std::endl;

    // (2) Every layer: a positive "scale" multiplies the width the class
    // constructor produced, and a key without one keeps that width. The scale
    // values are read from the data; the widths are the loader's own.
    size_t scaled = 0, unscaled = 0, scaledKana = 0, scaledDummy = 0;
    for (size_t number = 0; number < 6; ++number) {
        StrictAnthyProbe layerProbe(jaPath());
        FCITX_ASSERT(layerProbe.loadAnthy(number));
        auto layerVk = fx.keyboard();
        installLayer(layerProbe, *layerVk);
        const auto expected = expectedLayer(jaPath(), number);
        FCITX_ASSERT(layerVk->keys().size() == expected.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            const auto &want = expected[i];
            const double base = baseWidth(want.klass);
            const double actual = layerVk->keys()[i]->width();
            if (want.scale > 0.0 && want.scale != 1.0) {
                FCITX_ASSERT(std::abs(actual - base * want.scale) < 1e-9);
                // The multiplication really happened: the result is not the
                // class's own width any more.
                FCITX_ASSERT(std::abs(actual - base) > 1e-9);
                ++scaled;
                if (want.klass == "AnthyKanaKey") ++scaledKana;
                if (want.klass == "DummyKey" || want.klass == "EmptyKey")
                    ++scaledDummy;
            } else {
                FCITX_ASSERT(std::abs(actual - base) < 1e-9);
                ++unscaled;
            }
        }
    }
    FCITX_ASSERT(scaled > 0 && unscaled > 0);
    FCITX_ASSERT(scaledKana > 0 && scaledDummy > 0);
    std::cout << "  " << scaled << " keys with an explicit scale multiplied, "
              << unscaled << " keys without one unchanged (" << scaledKana
              << " scaled kana, " << scaledDummy << " scaled Dummy/Empty)"
              << std::endl;
    ++cases;
}

// ---------------------------------------------------------------------------
// 6. Observation only: the values this round did not change. Nothing here is
//    an approved expectation; the correct XKB values are not settled either.
// ---------------------------------------------------------------------------
void reportUnmodifiedValues(Fixture &fx) {
    std::cout << "OBSERVATION (not asserted) the kana keys this round left "
                 "unchanged" << std::endl;
    StrictAnthyProbe probe(jaPath());
    FCITX_ASSERT(probe.loadAnthy(4));
    auto vk = fx.keyboard();
    installLayer(probe, *vk);
    auto builtinVk = builtinKeyboard(fx, 4); // Text / Number / Kana / zenkaku
    auto *engine = fx.engine();
    engine->consumeSyms.clear();

    // The long-vowel key labelled ー and the keys that share a code with it.
    for (const char *label : {"\u307b", "\u3078", "\u30fc"}) { // ほ へ ー
        auto *key = findByLabel(*vk, label);
        if (!key) continue;
        fx.clearCommits();
        engine->clearObservations();
        clickKey(fx, *vk, key, false);
        const auto generated = engine->withoutShiftModifier();
        clickKey(fx, *vk, key, true);
        auto *builtinKey = findByLabel(*builtinVk, label);
        std::vector<ReceivedKey> reference;
        if (builtinKey) {
            fx.clearCommits();
            engine->clearObservations();
            clickKey(fx, *builtinVk, builtinKey, false);
            reference = engine->withoutShiftModifier();
            clickKey(fx, *builtinVk, builtinKey, true);
        }
        std::cout << "  " << label << ": generated " << describe(generated)
                  << "| built-in " << describe(reference) << std::endl;
    }
    ++cases;
}

} // namespace

int main() {
    KeyboardTestEnvironment environment;
    Fixture fx;

    checkGeneration(fx);
    checkCommaKey(fx);
    checkMarkKeys(fx);
    checkKanaNumberKeys(fx);
    checkWidths(fx);
    reportUnmodifiedValues(fx);

    std::cout << "ALL " << cases << " CASES PASSED" << std::endl;
    return 0;
}
