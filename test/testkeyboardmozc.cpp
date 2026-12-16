/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The Mozc keyboard: selection, state synchronization and key delivery.
 *
 * Headless, and deliberately without the real Mozc add-on: the input method
 * named "mozc" here is a test engine that records what the UI delivers.
 * What the real Mozc makes of those keys is a runtime question, checked
 * separately; this file only proves that the UI selects and keeps the Mozc
 * keyboard and sends ordinary key events for it.
 *
 * Covered: the "mozc" IM name selects MozcKeyboard through the real
 * selection path, syncState() keeps that selection instead of falling back
 * to keyboard-us, no Anthy UserInterfaceManager action is queried or
 * activated, the label of a key and the key that reaches the engine agree
 * (including Shift and the mark keys, which reach a non-V4 engine as a
 * key event through Core's VirtualKeyboardEvent fallback), the key set
 * carries no mode-switch key for the features this keyboard does not
 * implement, the rows are four equal-width lines with no trailing break, the
 * Anthy ja.json is not adopted for Mozc, switching to
 * another language group and back restores the Mozc keyboard, and a new
 * input context or a focus cycle keeps the Mozc selection.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardmozc.h"
#include <fcitx/action.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>
#include <fcitx/userinterfacemanager.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace filesystem = std::filesystem;

namespace {

// The Anthy action names the Mozc keyboard must never touch.
const std::vector<std::string> anthyActionNames = {
    "anthy-typing-method", "anthy-input-mode",
    "anthy-typing-method-romaji", "anthy-typing-method-kana",
    "anthy-input-mode-hiragana", "anthy-input-mode-katakana",
    "anthy-input-mode-half-katakana",
};

struct Observations {
    std::vector<std::string> engineKeys;
    std::vector<std::string> forwards;
    std::vector<std::string> commits;
    std::vector<std::string> actionActivations;
    std::vector<std::string> actionQueries;
    bool consume = false;
    void clear() {
        engineKeys.clear();
        forwards.clear();
        commits.clear();
        actionActivations.clear();
        actionQueries.clear();
    }
};

class SpyAction : public Action {
public:
    SpyAction(Observations &observations, std::string name)
        : observations_(observations), name_(std::move(name)) {}
    std::string shortText(InputContext *) const override {
        observations_.actionQueries.push_back(name_);
        return name_;
    }
    std::string longText(InputContext *) const override {
        observations_.actionQueries.push_back(name_);
        return "Kana";
    }
    std::string icon(InputContext *) const override { return {}; }
    void activate(InputContext *) override {
        observations_.actionActivations.push_back(name_);
    }

private:
    Observations &observations_;
    std::string name_;
};

class TestEngine : public InputMethodEngine {
public:
    explicit TestEngine(Observations &observations) : observations_(observations) {}
    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        observations_.engineKeys.push_back(
            event.key().toString() + (event.isRelease() ? ":release" : ":press"));
        // A real Mozc consumes the keys it handles; the same here, so the
        // UI-side fallbacks can be told apart from the engine's own commit.
        if (observations_.consume && !event.key().isModifier()) {
            event.filterAndAccept();
        }
    }

private:
    Observations &observations_;
};

class TestFactory : public AddonFactory {
public:
    explicit TestFactory(Observations &observations) : observations_(observations) {}
    AddonInstance *create(AddonManager *) override { return new TestEngine(observations_); }

private:
    Observations &observations_;
};

class TestContext : public InputContext {
public:
    TestContext(InputContextManager &manager, Observations &observations)
        : InputContext(manager), observations_(observations) { created(); }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "mozc-keyboard-test"; }
    void commitStringImpl(const std::string &text) override {
        observations_.commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        observations_.forwards.push_back(event.rawKey().toString());
    }
    void updatePreeditImpl() override {}

private:
    Observations &observations_;
};

class Fixture {
public:
    Fixture() : factory(observations), registry{{"mozc-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) == environment.data());
        write(environment.data() + "/addon/mozc-test.conf",
              "[Addon]\nName=Mozc test\nType=StaticLibrary\nLibrary=mozc-test\n"
              "Category=InputMethod\nOnDemand=True\n");
        for (const auto *name : {"keyboard-us", "mozc"}) {
            write(environment.data() + "/inputmethod/" + name + ".conf",
                  std::string("[InputMethod]\nName=") + name + "\nLangCode=ja\nAddon=mozc-test\n");
        }
        char program[] = "testkeyboardmozc";
        char disable[] = "--disable=all";
        char enable[] = "--enable=mozc-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        FCITX_ASSERT(instance->inputMethodManager().entry("mozc"));
        // Every Anthy action name is available, so a Mozc path that asked
        // for one would get an answer and be observed here.
        for (const auto &name : anthyActionNames) {
            auto action = std::make_unique<SpyAction>(observations, name);
            FCITX_ASSERT(action->registerAction(name, &instance->userInterfaceManager()));
            spies_.push_back(std::move(action));
        }
        context = std::make_unique<TestContext>(instance->inputContextManager(), observations);
        second = std::make_unique<TestContext>(instance->inputContextManager(), observations);
        pango.reset(pango_context_new());
        group("Mozc", {"keyboard-us", "mozc"});
        group("UsOnly", {"keyboard-us"});
        select("Mozc");
        context->focusIn();
        instance->setCurrentInputMethod("mozc");
    }
    ~Fixture() {
        for (const auto &action : spies_) {
            instance->userInterfaceManager().unregisterAction(action.get());
        }
    }
    void write(const std::string &path, const std::string &text) {
        FCITX_ASSERT(path.compare(0, environment.root.size() + 1, environment.root + "/") == 0);
        filesystem::create_directories(filesystem::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(text.data(), text.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    void group(const std::string &name, std::initializer_list<const char *> names) {
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup(name);
        InputMethodGroup value(name);
        value.setDefaultLayout("us");
        for (const auto *item : names) value.inputMethodList().emplace_back(item);
        if (value.inputMethodList().size() > 1)
            value.setDefaultInputMethod(value.inputMethodList()[1].name());
        manager.setGroup(std::move(value));
    }
    void select(const std::string &name) { instance->inputMethodManager().setCurrentGroup(name); }
    std::unique_ptr<VirtualKeyboard> keyboard(InputContext *which) {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(), pango.get());
        result->setInputContext(which);
        return result;
    }
    /// The standard Anthy layout file, installed where AnthyKeyboard looks
    /// for it, to prove the Mozc keyboard does not adopt it.
    void installAnthyLayout() {
        std::ifstream file(VIRTUALKEYBOARDUI_KEYBOARDS_DIR "virtualkeyboardui-ja.json",
                           std::ios::binary);
        FCITX_ASSERT(file.is_open());
        std::ostringstream contents;
        contents << file.rdbuf();
        FCITX_ASSERT(!file.bad());
        write(environment.data() + "/virtualkeyboardui/virtualkeyboardui-ja.json",
              contents.str());
    }
    /// Puts every key outside the clickable area except this one, so a click
    /// at (10, 10) reaches exactly it.
    void place(VirtualKeyboard &vk, VirtualKey *key) {
        for (auto &other : vk.keys()) other->setRegion(-1000, -1000);
        key->setRegion(0, 0);
    }
    void click(VirtualKeyboard &vk, VirtualKey *key) {
        place(vk, key);
        FCITX_ASSERT(vk.click(context.get(), 10, 10, false));
        FCITX_ASSERT(vk.click(context.get(), 10, 10, true));
    }
    VirtualKey *byLabel(VirtualKeyboard &vk, const std::string &text) {
        for (auto &key : vk.keys()) {
            if (text == key->label(&vk)) return key.get();
        }
        FCITX_ASSERT(false);
        return nullptr;
    }
    template <typename T>
    T *byType(VirtualKeyboard &vk) {
        for (auto &key : vk.keys()) {
            if (auto *typed = dynamic_cast<T *>(key.get())) return typed;
        }
        FCITX_ASSERT(false);
        return nullptr;
    }
    KeyboardTestEnvironment environment; // Outlives Core and its cached paths.
    Observations observations;
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::vector<std::unique_ptr<SpyAction>> spies_;
    std::unique_ptr<TestContext> context;
    std::unique_ptr<TestContext> second;
    GObjectUniquePtr<PangoContext> pango;
};

/// The keys this keyboard must not offer: the mode and toggle switches of
/// the keyboards that do have input-method state to switch.
bool hasModeSwitchKey(VirtualKeyboard &vk) {
    for (const auto &key : vk.keys()) {
        if (dynamic_cast<SwitchKey *>(key.get())) return true;
        if (dynamic_cast<ToggleKey *>(key.get()) && !dynamic_cast<ShiftToggleKey *>(key.get()))
            return true;
    }
    return false;
}

} // namespace

int main() {
    Fixture fixture;
    int cases = 0;
    const auto test = [&](const char *name, auto body) {
        fixture.observations.clear();
        fixture.observations.consume = false;
        fixture.select("Mozc");
        fixture.instance->setCurrentInputMethod("mozc");
        body();
        ++cases;
        std::cout << "case " << name << " ok" << std::endl;
    };

    // 1. The "mozc" item selects MozcKeyboard and the IM selection follows.
    test("select", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(!vk->keys().empty());
        FCITX_ASSERT(vk->i18nKeyboard()->languageCode() == "ja");
        FCITX_ASSERT(std::string(vk->i18nKeyboard()->label()) == "JP");
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
    });

    // 2. syncState() keeps mozc: a keyboard-us selection is corrected back,
    // and an already-correct state neither changes the IM nor rebuilds keys.
    test("sync-keeps-mozc", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        const auto *keyboard = vk->i18nKeyboard();
        fixture.instance->setCurrentInputMethod("keyboard-us");
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        FCITX_ASSERT(vk->i18nKeyboard() == keyboard);
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        const auto count = vk->keys().size();
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        FCITX_ASSERT(vk->keys().size() == count);
    });

    // 3. No Anthy action is queried or activated, even though every Anthy
    // action name is registered and would answer.
    test("no-anthy-action", [&]() {
        fixture.observations.consume = true;
        auto vk = fixture.keyboard(fixture.context.get());
        for (int i = 0; i < 3; i++) {
            FCITX_ASSERT(!vk->syncState());
        }
        fixture.click(*vk, fixture.byLabel(*vk, "q"));
        fixture.click(*vk, fixture.byLabel(*vk, "a"));
        fixture.click(*vk, fixture.byType<SpaceKey>(*vk));
        fixture.click(*vk, fixture.byLabel(*vk, "Enter"));
        fixture.click(*vk, fixture.byLabel(*vk, "Back"));
        fixture.click(*vk, fixture.byLabel(*vk, "\u3001"));
        FCITX_ASSERT(fixture.observations.actionQueries.empty());
        FCITX_ASSERT(fixture.observations.actionActivations.empty());
    });

    // 4. Label and delivered key agree. The mark keys reach the engine as a
    // key event through Core's VirtualKeyboardEvent fallback, so Mozc can
    // turn "," into "、" itself.
    test("key-delivery", [&]() {
        fixture.observations.consume = true;
        auto vk = fixture.keyboard(fixture.context.get());
        const std::vector<std::pair<std::string, std::string>> expected = {
            {"q", "q"}, {"m", "m"}, {"Enter", "Return"}, {"Back", "BackSpace"},
            {"\u3001", "comma"}, {"\u3002", "period"}, {"\uFF01", "exclam"},
            {"\uFF1F", "question"}, {"\u30FC", "minus"},
        };
        for (const auto &[label, keyName] : expected) {
            fixture.observations.clear();
            fixture.click(*vk, fixture.byLabel(*vk, label));
            const std::vector<std::string> want = {keyName + ":press", keyName + ":release"};
            FCITX_ASSERT(fixture.observations.engineKeys == want);
            // Consumed by the IM: no UI-side commit and no forward.
            FCITX_ASSERT(fixture.observations.commits.empty());
            FCITX_ASSERT(fixture.observations.forwards.empty());
        }
        fixture.observations.clear();
        fixture.click(*vk, fixture.byType<SpaceKey>(*vk));
        const std::vector<std::string> want = {"space:press", "space:release"};
        FCITX_ASSERT(fixture.observations.engineKeys == want);
        FCITX_ASSERT(fixture.observations.commits.empty());
        FCITX_ASSERT(fixture.observations.forwards.empty());
    });

    // 5. An unconsumed mark key still reaches the application: Core's
    // engine fallback commits the label, and the UI adds nothing.
    test("mark-label-fallback", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        const std::vector<std::pair<std::string, std::string>> expected = {
            {"\u3001", "comma"}, {"\u3002", "period"},
        };
        for (const auto &[label, keyName] : expected) {
            fixture.observations.clear();
            fixture.click(*vk, fixture.byLabel(*vk, label));
            const std::vector<std::string> keys = {keyName + ":press", keyName + ":release"};
            FCITX_ASSERT(fixture.observations.engineKeys == keys);
            FCITX_ASSERT(fixture.observations.commits == std::vector<std::string>{label});
            FCITX_ASSERT(fixture.observations.forwards.empty());
        }
    });

    // 6. Shift changes both the label and the delivered key. A letter the IM
    // does not consume follows the ordinary Shift-only text commit; an
    // unshifted letter is forwarded instead.
    test("shift-and-forward", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        fixture.click(*vk, fixture.byLabel(*vk, "\u21E7"));
        FCITX_ASSERT(vk->isShiftOn());
        auto *upper = fixture.byLabel(*vk, "Q");
        FCITX_ASSERT(std::string(upper->label(vk.get())) == "Q");
        fixture.observations.clear();
        fixture.click(*vk, upper);
        // The Shift press and release that wrap the key are part of the
        // existing delivery of every shifted key. Core's KeyEvent normalizes
        // a letter, so the shifted letter arrives as its uppercase keysym
        // without a Shift state: the label and the key still agree.
        const std::vector<std::string> want = {
            "Shift+Shift_R:press", "Q:press", "Shift+Shift_R:release",
            "Shift+Shift_R:press", "Q:release", "Shift+Shift_R:release",
        };
        FCITX_ASSERT(fixture.observations.engineKeys == want);
        FCITX_ASSERT(fixture.observations.commits == std::vector<std::string>{"Q"});
        FCITX_ASSERT(fixture.observations.forwards.empty());
        fixture.click(*vk, fixture.byLabel(*vk, "\u21E7"));
        FCITX_ASSERT(!vk->isShiftOn());

        fixture.observations.clear();
        fixture.click(*vk, fixture.byLabel(*vk, "q"));
        FCITX_ASSERT(fixture.observations.engineKeys ==
                     std::vector<std::string>{"q:press", "q:release"});
        FCITX_ASSERT(fixture.observations.forwards ==
                     std::vector<std::string>{"q", "q"});
        FCITX_ASSERT(fixture.observations.commits.empty());
    });

    // 7. The unimplemented Mozc modes are absent, not shown as inert keys.
    test("no-mode-switch-keys", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!hasModeSwitchKey(*vk));
        FCITX_ASSERT(std::count_if(vk->keys().begin(), vk->keys().end(),
                                   [](const auto &key) {
                                       return dynamic_cast<LanguageSwitchKey *>(key.get());
                                   }) == 1);
    });

    // 8. The Anthy ja.json is not adopted for the Mozc keyboard: the same
    // built-in array is used with the standard file present.
    test("anthy-layout-not-reused", [&]() {
        fixture.installAnthyLayout();
        auto without = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(without->i18nKeyboard()->type() == KeyboardType::Mozc);
        const auto count = without->keys().size();
        FCITX_ASSERT(std::string(without->keys()[0]->label(without.get())) == "q");
        FCITX_ASSERT(!hasModeSwitchKey(*without));
        auto other = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(other->keys().size() == count);
        FCITX_ASSERT(std::string(other->keys()[0]->label(other.get())) == "q");
    });

    // 9. Another language group and back: the Mozc keyboard is restored and
    // keeps selecting mozc.
    test("language-round-trip", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        vk->switchLanguage();
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Us);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "keyboard-us");
        vk->switchLanguage();
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
    });

    // 10. A new input context and a focus cycle keep the Mozc selection.
    test("context-and-focus", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        fixture.context->focusOut();
        FCITX_ASSERT(!vk->syncState());
        fixture.second->focusIn();
        vk->setInputContext(fixture.second.get());
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        fixture.observations.clear();
        fixture.observations.consume = true;
        fixture.context->focusIn();
        vk->setInputContext(fixture.context.get());
        fixture.click(*vk, fixture.byLabel(*vk, "a"));
        FCITX_ASSERT(fixture.observations.engineKeys ==
                     std::vector<std::string>{"a:press", "a:release"});
    });

    // 11. The array is four rows of the same width, and the last row does not
    // end with a line break: VirtualKeyboard::size() would add a fifth, empty
    // row and the window would be one key height too tall.
    test("layout-grid", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        std::vector<unsigned int> rows;
        unsigned int row = 0;
        bool trailingBreak = false;
        for (const auto &key : vk->keys()) {
            row += static_cast<unsigned int>(key->width());
            if (key->newLine()) {
                rows.push_back(row);
                row = 0;
                trailingBreak = true;
            } else {
                trailingBreak = false;
            }
        }
        FCITX_ASSERT(rows == std::vector<unsigned int>{660, 660, 660});
        FCITX_ASSERT(row == 660);
        FCITX_ASSERT(!trailingBreak);
        FCITX_ASSERT(vk->size() == std::make_pair(660u, 200u));
    });

    std::cout << cases << " cases passed" << std::endl;
    return 0;
}
