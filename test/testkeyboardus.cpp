/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The US language keyboard connected to the standard layout JSON (path A).
 * Headless: a temporary user PkgData directory, the real selection path
 * through syncState(), direct updateKeys()/switchMode() calls (exactly the
 * candidate-side hook the evaluator calls) and a real key-event dispatch.
 * No window, no installed prefix and no user configuration outside the test
 * environment are used.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardus.h"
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

// A minimal two-layer US layout with distinctive labels, width and one
// explicit keycode, so a JSON-generated array can never be confused with
// the built-in Text/Mark arrays. layerOffset [1,2]: row 1 is layer 0
// (Text), row 2 is layer 1 (Mark). NormalKeys carry the full property set
// (label + code + upperLabel + keyName + upperName) so the loader's
// IsNormalKey branch generates them; the labels j1/j2 never appear in the
// built-in arrays.
const char *validLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
 {"class":"NormalKey","code":25,"upperLabel":"J2","keyName":"w","upperName":"W"},"j2",
 {"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Same structure, different labels: used to prove that an adopted keyboard
// keeps its parsed snapshot when the file changes underneath it.
const char *variantLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":80.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":24,"upperLabel":"K1","keyName":"e","upperName":"E"},"k1",
 {"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"k,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Lower-priority fixture with its own labels (s1 / s,): a mistakenly adopted
// system file is distinguishable from the user JSON (j1) and from the
// built-in arrays (q / [).
const char *systemLayoutText = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["S","B"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1001,"upperLabel":"S1","keyName":"s","upperName":"S"},"s1",
 {"class":"ModeSwitchKey"},"SB"],
[{"class":"MarkKey","keyName":"dot"},"s,",{"class":"ModeSwitchKey"},"SB"]
])JSON";

// A cut-off document: json-c can hand back a partially parsed array root, but
// the parse never completed, so nothing may be adopted.
const char *truncatedLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 [{"class":"NormalKey","code":1000,"upperLabel":)JSON";

// The Mark layer exists but contains no keys: generating nothing must not be
// adopted as a success, so Mark falls back while Text stays from JSON.
const char *missingMarkLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
 {"class":"ModeSwitchKey"},"A#"],
[]
])JSON";

// Text layer with an unknown class: the general loader skips that key and
// still returns true, so it must never be adopted as a full success.
const char *unknownClassLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
 {"class":"NoSuchKeyHere"},"jx",
 {"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Text layer where the first NormalKey cannot be generated at all
// (no code and no other properties).
const char *keyGenFailLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey"},"j1",{"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Text layer with a negative scale: the generated key width becomes
// negative, so the layer must not be adopted.
const char *badWidthLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q","scale":-1.0},"j1",
 {"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Text layer is valid but the Mark layer contains an unknown class: the
// general loader skips that key and still returns true, so layer 1 must
// never be adopted as a partial success.
const char *unknownMarkClassLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
 {"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"j,",{"class":"NoSuchKeyHere"},"jx",
 {"class":"ModeSwitchKey"},"A#"]
])JSON";

// Metadata with an invalid layerOffset type.
const char *badMetadataLayout = R"JSON([
{"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":"no"},
 "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
 "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
[{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
 {"class":"ModeSwitchKey"},"A#"],
[{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// The rows below are the same valid Text/Mark rows reused by every defect
// fixture, so only the metadata or class defect decides the outcome.

// Keyboard metadata missing entirely, or not an object, or non-string values.
const char *noKeyboardLayout = R"JSON([
 {"ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *keyboardNotObjectLayout = R"JSON([
 {"Keyboard":"US","ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *labelNotStringLayout = R"JSON([
 {"Keyboard":{"label":7,"languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// numberOfLayers disagrees with layerOffset, an offset points past the rows,
// an offset is not an integer, and offsets are not ascending.
const char *layerCountMismatchLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":3,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *offsetOutOfRangeLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,9]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *offsetNotIntLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,"2"]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *offsetNotAscendingLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[2,1]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// ModeSwitchKey state count against its labels, and against US's two modes.
// Without pre-adoption rejection these reach SwitchKey::fillLayout() as
// stateLabel() indexes outside the label vector.
const char *stateCountMismatchLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":3,"stateLabel":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *stateThreeLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":3,"stateLabel":["A","#","*"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *stateLabelNotStringLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A",7]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// A JSON string that carries an embedded NUL: the loader copies it with
// std::string(const char*), so the label would silently lose its tail.
const char *stateLabelEmbeddedNulLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","x\u0000y"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// A mode array is optional for path A, but a present one must agree with the
// state count and stay well typed.
const char *modeCountMismatchLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"],
                   "mode":[{"label":"A","next":"#","layer":0},
                           {"label":"#","next":"A","layer":1},
                           {"label":"B","next":"A","layer":0}]}}
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *modeNotObjectLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"],"mode":["A","#"]}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *modeBadLabelLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"],
                   "mode":[{"label":7},{"label":"#","next":"A","layer":1}]}}
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Classes the general loader can build but US cannot wire: they need another
// I18nKeyboard subtype, or CustomKeyboard's own state. The defect sits in the
// Text layer, so Text must fall back while the valid Mark layer still comes
// from JSON.
const char *pinyinKeyLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"PinyinSpaceKey"},"j ",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *chewingKeyLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ChewingNumberKey","code":10},"j3",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *anthyKeyLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"AnthyKanaKey","code":10,"keyName":"kana","upperLabel":"J4","upperName":"J4"},
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *customSwitchKeyLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"CustomModeSwitchKey"},"jC",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Case variants are not the same class name, and EmptyKey is not part of US.
const char *lowercaseClassLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"normalkey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *emptyKeyLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"EmptyKey"},"jE",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Constructor preconditions in the Mark layer: pushMarkKey() reads keyName
// with json_object_get_string(), so code or withShift without a keyName
// member would hand NULL to std::string, and an empty keyName needs a
// non-zero code. Text stays valid in all three.
const char *markCodeWithoutKeyNameLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","code":30},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *markWithShiftWithoutKeyNameLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","withShift":true},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *markEmptyKeyNameWithoutCodeLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":""},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// The safe keycode-first form stays accepted: empty keyName plus non-zero code.
const char *markCodeFirstLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"","code":30},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

// Codes that would wrap when the loader converts int64 into int/uint32_t.
const char *normalCodeOverflowLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000000000000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"MarkKey","keyName":"comma"},"j,",{"class":"ModeSwitchKey"},"A#"]
])JSON";

const char *numberCodeOverflowLayout = R"JSON([
 {"Keyboard":{"label":"US","languageCode":"us","numberOfLayers":2,"layerOffset":[1,2]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]},
  "NormalKey":{"width":70.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":1000,"upperLabel":"J1","keyName":"q","upperName":"Q"},"j1",
  {"class":"ModeSwitchKey"},"A#"],
 [{"class":"NumberKey","code":4294967296},"j3",{"class":"ModeSwitchKey"},"A#"]
])JSON";

class TestEngine : public InputMethodEngine {
public:
    void keyEvent(const InputMethodEntry &, KeyEvent &) override {}
};
class TestFactory : public AddonFactory {
public:
    AddonInstance *create(AddonManager *) override { return new TestEngine(); }
};
class TestContext : public InputContext {
public:
    explicit TestContext(InputContextManager &manager) : InputContext(manager) {
        created();
    }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "keyboard-us-test"; }
    void commitStringImpl(const std::string &) override {}
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &) override {}
    void updatePreeditImpl() override {}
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
    Fixture() : factory(), registry{{"us-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/us-test.conf",
              "[Addon]\nName=US test\nType=StaticLibrary\nLibrary=us-test\n"
              "Category=InputMethod\nOnDemand=True\n");
        write(environment.data() + "/inputmethod/keyboard-us.conf",
              "[InputMethod]\nName=keyboard-us\nLangCode=en\nAddon=us-test\n");
        char program[] = "testkeyboardus";
        char disable[] = "--disable=all";
        char enable[] = "--enable=us-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup("Main");
        InputMethodGroup group("Main");
        group.setDefaultLayout("us");
        group.inputMethodList().emplace_back("keyboard-us");
        group.setDefaultInputMethod("keyboard-us");
        manager.setGroup(std::move(group));
        manager.setCurrentGroup("Main");
        context = std::make_unique<TestContext>(instance->inputContextManager());
        context->focusIn();
        instance->setCurrentInputMethod("keyboard-us");
        pango.reset(pango_context_new());
        // NormalKey::label() reads the keyboard's shift state, so label
        // checks always pass this real (shift-off) keyboard, never nullptr.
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
                                  "virtualkeyboardui-us.json";
    }
    // A lower-priority system location with the same file name.
    std::string systemLayout() const {
        return environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "virtualkeyboardui-us.json";
    }
    void clearLayouts() {
        std::error_code ignored;
        stdfs::remove(userLayout(), ignored);
        stdfs::remove(systemLayout(), ignored);
    }
    // Removes whatever sits at the user path: a regular file, a FIFO, a
    // directory or a symlink.
    void removeUserLayout() {
        std::error_code ignored;
        stdfs::remove_all(userLayout(), ignored);
        FCITX_ASSERT(!stdfs::exists(userLayout()));
    }
    std::unique_ptr<VirtualKeyboard> keyboard() {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(),
                                                        pango.get());
        result->setInputContext(context.get());
        return result;
    }
    UsKeyboard *us(VirtualKeyboard &vk) {
        FCITX_ASSERT(vk.i18nKeyboard()->type() == KeyboardType::Us);
        return vk.i18nKeyboard<UsKeyboard>();
    }
    VirtualKeyboard *labelKeyboard() { return labelVk_.get(); }
    void clearKeyEvents() { keyEvents_.clear(); }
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

size_t switchKeyIndex(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    for (size_t i = 0; i < keys.size(); ++i) {
        if (dynamic_cast<ModeSwitchKey *>(keys[i].get())) return i;
    }
    FCITX_ASSERT(false);
    return 0;
}

// The built-in fallback arrays are identified by their first key: "q" for
// Text and "[" for Mark. JSON fixtures never use these labels.
void expectBuiltinText(VirtualKeyboard *vk, UsKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "q"));
}
void expectBuiltinMark(VirtualKeyboard *vk, UsKeyboard &keyboard) {
    FCITX_ASSERT(!keyboard.keys().empty());
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(vk), "["));
}

// 1. No layout file anywhere: the built-in arrays and their switching are
// kept, exactly as in the ENABLE_CUSTOM_LAYOUT=OFF build.
void checkBuiltinFallback(Fixture &fx) {
    fx.clearLayouts();
    UsKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    ++cases;
}

// 2. A valid JSON file generates the Text layer: key classes, labels,
// widths and the connected ModeSwitchKey come from the data.
void checkValidJson(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    UsKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
    FCITX_ASSERT(keyboard.keys().size() == 3);
    auto *first = dynamic_cast<NormalKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(first && !strcmp(first->label(fx.labelKeyboard()), "j1"));
    FCITX_ASSERT(first->width() == 70.0);
    FCITX_ASSERT(dynamic_cast<NormalKey *>(keyboard.keys()[1].get()) &&
                 !strcmp(keyboard.keys()[1]->label(fx.labelKeyboard()), "j2"));
    FCITX_ASSERT(dynamic_cast<ModeSwitchKey *>(
                     keyboard.keys()[switchKeyIndex(keyboard.keys())].get()));
    ++cases;
}

// 3. Text -> Mark -> Text through the language keyboard's own mode switch:
// the Mark layer comes from layer 1, and mode and keys stay consistent.
void checkTextMarkText(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    UsKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
    FCITX_ASSERT(keyboard.keys().size() == 2);
    FCITX_ASSERT(dynamic_cast<MarkKey *>(keyboard.keys()[0].get()) &&
                 !strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()), "j,"));
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    ++cases;
}

// 4. The declared keycode reaches a real key event: press and release the
// JSON NormalKey at its region through VirtualKeyboard::click.
void checkKeyDispatch(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    auto vk = fx.keyboard();
    auto *keyboard = fx.us(*vk);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard->keys(), "j1")); // selection path loaded JSON
    auto *key = vk->keys()[0].get();
    key->setRegion(0, 0);
    fx.clearKeyEvents();
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, false));
    FCITX_ASSERT(vk->click(fx.context.get(), 10, 10, true));
    const Key expected("q");
    FCITX_ASSERT((fx.keyEvents() == std::vector<KeyEventRecord>{
                     {false, 1000, expected.sym()},
                     {true, 1000, expected.sym()}}));
    ++cases;
}

// 5. Invalid syntax and invalid metadata both fall back to the built-in
// arrays; the mode stays as requested.
void checkInvalidData(Fixture &fx) {
    const char *invalid[] = {"not JSON", badMetadataLayout};
    for (const char *text : invalid) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 6. A layer with a skipped key class, a key that cannot be generated or a
// non-positive width is never adopted as a partial success.
void checkNoPartialAdoption(Fixture &fx) {
    const char *partial[] = {unknownClassLayout, keyGenFailLayout,
                             badWidthLayout};
    for (const char *text : partial) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1")); // no partial JSON keys
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "jx"));
    }
    ++cases;
}

// 7. Text loads from JSON but Mark is broken (a skipped key class or a
// missing layer): Mark falls back to its own built-in array while mode()
// stays Mark, and switching back still works.
void checkTextOkMarkFallback(Fixture &fx) {
    const char *markBroken[] = {unknownMarkClassLayout, missingMarkLayout};
    for (const char *text : markBroken) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text); // only layer 1 is broken
        UsKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1")); // layer 0 is valid
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    }
    ++cases;
}

// 8. An invalid user file must not fall through to a valid lower-priority
// file with the same name: the built-in array is used instead.
void checkInvalidUserBeatsLowerPriority(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.systemLayout(), validLayout);
    fx.write(fx.userLayout(), "not JSON");
    UsKeyboard keyboard;
    keyboard.updateKeys();
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    ++cases;
}

// 9. The adopted keyboard keeps its parsed snapshot: rewriting the file
// under it does not change the arrays of an existing object.
void checkSnapshotImmutable(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    UsKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    fx.write(fx.userLayout(), variantLayout);
    keyboard.switchMode();
    FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()), "j,"));
    keyboard.switchMode();
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "k1") &&
                 !hasLabel(fx.labelKeyboard(), keyboard.keys(), "k,"));
    ++cases;
}

// 10. The real adopted data file through the full selection path, plus the
// real ModeSwitchKey click path: press alone must not switch, the release
// must switch layers, and the JSON keys of both layers must be complete.
void checkRealDataClickPath(Fixture &fx) {
    const std::string source =
        std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
        "virtualkeyboardui-us.json";
    fx.clearLayouts();
    fx.write(fx.userLayout(), readSourceFile(source));
    const size_t textCount = layerKeyCount(source, 0);
    const size_t markCount = layerKeyCount(source, 1);
    FCITX_ASSERT(textCount > 0 && markCount > 0);

    auto vk = fx.keyboard();
    auto *keyboard = fx.us(*vk);
    FCITX_ASSERT(keyboard->mode() == UsKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    FCITX_ASSERT(!strcmp(vk->keys()[0]->label(fx.labelKeyboard()), "q"));

    // Press: the mode and the array must not change.
    auto *switchKey = vk->keys()[switchKeyIndex(vk->keys())].get();
    switchKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(keyboard->mode() == UsKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    // Release: the clicked key is deleted by the switch it triggers.
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(!vk->pushingKey());
    FCITX_ASSERT(keyboard->mode() == UsKeyboardMode::Mark);
    FCITX_ASSERT(vk->keys().size() == markCount);
    // switchKeyIndex() only accepts the JSON-generated ModeSwitchKey: the
    // built-in arrays carry UsModeSwitchKey instead, so finding one here
    // (and the matching layer counts) proves both layers are JSON-derived.
    // The Mark layer also carries a connected ModeSwitchKey: switch back.
    auto *backKey = vk->keys()[switchKeyIndex(vk->keys())].get();
    backKey->setRegion(0, 0);
    FCITX_ASSERT(vk->click(nullptr, 10, 10, false));
    FCITX_ASSERT(vk->click(nullptr, 10, 10, true));
    FCITX_ASSERT(keyboard->mode() == UsKeyboardMode::Text);
    FCITX_ASSERT(vk->keys().size() == textCount);
    ++cases;
}

bool hasModeSwitchKey(const std::vector<std::unique_ptr<VirtualKey>> &keys) {
    return std::any_of(keys.begin(), keys.end(), [](const auto &key) {
        return dynamic_cast<ModeSwitchKey *>(key.get()) != nullptr;
    });
}

// 11. Metadata defects: missing or non-object Keyboard, non-string label,
// numberOfLayers disagreeing with layerOffset, an offset outside the rows, a
// non-integer offset and non-ascending offsets. Nothing is adopted, so both
// layers fall back to the built-in arrays with mode intact.
void checkMetadataRejected(Fixture &fx) {
    const char *bad[] = {
        noKeyboardLayout, keyboardNotObjectLayout, labelNotStringLayout,
        layerCountMismatchLayout, offsetOutOfRangeLayout, offsetNotIntLayout,
        offsetNotAscendingLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j,"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 12. ModeSwitchKey state count, label types and a present mode array. The
// state-count mismatch would otherwise reach SwitchKey::fillLayout() as
// stateLabel() beyond the label vector, so rejection must happen before the
// keys are adopted: no JSON ModeSwitchKey appears in either array.
void checkModeSwitchRejected(Fixture &fx) {
    const char *bad[] = {
        stateCountMismatchLayout, stateThreeLayout, stateLabelNotStringLayout,
        stateLabelEmbeddedNulLayout, modeCountMismatchLayout,
        modeNotObjectLayout, modeBadLabelLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasModeSwitchKey(keyboard.keys()));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasModeSwitchKey(keyboard.keys()));
        // headless fillLayout on the fallback arrays: the built-in switch key
        // draws its own two states and never reads a JSON label vector.
        auto vk = fx.keyboard();
        auto *jsonKeyboard = fx.us(*vk);
        FCITX_ASSERT(jsonKeyboard->mode() == UsKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), *jsonKeyboard);
        GObjectUniquePtr<PangoLayout> layout(pango_layout_new(fx.pango.get()));
        // PangoAttrList is not a GObject: it must be released with
        // pango_attr_list_unref, not g_object_unref.
        fcitx::UniqueCPtr<PangoAttrList, pango_attr_list_unref> attrs(
            pango_attr_list_new());
        FCITX_ASSERT(layout && attrs);
        // fillLayout is protected on VirtualKey but public on SwitchKey,
        // which is the override that reads stateLabel().
        for (const auto &key : vk->keys()) {
            if (auto *switchKey = dynamic_cast<SwitchKey *>(key.get())) {
                switchKey->fillLayout(vk.get(), layout.get(), attrs.get());
            }
        }
        FCITX_ASSERT(pango_layout_get_text(layout.get()) != nullptr);
    }
    ++cases;
}

// 13. Classes the general loader can build but US must not adopt: language
// specific keys, CustomModeSwitchKey, a case variant and a general key US
// does not use. The Text layer falls back to the built-in array while the
// untouched Mark layer still comes from JSON.
void checkDisallowedKeyClasses(Fixture &fx) {
    const char *bad[] = {
        pinyinKeyLayout, chewingKeyLayout, anthyKeyLayout,
        customSwitchKeyLayout, lowercaseClassLayout, emptyKeyLayout};
    for (const char *text : bad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j "));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j3"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "jC"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "jE"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        FCITX_ASSERT(keyboard.keys().size() == 2);
        FCITX_ASSERT(dynamic_cast<MarkKey *>(keyboard.keys()[0].get()) &&
                     !strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "j,"));
        FCITX_ASSERT(hasModeSwitchKey(keyboard.keys()));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
        expectBuiltinText(fx.labelKeyboard(), keyboard);
    }
    ++cases;
}

// 14. Constructor preconditions. Defects in the Mark layer keep the JSON Text
// layer and fall back to the built-in Mark array; an overflowing code in the
// Text layer falls back to the built-in Text array.
void checkBadConstructorArguments(Fixture &fx) {
    const char *markBad[] = {
        markCodeWithoutKeyNameLayout, markWithShiftWithoutKeyNameLayout,
        markEmptyKeyNameWithoutCodeLayout, numberCodeOverflowLayout};
    for (const char *text : markBad) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.keys().size() == 2); // the valid JSON Text layer
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        expectBuiltinMark(fx.labelKeyboard(), keyboard);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j,"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j3"));
    }
    fx.clearLayouts();
    fx.write(fx.userLayout(), normalCodeOverflowLayout);
    UsKeyboard keyboard;
    keyboard.updateKeys();
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
    FCITX_ASSERT(keyboard.keys().size() == 2);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j,"));
    ++cases;
}

// 15. The safe keycode-first MarkKey form stays accepted: an empty keyName
// with a non-zero code is generated, not rejected.
void checkMarkCodeFirstAccepted(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), markCodeFirstLayout);
    UsKeyboard keyboard;
    keyboard.updateKeys();
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
    FCITX_ASSERT(keyboard.keys().size() == 2);
    auto *mark = dynamic_cast<MarkKey *>(keyboard.keys()[0].get());
    FCITX_ASSERT(mark &&
                 !strcmp(mark->label(fx.labelKeyboard()), "j,"));
    ++cases;
}

// The fetch runs in a bounded child process: alarm(5) is the upper bound, so
// a blocking read cannot keep the test running, and abnormal termination or a
// non-zero status is a failure, never a success.
void expectBoundedFallback(Fixture &fx) {
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Text);
        FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "q"));
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
        keyboard.switchMode();
        FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
        FCITX_ASSERT(!strcmp(keyboard.keys()[0]->label(fx.labelKeyboard()),
                             "["));
        // _exit(): the inherited Core allocations are not reported as leaks.
        _exit(0);
    }
    int status = 0;
    FCITX_ASSERT(waitpid(pid, &status, 0) == pid);
    FCITX_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

// 16. A FIFO, a directory and a broken symlink at the user path must not stop
// the fetch and must not fall through to the valid lower-priority file with
// the same name. Per the adopted spec the first existing entry is pinned: a
// broken symlink is an existing entry, its open() fails with ENOENT, and the
// built-in arrays are used. (The earlier "broken symlink adopts the lower
// file" expectation is corrected to this approved spec.)
void checkNonFileEntries(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.systemLayout(), systemLayoutText); // lower priority, valid

    fx.removeUserLayout();
    FCITX_ASSERT(mkfifo(fx.userLayout().c_str(), 0600) == 0);
    FCITX_ASSERT(stdfs::is_fifo(fx.userLayout()));
    expectBoundedFallback(fx); // a blocking read would hit alarm(5)
    fx.removeUserLayout();

    FCITX_ASSERT(stdfs::create_directories(fx.userLayout()));
    UsKeyboard dirKeyboard;
    dirKeyboard.updateKeys(); // pinned entry; S_ISREG rejects before any read
    expectBuiltinText(fx.labelKeyboard(), dirKeyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), dirKeyboard.keys(), "s1"));
    dirKeyboard.switchMode();
    FCITX_ASSERT(dirKeyboard.mode() == UsKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), dirKeyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), dirKeyboard.keys(), "s,"));
    fx.removeUserLayout();

    std::error_code ignored;
    stdfs::create_symlink(fx.userLayout() + ".missing", fx.userLayout(),
                          ignored);
    FCITX_ASSERT(!ignored);
    FCITX_ASSERT(stdfs::is_symlink(fx.userLayout()));
    UsKeyboard linkKeyboard;
    linkKeyboard.updateKeys(); // existing broken symlink: pinned, built-in
    expectBuiltinText(fx.labelKeyboard(), linkKeyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), linkKeyboard.keys(), "s1"));
    linkKeyboard.switchMode();
    FCITX_ASSERT(linkKeyboard.mode() == UsKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), linkKeyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), linkKeyboard.keys(), "s,"));
    fx.removeUserLayout();
    ++cases;
}

// 17. hasRoot() means a JSON array root: object, string, number and JSON null
// roots are all false, an array root is true.
void checkHasRootContract(Fixture &fx) {
    const char *nonArray[] = {
        R"JSON({"Keyboard":{"label":"US"}})JSON",
        R"JSON("just a string")JSON",
        R"JSON(42)JSON",
        R"JSON(null)JSON"};
    for (const char *text : nonArray) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), text);
        KeyboardLayout layout(fx.userLayout().c_str());
        FCITX_ASSERT(!layout.hasRoot());
    }
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    KeyboardLayout layout(fx.userLayout().c_str());
    FCITX_ASSERT(layout.hasRoot());
    ++cases;
}

// 18. Headless Pango drawing of the JSON-generated ModeSwitchKey: both state
// labels are drawn and the current one is marked, for Text and for Mark.
void checkFillLayoutHeadless(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    auto vk = fx.keyboard();
    auto *keyboard = fx.us(*vk);
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard->keys(), "j1"));
    GObjectUniquePtr<PangoLayout> layout(pango_layout_new(fx.pango.get()));
    // PangoAttrList is not a GObject: it must be released with
    // pango_attr_list_unref, not g_object_unref.
    fcitx::UniqueCPtr<PangoAttrList, pango_attr_list_unref> attrs(
        pango_attr_list_new());
    FCITX_ASSERT(layout && attrs);

    auto *switchKey =
        dynamic_cast<SwitchKey *>(vk->keys()[switchKeyIndex(vk->keys())].get());
    FCITX_ASSERT(switchKey);
    switchKey->fillLayout(vk.get(), layout.get(), attrs.get());
    const char *text = pango_layout_get_text(layout.get());
    FCITX_ASSERT(text && strstr(text, "A") && strstr(text, "#"));

    keyboard->switchMode();
    FCITX_ASSERT(keyboard->mode() == UsKeyboardMode::Mark);
    switchKey =
        dynamic_cast<SwitchKey *>(vk->keys()[switchKeyIndex(vk->keys())].get());
    FCITX_ASSERT(switchKey);
    switchKey->fillLayout(vk.get(), layout.get(), attrs.get());
    text = pango_layout_get_text(layout.get());
    FCITX_ASSERT(text && strstr(text, "A") && strstr(text, "#"));
    ++cases;
}

// 19. Scan priority per the adopted spec: the first existing entry is pinned.
// A valid user file wins over a valid system file; a missing user entry falls
// through to the system file; a broken symlink, a directory and an unreadable
// file pin the user entry and fall back to the built-in arrays, never to the
// lower-priority same-name file. User JSON carries j1 labels, the system
// fixture s1 labels, the built-in arrays start with q / [.
void checkScanPriority(Fixture &fx) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), validLayout);
    fx.write(fx.systemLayout(), systemLayoutText);
    UsKeyboard user;
    user.updateKeys(); // user entry wins
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), user.keys(), "j1"));
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), user.keys(), "s1"));

    fx.removeUserLayout();
    UsKeyboard lower;
    lower.updateKeys(); // no user entry: the system entry is adopted
    FCITX_ASSERT(hasLabel(fx.labelKeyboard(), lower.keys(), "s1"));
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), lower.keys(), "j1"));

    std::error_code ignored;
    stdfs::create_symlink(fx.userLayout() + ".missing", fx.userLayout(),
                          ignored);
    FCITX_ASSERT(!ignored);
    UsKeyboard link;
    link.updateKeys(); // existing broken symlink: pinned, built-in arrays
    expectBuiltinText(fx.labelKeyboard(), link);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), link.keys(), "s1"));
    fx.removeUserLayout();

    FCITX_ASSERT(stdfs::create_directories(fx.userLayout()));
    UsKeyboard dir;
    dir.updateKeys(); // pinned entry, not a regular file: built-in arrays
    expectBuiltinText(fx.labelKeyboard(), dir);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), dir.keys(), "s1"));
    fx.removeUserLayout();

    fx.write(fx.userLayout(), "not JSON");
    UsKeyboard bad;
    bad.updateKeys(); // pinned entry with unparsable data: built-in arrays
    expectBuiltinText(fx.labelKeyboard(), bad);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), bad.keys(), "s1"));

    // An entry whose open() fails with EACCES cannot be proven missing, so it
    // stays pinned and falls back to the built-in arrays instead of reaching
    // the system file. Reproducible only as a non-root user; root ignores the
    // 0000 mode and would adopt the user file itself.
    if (geteuid() != 0) {
        FCITX_ASSERT(::chmod(fx.userLayout().c_str(), 0000) == 0);
        UsKeyboard unreadable;
        unreadable.updateKeys();
        expectBuiltinText(fx.labelKeyboard(), unreadable);
        FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), unreadable.keys(), "s1"));
        fx.removeUserLayout();
    }
    ++cases;
}

// A rejected fetch must show the built-in arrays in both modes: the first
// label identifies them, and neither JSON fixture label appears.
void expectBuiltInForBytes(Fixture &fx, const std::string &text) {
    fx.clearLayouts();
    fx.write(fx.userLayout(), text);
    UsKeyboard keyboard;
    keyboard.updateKeys();
    expectBuiltinText(fx.labelKeyboard(), keyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    keyboard.switchMode();
    FCITX_ASSERT(keyboard.mode() == UsKeyboardMode::Mark);
    expectBuiltinMark(fx.labelKeyboard(), keyboard);
    FCITX_ASSERT(!hasLabel(fx.labelKeyboard(), keyboard.keys(), "j,"));
}

// 20. Parse completion: the adopted document must be a completed parse whose
// root is a JSON array, and only JSON whitespace may follow the root. A valid
// array is accepted with no trailing byte and with trailing space/tab/CR/LF;
// trailing garbage, a second JSON document, an embedded NUL followed by data,
// a truncated input, empty or whitespace-only input and a non-array root are
// rejected.
void checkParseCompletion(Fixture &fx) {
    for (const char *trailing : {"", " ", "\t", "\r\n", " \t\r\n"}) {
        fx.clearLayouts();
        fx.write(fx.userLayout(), std::string(validLayout) + trailing);
        UsKeyboard keyboard;
        keyboard.updateKeys();
        FCITX_ASSERT(hasLabel(fx.labelKeyboard(), keyboard.keys(), "j1"));
    }
    expectBuiltInForBytes(fx, std::string(validLayout) + "junk");
    expectBuiltInForBytes(fx, std::string(validLayout) + "\n[1,2]");
    expectBuiltInForBytes(fx, std::string(validLayout) + std::string("\0tail", 5));
    expectBuiltInForBytes(fx, truncatedLayout);
    expectBuiltInForBytes(fx, "");
    expectBuiltInForBytes(fx, "   \t\r\n");
    expectBuiltInForBytes(fx, R"JSON({"Keyboard":{"label":"US"}})JSON");
    ++cases;
}

} // namespace

int main() {
    Fixture fx;
    checkBuiltinFallback(fx);
    checkValidJson(fx);
    checkTextMarkText(fx);
    checkKeyDispatch(fx);
    checkInvalidData(fx);
    checkNoPartialAdoption(fx);
    checkTextOkMarkFallback(fx);
    checkInvalidUserBeatsLowerPriority(fx);
    checkSnapshotImmutable(fx);
    checkRealDataClickPath(fx);
    checkMetadataRejected(fx);
    checkModeSwitchRejected(fx);
    checkDisallowedKeyClasses(fx);
    checkBadConstructorArguments(fx);
    checkMarkCodeFirstAccepted(fx);
    checkNonFileEntries(fx);
    checkHasRootContract(fx);
    checkFillLayoutHeadless(fx);
    checkScanPriority(fx);
    checkParseCompletion(fx);
    fx.clearLayouts();
    std::cout << "US keyboard connection: " << cases << " cases passed\n";
    return 0;
}
