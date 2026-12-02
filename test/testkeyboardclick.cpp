/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboard.h"
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include <functional>
#include <map>
#include <new>
#include <string>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

namespace {

// All observations outlive the keys, including keys deleted inside click().
struct Events {
    std::vector<std::string> calls;
    std::map<std::string, int> created;
    std::map<std::string, int> destroyed;

    void expect(std::initializer_list<std::string> expected) const {
        FCITX_ASSERT(calls == std::vector<std::string>(expected));
    }
};

using Callback = std::function<void(VirtualKeyboard *, bool)>;

class TestKey : public VirtualKey {
public:
    TestKey(Events &events, std::string name, int x, Callback callback = {})
        : events_(events), name_(std::move(name)), callback_(std::move(callback)) {
        ++events_.created[name_];
        setRegion(x, 0);
    }
    ~TestKey() override { ++events_.destroyed[name_]; }
    const char *label(VirtualKeyboard *) const override { return "test"; }
    void click(VirtualKeyboard *keyboard, InputContext *, bool release) override {
        events_.calls.push_back(name_ + (release ? ":release" : ":press"));
        if (release) {
            FCITX_ASSERT(!keyboard->pushingKey());
        }
        // The callback can delete this object, including callback_ itself.
        auto callback = callback_;
        if (callback) {
            callback(keyboard, release);
        }
    }

private:
    Events &events_;
    std::string name_;
    Callback callback_;
};

// Deterministically reuse the address: pointer equality is not a lifetime check.
class ReusedKey : public TestKey {
public:
    using TestKey::TestKey;
    static void *operator new(size_t);
    static void operator delete(void *) noexcept;
};

alignas(ReusedKey) unsigned char reusedStorage[sizeof(ReusedKey)];
bool reusedStorageBusy = false;

void *ReusedKey::operator new(size_t size) {
    FCITX_ASSERT(size == sizeof(ReusedKey) && !reusedStorageBusy);
    reusedStorageBusy = true;
    return reusedStorage;
}

void ReusedKey::operator delete(void *pointer) noexcept {
    FCITX_ASSERT(pointer == reusedStorage && reusedStorageBusy);
    reusedStorageBusy = false;
}

void add(VirtualKeyboard &keyboard, Events &events, const std::string &name,
         int x, Callback callback = {}) {
    keyboard.keys().emplace_back(
        new TestKey(events, name, x, std::move(callback)));
}

// Exercise the real release-only SwitchKey callback path as well.
class RebuildingSwitch : public SwitchKey {
public:
    explicit RebuildingSwitch(Events &events) : events_(events) {
        ++events_.created["switch"];
        setRegion(0, 0);
    }
    ~RebuildingSwitch() override { ++events_.destroyed["switch"]; }
    const char *label(VirtualKeyboard *) const override { return "switch"; }

protected:
    int numberOfStates() const override { return 1; }
    const char *stateLabel(int) const override { return "state"; }
    int currentIndex(VirtualKeyboard *) override { return 0; }
    void switchState(VirtualKeyboard *keyboard, InputContext *) override {
        auto &events = events_;
        FCITX_ASSERT(!keyboard->pushingKey());
        events.calls.push_back("switch:release");
        keyboard->keys().clear();
        add(*keyboard, events, "new", 0);
    }

private:
    Events &events_;
};

class RebuildingToggle : public ToggleKey {
public:
    explicit RebuildingToggle(Events &events) : events_(events) {
        ++events_.created["toggle"];
        setRegion(0, 0);
    }
    ~RebuildingToggle() override { ++events_.destroyed["toggle"]; }
    const char *label(VirtualKeyboard *) const override { return "toggle"; }

protected:
    bool isOn(VirtualKeyboard *) override { return false; }
    void toggle(VirtualKeyboard *keyboard, InputContext *) override {
        auto &events = events_;
        FCITX_ASSERT(!keyboard->pushingKey());
        events.calls.push_back("toggle:release");
        keyboard->keys().clear();
        add(*keyboard, events, "new", 0);
    }

private:
    Events &events_;
};

template <typename Test>
void run(Instance &instance, PangoContext *context, Test test) {
    Events events;
    {
        VirtualKeyboard keyboard(&instance, context);
        test(keyboard, events);
    }
    FCITX_ASSERT(events.created == events.destroyed);
}

} // namespace

int main() {
    KeyboardTestEnvironment environment;
    char program[] = "testkeyboardclick";
    char *argv[] = {program, nullptr};
    Instance instance(1, argv); // No initialize(), addons, window or event loop.
    instance.inputMethodManager().addEmptyGroup("click-test");
    GObjectUniquePtr<PangoContext> context(pango_context_new());

    // 1. Ordinary press/release and repeated press on the same live key.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        add(keyboard, events, "a", 0);
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(keyboard.pushingKey() == keyboard.keys()[0].get());
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(!keyboard.pushingKey());
        events.expect({"a:press", "a:press", "a:release"});
    });

    // 2-3. Implicit release destroys both the pressed and pre-hit-tested keys.
    for (bool replace : {false, true}) {
        run(instance, context.get(), [replace](auto &keyboard, auto &events) {
            add(keyboard, events, "a", 0, [&](auto *kb, bool release) {
                if (release) {
                    kb->keys().clear();
                    if (replace) {
                        add(*kb, events, "new", 100);
                    }
                }
            });
            add(keyboard, events, "old-target", 100);
            FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
            FCITX_ASSERT(keyboard.click(nullptr, 110, 10, false) == replace);
            FCITX_ASSERT(events.destroyed["a"] == 1);
            FCITX_ASSERT(events.destroyed["old-target"] == 1);
            if (replace) {
                FCITX_ASSERT(keyboard.click(nullptr, 110, 10, true));
                events.expect({"a:press", "a:release", "new:press", "new:release"});
            } else {
                events.expect({"a:press", "a:release"});
            }
            FCITX_ASSERT(!keyboard.pushingKey());
        });
    }

    // 4-5. Outside press/release sends the pending release exactly once.
    for (bool release : {false, true}) {
        run(instance, context.get(), [release](auto &keyboard, auto &events) {
            add(keyboard, events, "a", 0);
            FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
            FCITX_ASSERT(!keyboard.click(nullptr, 500, 500, release));
            FCITX_ASSERT(!keyboard.click(nullptr, 500, 500, true));
            FCITX_ASSERT(!keyboard.pushingKey());
            events.expect({"a:press", "a:release"});
        });
    }

    // 6-7. Normal and outside release can delete their own target.
    for (int x : {10, 500}) {
        run(instance, context.get(), [x](auto &keyboard, auto &events) {
            add(keyboard, events, "a", 0, [](auto *kb, bool release) {
                if (release) {
                    kb->keys().clear();
                }
            });
            FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
            FCITX_ASSERT(keyboard.click(nullptr, x, 10, true) == (x == 10));
            FCITX_ASSERT(!keyboard.pushingKey());
            FCITX_ASSERT(events.destroyed["a"] == 1);
            events.expect({"a:press", "a:release"});
        });
    }

    // 8. A release without a preceding press still follows the old dispatch rule.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        add(keyboard, events, "a", 0, [](auto *kb, bool) { kb->keys().clear(); });
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(!keyboard.pushingKey());
        FCITX_ASSERT(events.destroyed["a"] == 1);
        events.expect({"a:release"});
    });

    // 9. Press callback deletes itself; replacement must not inherit the press,
    // even though the allocator gives it exactly the same address.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        keyboard.keys().emplace_back(new ReusedKey(events, "old", 0,
            [&](auto *kb, bool release) {
                FCITX_ASSERT(!release);
                kb->keys().clear();
                kb->keys().emplace_back(new ReusedKey(events, "new", 0));
            }));
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(!keyboard.pushingKey());
        FCITX_ASSERT(events.destroyed["old"] == 1);
        events.expect({"old:press"});
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        events.expect({"old:press", "new:press", "new:release"});
    });
    FCITX_ASSERT(!reusedStorageBusy);

    // 10. Real SwitchKey keeps release-only layout switching and survives
    // deletion during its virtual callback without post-callback member reads.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        keyboard.keys().emplace_back(new RebuildingSwitch(events));
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(events.calls.empty() && events.destroyed.empty());
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(events.destroyed["switch"] == 1);
        FCITX_ASSERT(!keyboard.pushingKey());
        events.expect({"switch:release"});
    });

    // 11. No rebuild: retain the old implicit-release order and release the
    // pressed key even when the release coordinate points to a different key.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        add(keyboard, events, "a", 0);
        add(keyboard, events, "b", 100);
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(keyboard.click(nullptr, 110, 10, false));
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(!keyboard.pushingKey());
        events.expect({"a:press", "a:release", "b:press", "b:release"});
    });

    // 12. Destruction between events also expires the pressed reference.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        add(keyboard, events, "a", 0);
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        keyboard.keys().clear();
        FCITX_ASSERT(!keyboard.pushingKey());
        FCITX_ASSERT(!keyboard.click(nullptr, 500, 500, true));
        events.expect({"a:press"});
    });

    // 13. Real ToggleKey also switches only on release, deleting itself safely.
    run(instance, context.get(), [](auto &keyboard, auto &events) {
        keyboard.keys().emplace_back(new RebuildingToggle(events));
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(events.calls.empty() && events.destroyed.empty());
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(events.destroyed["toggle"] == 1);
        FCITX_ASSERT(!keyboard.pushingKey());
        events.expect({"toggle:release"});
    });

    // 14. LanguageSwitchKey must still reject an unpaired release. With two
    // empty groups, switchLanguage resets Shift but needs no IM addon/window.
    instance.inputMethodManager().addEmptyGroup("other-click-test");
    run(instance, context.get(), [](auto &keyboard, auto &) {
        auto key = std::make_unique<LanguageSwitchKey>();
        key->setRegion(0, 0);
        keyboard.keys().push_back(std::move(key));
        keyboard.toggleShift();
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(keyboard.isShiftOn());
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, false));
        FCITX_ASSERT(keyboard.isShiftOn());
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(!keyboard.isShiftOn() && !keyboard.pushingKey());
        keyboard.toggleShift();
        FCITX_ASSERT(keyboard.click(nullptr, 10, 10, true));
        FCITX_ASSERT(keyboard.isShiftOn());
    });

    return 0;
}
