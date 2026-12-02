/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboardcustom.h"
#include "testkeyboardenvironment.h"
#include "virtualkeyboardlayout.h"
#include <fcitx/inputcontextmanager.h>
#include <cstdio>
#include <functional>
#include <iostream>
#include <unistd.h>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

namespace {

struct JsonDeleter {
    void operator()(json_object *object) const { json_object_put(object); }
};
using Json = std::unique_ptr<json_object, JsonDeleter>;

const std::string fixture = VIRTUALKEYBOARDUI_TEST_DIR "custom-minimal.json";
int cases = 0;

// Generated variants use one fixture, and always clean up both JSON and files.
class Document {
public:
    Document() : root_(json_object_from_file(fixture.c_str())) {
        FCITX_ASSERT(root_);
        char path[] = "/tmp/opencode/custom-keyboard.XXXXXX";
        const int fd = mkstemp(path);
        FCITX_ASSERT(fd >= 0);
        close(fd);
        path_ = path;
    }
    ~Document() { unlink(path_.c_str()); }
    json_object *root() { return root_.get(); }
    json_object *metadata() { return json_object_array_get_idx(root(), 0); }
    json_object *keyboard() { return json_object_object_get(metadata(), "Keyboard"); }
    json_object *modes() { return json_object_object_get(metadata(), "ModeSwitchKey"); }
    json_object *actions() { return json_object_object_get(modes(), "mode"); }
    const std::string &save() {
        FCITX_ASSERT(json_object_to_file(path_.c_str(), root()) == 0);
        return path_;
    }

private:
    Json root_;
    std::string path_;
};

void reject(const std::function<void(Document &)> &mutate) {
    Document document;
    mutate(document);
    FCITX_ASSERT(!CustomKeyboard::create(document.save()));
    ++cases;
}

void set(json_object *object, const char *key, json_object *value) {
    json_object_object_add(object, key, value);
}

class TestInputContext : public InputContext {
public:
    explicit TestInputContext(InputContextManager &manager) : InputContext(manager) {}
    ~TestInputContext() override { destroy(); }
    const char *frontend() const override { return "custom-test"; }
    void commitStringImpl(const std::string &) override {}
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &) override {}
    void updatePreeditImpl() override {}
};

class CountedKey : public VirtualKey {
public:
    explicit CountedKey(int &destroyed) : destroyed_(destroyed) {}
    ~CountedKey() override { ++destroyed_; }
    const char *label(VirtualKeyboard *) const override { return "counted"; }
    void click(VirtualKeyboard *, InputContext *, bool) override {}
private:
    int &destroyed_;
};

void checkKeys(CustomKeyboard &keyboard, const char *first) {
    FCITX_ASSERT(keyboard.keys().size() == 2);
    for (const auto &key : keyboard.keys()) {
        FCITX_ASSERT(key);
    }
    auto *normal = dynamic_cast<NormalKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(normal && std::string(normal->label()) == first);
    FCITX_ASSERT(dynamic_cast<CustomModeSwitchKey *>(keyboard.keys()[1].get()));
    FCITX_ASSERT(std::string(keyboard.keys()[1]->label(nullptr)) == "Fixture");
}

} // namespace

int main() {
    KeyboardTestEnvironment environment;
    // Normal creation, initial keys, repeated switching and ownership expiry.
    {
        auto custom = CustomKeyboard::create(fixture);
        FCITX_ASSERT(custom && custom->type() == KeyboardType::Custom);
        FCITX_ASSERT(std::string(custom->label()) == "Fixture");
        FCITX_ASSERT(custom->languageCode() == "test" && custom->mode() == 0);
        checkKeys(*custom, "a");
        for (int i = 0; i < 8; ++i) {
            auto old = custom->keys()[0]->watch();
            FCITX_ASSERT(custom->switchMode());
            FCITX_ASSERT(!old.get());
            FCITX_ASSERT(custom->mode() == (i % 2 == 0 ? 1 : 0));
            checkKeys(*custom, i % 2 == 0 ? "2" : "a");
        }
        auto old = custom->keys()[1]->watch();
        custom->updateKeys();
        FCITX_ASSERT(!old.get() && custom->mode() == 0);
        checkKeys(*custom, "a");
        int destroyed = 0;
        custom->keys().emplace_back(new CountedKey(destroyed));
        FCITX_ASSERT(custom->reloadKeys() && destroyed == 1);
        custom->keys().emplace_back(new CountedKey(destroyed));
        auto last = custom->keys()[0]->watch();
        custom.reset();
        FCITX_ASSERT(!last.get() && destroyed == 2);
        ++cases;
    }

    // The supplied path string and backing file may both disappear. Mode
    // switching uses the owned path and JSON snapshot, not a filesystem reload.
    {
        std::unique_ptr<CustomKeyboard> custom;
        {
            Document document;
            custom = CustomKeyboard::create(std::string(document.save()));
        }
        FCITX_ASSERT(custom && custom->switchMode() && custom->reloadKeys());
        checkKeys(*custom, "2");
        // Virtual dispatch to the default syncState would dereference nullptr.
        I18nKeyboard *base = custom.get();
        base->syncState(nullptr, "keyboard-us");
        FCITX_ASSERT(custom->mode() == 1);
        ++cases;
    }
    // Mode indexes and layer indexes are distinct: initial mode can use layer 1.
    {
        Document document;
        set(json_object_array_get_idx(document.actions(), 0), "layer", json_object_new_int(1));
        set(json_object_array_get_idx(document.actions(), 1), "layer", json_object_new_int(0));
        auto custom = CustomKeyboard::create(document.save());
        FCITX_ASSERT(custom && custom->mode() == 0);
        checkKeys(*custom, "2");
        FCITX_ASSERT(custom->switchMode() && custom->mode() == 1);
        checkKeys(*custom, "a");
        ++cases;
    }
    {
        std::unique_ptr<KeyboardLayout> loader;
        {
            std::string path = fixture;
            loader = std::make_unique<KeyboardLayout>(path.c_str());
        }
        FCITX_ASSERT(loader->load(0) && loader->keys().size() == 2);
        // A key loaded outside Custom is safely unbound; its label is owned.
        auto key = std::move(loader->keys()[1]);
        loader.reset();
        FCITX_ASSERT(std::string(key->label(nullptr)) == "Fixture");
        key->click(nullptr, nullptr, true);
        ++cases;
    }
    // The existing mutable keys() API allows moving a key out of Custom too.
    // Its strings remain owned and its weak owner must expire on destruction.
    {
        auto custom = CustomKeyboard::create(fixture);
        FCITX_ASSERT(custom);
        auto key = std::move(custom->keys()[1]);
        custom.reset();
        FCITX_ASSERT(std::string(key->label(nullptr)) == "Fixture");
        key->click(nullptr, nullptr, true);
        ++cases;
    }

    // Actual SwitchKey -> CustomModeSwitchKey -> owner callback, with no addon,
    // window, selection hook or test-only production API. The old key dies
    // inside its callback; UI update is observed through the public event API.
    char program[] = "testkeyboardcustom";
    char *argv[] = {program, nullptr};
    Instance instance(1, argv);
    instance.inputMethodManager().addEmptyGroup("custom-test");
    GObjectUniquePtr<PangoContext> context(pango_context_new());
    VirtualKeyboard keyboard(&instance, context.get());
    TestInputContext inputContext(instance.inputContextManager());
    keyboard.setInputContext(&inputContext);
    int updates = 0;
    auto watcher = instance.watchEvent(EventType::InputContextUpdateUI,
        EventWatcherPhase::PreInputMethod, [&](Event &) { ++updates; });
    for (int update : {-1, 0, 1}) { // Absent, explicit false, explicit true.
        Document document;
        if (update >= 0) {
            set(document.modes(), "updateInputPanel", json_object_new_boolean(update));
        }
        auto custom = CustomKeyboard::create(document.save());
        FCITX_ASSERT(custom);
        auto old = custom->keys()[1]->watch();
        const int before = updates;
        old.get()->click(&keyboard, &inputContext, false);
        FCITX_ASSERT(old.get() && custom->mode() == 0 && updates == before);
        old.get()->click(&keyboard, &inputContext, true);
        FCITX_ASSERT(!old.get() && custom->mode() == 1);
        FCITX_ASSERT(updates == before + (update == 1 ? 1 : 0));
        checkKeys(*custom, "2");
        ++cases;
    }

    // A later layer can fail key validation: preserve every old key and mode,
    // report failure and do not request UI update from the failed callback.
    for (bool empty : {false, true}) {
        Document document;
        set(document.modes(), "updateInputPanel", json_object_new_boolean(true));
        auto *badRow = json_object_new_array();
        if (!empty) {
            json_object_array_add(badRow, json_object_new_int(42));
        }
        json_object_array_put_idx(document.root(), 2, badRow);
        auto custom = CustomKeyboard::create(document.save());
        FCITX_ASSERT(custom);
        int destroyed = 0;
        custom->keys().emplace_back(new CountedKey(destroyed));
        auto old = custom->keys()[1]->watch();
        const int before = updates;
        FCITX_ASSERT(!custom->switchMode());
        old.get()->click(&keyboard, &inputContext, true);
        FCITX_ASSERT(old.get() && custom->mode() == 0 && destroyed == 0);
        FCITX_ASSERT(custom->keys().size() == 3 && updates == before);
        FCITX_ASSERT(custom->reloadKeys() && destroyed == 1 && !old.get());
        checkKeys(*custom, "a");
        ++cases;
    }

    for (const auto &path : {std::string(), std::string("relative.json"),
             fixture + std::string("\0suffix", 7),
             fixture + ".does-not-exist",
             std::string(VIRTUALKEYBOARDUI_TEST_DIR "malformed.json"),
             std::string(VIRTUALKEYBOARDUI_TEST_DIR "empty-array.json")}) {
        FCITX_ASSERT(!CustomKeyboard::create(path));
        ++cases;
    }

    // Required strings: missing, JSON null, number, object, empty and embedded NUL.
    for (const char *field : {"label", "languageCode"}) {
        for (int variant = 0; variant < 6; ++variant) {
            reject([=](Document &d) {
                if (variant == 0) {
                    json_object_object_del(d.keyboard(), field);
                } else {
                    json_object *value = nullptr;
                    if (variant == 2) value = json_object_new_int(42);
                    if (variant == 3) value = json_object_new_object();
                    if (variant == 4) value = json_object_new_string("");
                    if (variant == 5) value = json_object_new_string_len("a\0b", 3);
                    set(d.keyboard(), field, value);
                }
            });
        }
    }
    for (const char *field : {"label", "next"}) {
        for (int variant = 0; variant < 5; ++variant) {
            reject([=](Document &d) {
                auto *mode = json_object_array_get_idx(d.actions(), 0);
                if (variant == 0) {
                    json_object_object_del(mode, field);
                } else {
                    json_object *value = nullptr;
                    if (variant == 2) value = json_object_new_int(42);
                    if (variant == 3) value = json_object_new_string("");
                    if (variant == 4) value = json_object_new_string("unknown");
                    set(mode, field, value);
                }
            });
        }
    }
    reject([](Document &d) { set(d.metadata(), "Keyboard", nullptr); });
    reject([](Document &d) { set(d.metadata(), "ModeSwitchKey", nullptr); });
    reject([](Document &d) { set(d.keyboard(), "numberOfLayers", json_object_new_int(0)); });
    reject([](Document &d) { set(d.keyboard(), "numberOfLayers", json_object_new_int(3)); });
    reject([](Document &d) { set(d.keyboard(), "layerOffset", json_object_new_string("bad")); });
    for (int offset : {-1, 0, 1, 3}) {
        reject([=](Document &d) {
            auto *array = json_object_object_get(d.keyboard(), "layerOffset");
            json_object_array_put_idx(array, 1, json_object_new_int(offset));
        });
    }
    reject([](Document &d) {
        auto *array = json_object_object_get(d.keyboard(), "layerOffset");
        json_object_array_put_idx(array, 0, json_object_new_string("1"));
    });
    for (int layer : {-1, 2}) {
        reject([=](Document &d) {
            auto *mode = json_object_array_get_idx(d.actions(), 0);
            set(mode, "layer", json_object_new_int(layer));
        });
    }
    for (int variant = 0; variant < 3; ++variant) {
        reject([=](Document &d) {
            auto *mode = json_object_array_get_idx(d.actions(), 0);
            if (variant == 0) {
                json_object_object_del(mode, "layer");
            } else {
                set(mode, "layer", variant == 1 ? nullptr : json_object_new_string("0"));
            }
        });
    }
    reject([](Document &d) { set(d.modes(), "numberOfStates", json_object_new_int(0)); });
    reject([](Document &d) { set(d.modes(), "numberOfStates", json_object_new_int(3)); });
    reject([](Document &d) { set(d.modes(), "stateLabel", nullptr); });
    reject([](Document &d) {
        auto *array = json_object_object_get(d.modes(), "stateLabel");
        json_object_array_put_idx(array, 0, nullptr);
    });
    reject([](Document &d) { set(d.modes(), "mode", json_object_new_object()); });
    reject([](Document &d) { json_object_array_put_idx(d.actions(), 0, nullptr); });
    reject([](Document &d) { set(d.modes(), "updateInputPanel", json_object_new_string("yes")); });
    reject([](Document &d) {
        auto *mode = json_object_array_get_idx(d.actions(), 1);
        set(mode, "label", json_object_new_string("text")); // Duplicate label.
    });
    reject([](Document &d) {
        set(json_object_array_get_idx(d.actions(), 0), "conditions", nullptr);
    });
    for (const char *field : {"NormalKey", "MarkKey"}) {
        reject([=](Document &d) { set(d.metadata(), field, nullptr); });
        reject([=](Document &d) {
            auto *defaults = json_object_new_object();
            set(defaults, "width", json_object_new_string("bad"));
            set(d.metadata(), field, defaults);
        });
    }
    reject([](Document &d) {
        auto *defaults = json_object_new_object();
        set(defaults, "useLabelAsKeyName", nullptr);
        set(d.metadata(), "NormalKey", defaults);
    });
    // Invalid initial rows/classes and rejected key construction cannot succeed
    // merely because another key on that layer was valid.
    for (const char *klass : {"Unknown", "AnthyModeSwitchKey", "ModeSwitchKey",
                              "PinyinSpaceKey", "ChewingNumberKey"}) {
        reject([=](Document &d) {
            auto *row = json_object_array_get_idx(d.root(), 1);
            set(json_object_array_get_idx(row, 0), "class", json_object_new_string(klass));
        });
    }
    reject([](Document &d) { json_object_array_put_idx(d.root(), 1, json_object_new_int(1)); });
    reject([](Document &d) { json_object_array_put_idx(d.root(), 1, json_object_new_array()); });
    reject([](Document &d) {
        auto *row = json_object_array_get_idx(d.root(), 1);
        auto *properties = json_object_array_get_idx(row, 0);
        json_object_object_del(properties, "code");
        json_object_object_del(properties, "upperLabel");
        json_object_object_del(properties, "useLabelAsKeyName");
    });
    reject([](Document &d) {
        auto *row = json_object_array_get_idx(d.root(), 1);
        set(json_object_array_get_idx(row, 0), "class", nullptr);
    });
    for (const char *field : {"width", "scale"}) {
        for (int variant = 0; variant < 3; ++variant) {
            reject([=](Document &d) {
                auto *row = json_object_array_get_idx(d.root(), 1);
                auto *key = json_object_array_get_idx(row, 0);
                json_object *value = variant == 0 ? nullptr :
                    variant == 1 ? json_object_new_int(-1) : json_object_new_string("bad");
                set(key, field, value);
            });
        }
    }
    reject([](Document &d) {
        auto *row = json_object_array_get_idx(d.root(), 1);
        set(json_object_array_get_idx(row, 0), "scale", json_object_new_double(1e308));
    });

    std::cout << "Custom keyboard: " << cases << " cases passed\n";
    return 0;
}
