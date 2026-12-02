/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "testkeyboardenvironment.h"
#include "virtualkeyboardanthy.h"
#include "virtualkeygeneral.h"
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

namespace {
struct KeyRecord {
    Key orig, raw, key;
    bool release;
};
struct VirtualRecord {
    Key key;
    std::string text;
    bool release, accepted;
};
struct Observations {
    std::vector<KeyRecord> engine, normalPre, normalPost;
    std::vector<VirtualRecord> virtualPre, virtualPost, v4;
    std::vector<KeyRecord> consumed;
    std::vector<std::string> order;
    bool consume = false;
    bool acceptV4 = false;
    bool commitV4 = false;
} observed;

KeyRecord record(KeyEvent &event) {
    return {event.origKey(), event.rawKey(), event.key(), event.isRelease()};
}
VirtualRecord record(VirtualKeyboardEvent &event) {
    const auto converted = event.toKeyEvent();
    FCITX_ASSERT(converted);
    return {event.key(), event.text(), converted->isRelease(), event.accepted()};
}
class TestEngine : public InputMethodEngine {
public:
    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        observed.engine.push_back(record(event));
        observed.order.push_back("engine");
        if (observed.consume && !event.key().isModifier()) {
            observed.consumed.push_back(record(event));
            event.filterAndAccept();
        }
    }
};
class V4Engine : public InputMethodEngineV4 {
public:
    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        observed.engine.push_back(record(event));
    }
    void virtualKeyboardEventImpl(const InputMethodEntry &,
                                  VirtualKeyboardEvent &event) override {
        observed.order.push_back("v4");
        observed.v4.push_back(record(event));
        if (observed.acceptV4) event.accept();
        if (observed.commitV4 && !record(event).release) {
            event.inputContext()->commitString("v4-own");
        }
        // Deliberately no fallback: the UI must not invent one for V4.
    }
};
class TestFactory : public AddonFactory {
public:
    AddonInstance *create(AddonManager *) override { return new TestEngine; }
};
class V4Factory : public AddonFactory {
public:
    AddonInstance *create(AddonManager *) override { return new V4Engine; }
};
class TestContext : public InputContext {
public:
    explicit TestContext(InputContextManager &manager) : InputContext(manager) { created(); }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "symbol-delivery-test"; }
    void commitStringImpl(const std::string &text) override {
        commits.push_back(text);
        observed.order.push_back("commit");
    }
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        forwards.push_back(event.rawKey());
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void updatePreeditImpl() override {}
    std::vector<std::string> commits;
    std::vector<Key> forwards;
};

class Fixture {
public:
    Fixture() : registry{{"symbol-test", &factory}, {"v4-test", &v4Factory}} {
        for (const auto *addon : {"symbol-test", "v4-test"}) {
            write("addon/" + std::string(addon) + ".conf",
                  "[Addon]\nName=Test\nType=StaticLibrary\nLibrary=" +
                  std::string(addon) + "\nCategory=InputMethod\nOnDemand=True\n");
        }
        for (const auto *im : {"anthy", "keyboard-us", "v4"}) {
            write("inputmethod/" + std::string(im) + ".conf",
                  "[InputMethod]\nName=Test\nLangCode=en\nAddon=" +
                  std::string(std::string(im) == "v4" ? "v4-test" : "symbol-test") + "\n");
        }
        char program[] = "testkeyboardsymboldelivery";
        char disable[] = "--disable=all";
        char enable[] = "--enable=symbol-test,v4-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        group("jp");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("anthy");
        pango.reset(pango_context_new());
        keyboard = std::make_unique<VirtualKeyboard>(instance.get(), pango.get());
        keyboard->setInputContext(context.get());
        FCITX_ASSERT(keyboard->i18nKeyboard<AnthyKeyboard>());
        watch(EventType::InputContextKeyEvent, EventWatcherPhase::PreInputMethod, [](Event &event) {
            observed.normalPre.push_back(record(static_cast<KeyEvent &>(event)));
            observed.order.push_back("normal-pre");
        });
        watch(EventType::InputContextKeyEvent, EventWatcherPhase::PostInputMethod, [](Event &event) {
            observed.normalPost.push_back(record(static_cast<KeyEvent &>(event)));
            observed.order.push_back("normal-post");
        });
        watch(EventType::InputContextVirtualKeyboardEvent, EventWatcherPhase::PreInputMethod, [](Event &event) {
            observed.virtualPre.push_back(record(static_cast<VirtualKeyboardEvent &>(event)));
            observed.order.push_back("virtual-pre");
        });
        watch(EventType::InputContextVirtualKeyboardEvent, EventWatcherPhase::PostInputMethod, [](Event &event) {
            observed.virtualPost.push_back(record(static_cast<VirtualKeyboardEvent &>(event)));
            observed.order.push_back("virtual-post");
        });
    }
    ~Fixture() { context->focusOut(); }
    void write(const std::string &relative, const std::string &text) {
        const auto path = std::filesystem::path(environment.data()) / relative;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path);
        file << text;
        FCITX_ASSERT(file.good());
    }
    void group(const std::string &layout, bool empty = false) {
        InputMethodGroup group("Test");
        group.setDefaultLayout(layout);
        if (!empty) {
            for (const auto *im : {"keyboard-us", "anthy", "v4"}) group.inputMethodList().emplace_back(im);
            group.setDefaultInputMethod("anthy");
        }
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Test");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Test");
    }
    void clear() {
        observed = {};
        context->commits.clear();
        context->forwards.clear();
    }
    void click(VirtualKey &key, bool release = false) {
        key.click(keyboard.get(), context.get(), release);
    }
    void pair(VirtualKey &key) { click(key); click(key, true); }
    void watch(EventType type, EventWatcherPhase phase, EventHandler handler) {
        watchers.push_back(instance->watchEvent(type, phase, std::move(handler)));
    }
    KeyboardTestEnvironment environment;
    TestFactory factory;
    V4Factory v4Factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;
    std::unique_ptr<VirtualKeyboard> keyboard;
    std::vector<std::unique_ptr<HandlerTableEntry<EventHandler>>> watchers;
};
int cases = 0;
void checkPair(Fixture &fx, VirtualKey &key, const std::string &text, bool consume) {
    fx.clear();
    observed.consume = consume;
    fx.pair(key);
    FCITX_ASSERT(observed.virtualPre.size() == 2 && observed.virtualPost.size() == 2);
    FCITX_ASSERT(observed.engine.size() == 2);
    FCITX_ASSERT(observed.consumed.size() == (consume ? 2 : 0));
    FCITX_ASSERT(observed.normalPre.empty() && observed.normalPost.empty());
    FCITX_ASSERT(!observed.virtualPre[0].release && observed.virtualPre[1].release);
    FCITX_ASSERT(observed.virtualPre[0].text == text && observed.virtualPre[1].text.empty());
    for (size_t i = 0; i < 2; ++i) {
        FCITX_ASSERT(observed.virtualPost[i].accepted == consume);
        const auto &event = observed.engine[i];
        FCITX_ASSERT(event.release == (i == 1));
        FCITX_ASSERT(event.orig.code() == 0 && event.orig.isVirtual());
        FCITX_ASSERT(event.orig.sym() == observed.virtualPre[i].key.sym());
        FCITX_ASSERT(event.raw.sym() == event.orig.sym() && event.key.sym() == event.orig.normalize().sym());
        FCITX_ASSERT(event.raw.code() == 0 && event.key.code() == 0);
        FCITX_ASSERT(event.raw.states() == event.orig.states());
        FCITX_ASSERT(event.orig.states() == (observed.virtualPre[i].key.states() | KeyState::Virtual));
        FCITX_ASSERT(event.key.states() == event.orig.normalize().states());
    }
    FCITX_ASSERT(fx.context->commits == (consume ? std::vector<std::string>{} : std::vector<std::string>{text}));
    FCITX_ASSERT(fx.context->forwards.empty());
    const std::vector<std::string> unconsumed{"virtual-pre", "engine", "commit", "virtual-post", "virtual-pre", "engine", "virtual-post"};
    const std::vector<std::string> consumed{"virtual-pre", "engine", "virtual-post", "virtual-pre", "engine", "virtual-post"};
    FCITX_ASSERT(observed.order == (consume ? consumed : unconsumed));
    ++cases;
}
} // namespace

int main() {
    Fixture fx;
    // Control: real Core re-derives code0 through ordinary KeyEvent under jp/us.
    fx.instance->setCurrentInputMethod("keyboard-us");
    fx.clear();
    KeyEvent ordinary(fx.context.get(), Key("comma"));
    FCITX_ASSERT(fx.context->keyEvent(ordinary));
    FCITX_ASSERT(observed.engine.size() == 1 && observed.engine[0].raw.sym() == FcitxKey_None);
    FCITX_ASSERT(fx.context->commits.empty());
    ++cases;
    MarkKey comma(",", "comma");
    checkPair(fx, comma, ",", false);
    checkPair(fx, comma, ",", true);
    fx.instance->setCurrentInputMethod("anthy");
    AnthyMarkKey full("comma", ",", "、");
    checkPair(fx, full, "、", false);
    checkPair(fx, full, "、", true);
    NumberKey number("1");
    checkPair(fx, number, "1", false);
    checkPair(fx, number, "1", true);
    fx.clear();
    observed.consume = true;
    fx.click(number);
    observed.consume = false;
    fx.click(number, true);
    FCITX_ASSERT(observed.engine.size() == 2 && observed.consumed.size() == 1);
    FCITX_ASSERT(fx.context->commits.empty() && fx.context->forwards.empty());
    ++cases;
    MarkKey unicode("かな", "あ");
    checkPair(fx, unicode, "かな", false);

    // Dedicated V4 owns both accepted and unaccepted cases; UI adds nothing.
    fx.instance->setCurrentInputMethod("v4");
    for (bool accept : {false, true}) {
        fx.clear();
        observed.acceptV4 = accept;
        fx.pair(comma);
        FCITX_ASSERT(observed.v4.size() == 2 && observed.engine.empty());
        FCITX_ASSERT(observed.v4[0].text == "," && observed.v4[1].text.empty());
        FCITX_ASSERT(!observed.v4[0].release && observed.v4[1].release);
        FCITX_ASSERT(observed.virtualPost.size() == 2 && observed.virtualPost[0].accepted == accept);
        FCITX_ASSERT(observed.normalPre.empty() && observed.normalPost.empty());
        FCITX_ASSERT(fx.context->commits.empty() && fx.context->forwards.empty());
        ++cases;
    }
    fx.clear();
    observed.commitV4 = true;
    fx.pair(comma);
    FCITX_ASSERT(observed.virtualPost.size() == 2 && !observed.virtualPost[0].accepted);
    FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"v4-own"});
    FCITX_ASSERT(fx.context->forwards.empty());
    ++cases;

    // Preserve existing Shift_R injection around each click; only the symbol
    // takes the dedicated path. Use same-layout IM so global mask differences
    // do not obscure what the UI sends.
    fx.instance->setCurrentInputMethod("anthy");
    fx.clear();
    MarkKey shifted("!", "exclam", 0, true);
    fx.pair(shifted);
    FCITX_ASSERT(observed.normalPre.size() == 4 && observed.normalPost.size() == 4);
    FCITX_ASSERT(observed.virtualPre.size() == 2 && observed.engine.size() == 6);
    for (size_t i = 0; i < 4; ++i) {
        const auto &event = observed.normalPre[i];
        FCITX_ASSERT(event.orig.sym() == FcitxKey_Shift_R && event.orig.code() == 62);
        FCITX_ASSERT(event.orig.states() == KeyStates(KeyState::Shift));
        FCITX_ASSERT(event.release == (i % 2 == 1));
    }
    FCITX_ASSERT(observed.virtualPre[0].key.sym() == FcitxKey_exclam);
    FCITX_ASSERT(observed.virtualPre[0].key.states() == KeyStates(KeyState::Shift));
    FCITX_ASSERT(observed.virtualPre[0].text == "!" && observed.virtualPre[1].text.empty());
    FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"!"});
    FCITX_ASSERT(fx.context->forwards.empty());
    FCITX_ASSERT(observed.engine[0].orig.sym() == FcitxKey_Shift_R && observed.engine[1].orig.sym() == FcitxKey_exclam && observed.engine[2].release);
    ++cases;
    fx.instance->setCurrentInputMethod("keyboard-us");
    fx.clear();
    fx.pair(shifted);
    FCITX_ASSERT(observed.virtualPre.size() == 2 && observed.engine.size() == 6);
    FCITX_ASSERT(observed.virtualPre[0].key.states() == KeyStates(KeyState::Shift));
    FCITX_ASSERT(observed.engine[1].orig.sym() == FcitxKey_exclam);
    FCITX_ASSERT(observed.engine[1].raw.states() == (KeyStates(KeyState::Shift) | KeyState::Virtual));
    FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"!"});
    FCITX_ASSERT(fx.context->forwards.empty());
    std::cout << "jp/keyboard-us Shift injection: orig=" << observed.engine[0].orig.toString()
              << " raw=" << observed.engine[0].raw.toString() << " key=" << observed.engine[0].key.toString() << '\n';
    ++cases;
    fx.instance->setCurrentInputMethod("anthy");

    // Exclusions go through the existing ordinary event path, including its
    // historical label fallback; only eligibility, not that policy, changes.
    for (const auto *name : {"CTRL_comma", "ALT_comma", "SUPER_comma", "SHIFT_CTRL_comma", "Return", "Delete", "Up", "None", "not-a-key", "\x01", "\x7f", "\xc2\x85", "\xed\xa0\x80", "\xf4\x90\x80\x80"}) {
        fx.clear();
        MarkKey excluded("legacy", name);
        fx.pair(excluded);
        FCITX_ASSERT(observed.virtualPre.empty() && observed.virtualPost.empty());
        FCITX_ASSERT(observed.normalPre.size() == 2 && observed.engine.size() == 2);
        FCITX_ASSERT(observed.engine[0].orig.sym() == Key(name).sym());
        FCITX_ASSERT(observed.engine[0].orig.states() == Key(name).states());
        FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"legacy"});
        FCITX_ASSERT(fx.context->forwards.empty());
        ++cases;
    }
    for (const auto *name : {"CTRL_1", "ALT_1", "SUPER_1", "Return", "None"}) {
        fx.clear();
        NumberKey excluded(name);
        fx.pair(excluded);
        FCITX_ASSERT(observed.virtualPre.empty() && observed.normalPre.size() == 2);
        FCITX_ASSERT(fx.context->commits == std::vector<std::string>{name});
        ++cases;
    }
    for (const auto *name : {"comma", ""}) {
        fx.clear();
        MarkKey physical("legacy", name, 59);
        fx.pair(physical);
        FCITX_ASSERT(observed.virtualPre.empty() && observed.engine.size() == 2);
        FCITX_ASSERT(observed.engine[0].orig.code() == 59);
        FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"legacy"});
        ++cases;
    }
    fx.clear();
    NumberKey physicalNumber("1", 10);
    fx.pair(physicalNumber);
    FCITX_ASSERT(observed.virtualPre.empty() && observed.engine.size() == 2);
    FCITX_ASSERT(observed.engine[0].orig.code() == 10);
    FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"1"});
    ++cases;
    fx.clear();
    MarkKey labelOnly("label");
    fx.pair(labelOnly);
    FCITX_ASSERT(observed.virtualPre.empty() && observed.normalPre.empty() && observed.engine.empty());
    FCITX_ASSERT(fx.context->commits == std::vector<std::string>{"label"});
    ++cases;

    for (VirtualKey *key : std::vector<VirtualKey *>{&comma, &number, &full, &labelOnly}) {
        fx.clear();
        key->click(fx.keyboard.get(), nullptr, false);
        key->click(fx.keyboard.get(), nullptr, true);
        fx.context->focusOut();
        fx.pair(*key);
        FCITX_ASSERT(observed.virtualPre.empty() && observed.normalPre.empty() && observed.engine.empty());
        FCITX_ASSERT(fx.context->commits.empty() && fx.context->forwards.empty());
        fx.context->focusIn();
        ++cases;
    }
    fx.group("jp", true);
    FCITX_ASSERT(!fx.instance->inputMethodEngine(fx.context.get()));
    fx.clear();
    fx.pair(comma);
    fx.pair(number);
    FCITX_ASSERT(observed.virtualPre.size() == 4 && observed.virtualPost.size() == 4);
    FCITX_ASSERT(observed.engine.empty() && observed.normalPre.empty());
    FCITX_ASSERT(fx.context->commits.empty() && fx.context->forwards.empty());
    ++cases;
    std::cout << cases << " symbol-delivery cases passed (real Core, static engines; no UI runtime)\n";
}
