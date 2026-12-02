/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Contract test for the constructor preconditions that the strict language
 * loader (loadLayerStrict -> validateLanguageMetadata /
 * validateLanguageKeyRows -> languageKeyMembers) checks before generating
 * Pinyin, Chewing and Anthy specific keys, and for the metadata policy
 * separating the ModeSwitchKey-required languages from the Anthy shape.
 * Headless: a
 * temporary
 * JSON file and the loader only. No language keyboard is connected yet, so
 * the probe calls loadLayerStrict() directly with a test-side allowed-class
 * set, the same derivation pattern as FetchProbe in testkeyboardfetch.cpp.
 *
 * Only generation is checked here. click()/label() behaviour that needs a
 * PinyinKeyboard or ChewingKeyboard state (candidate selection, preedit,
 * mode and toggle switching) is checked when those languages are connected.
 * The rejection of these classes by the US and Custom allowed-class sets is
 * production behaviour and stays covered by testkeyboardus.cpp and
 * testkeyboardcustom.cpp; case "class gate" below only re-checks that the
 * gate itself still runs before any member check.
 *
 * The Anthy cases use the explicit AnthyNoModeSwitchKey metadata policy
 * (the standard ja.json shape: no ModeSwitchKey metadata block, because
 * the Anthy*SwitchKey classes read the AnthyKeyboard state directly) and
 * the same derivation probe. Generation only: AnthyMarkKey::label(),
 * AnthyKanaKey::label() and AnthyKanaNumPadKey::click() require an
 * AnthyKeyboard state, so no label()/click() is called on a foreign
 * VirtualKeyboard here; dispatch, IM synchronisation and state switching
 * stay with the later Anthy connection.
 *
 * The empty-string decisions asserted here follow the constructors:
 * ChewingNumberKey needs a non-empty label and keyName (NULL would reach
 * std::string, and an empty name_ dispatches "None" instead of the number
 * that candidate selection relies on), ChewingNumPadKey needs a non-empty
 * label (it is the commit text and the key name), and the argument-free
 * switch/space/enter/toggle keys require no members at all because their
 * constructors take nothing and override label(). For Anthy: AnthyMarkKey
 * needs non-empty keyName, label and zenkakuMark (the dispatch name and
 * the two displays of AnthyMarkKey::label(), never empty in the built-in
 * arrays), AnthyKanaKey needs a non-empty keyName but accepts empty
 * upperLabel/upperName (the current ja.json and the built-in JIS-kana
 * array use empty strings for keys without Shift information), and
 * AnthyKanaNumPadKey needs a non-empty label (its commit text and key
 * name).
 */
#include "virtualkeygeneral.h"
#include "virtualkeyboardanthy.h"
#include "virtualkeyboardchewing.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardpinyin.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

namespace {

int cases = 0;

// Reaches the strict entry point by derivation; the language keyboards
// themselves keep using their friend declarations.
class StrictLayerProbe : public KeyboardLayout {
public:
    explicit StrictLayerProbe(const std::string &path)
        : KeyboardLayout(path.c_str()) {}
    bool loadLayer(size_t layer, const std::set<std::string> &allowed,
                   int expectedStates) {
        return loadLayerStrict(layer, allowed, expectedStates);
    }
    // The Anthy metadata policy: no ModeSwitchKey metadata block. The
    // expectedStates argument of the strict entry point is unused under
    // that policy (the explicit policy, not a zero or negative state
    // count, is what decides the ModeSwitchKey checks), so this wrapper
    // passes a fixed 0.
    bool loadLayerAnthy(size_t layer, const std::set<std::string> &allowed) {
        return loadLayerStrict(layer, allowed, 0,
                               LanguageMetadataPolicy::AnthyNoModeSwitchKey);
    }
};

// One temporary document per case, removed when the case ends.
class TempJson {
public:
    explicit TempJson(const std::string &text) {
        char tmpl[] = "/tmp/opencode/vkl-languagekeys-XXXXXX";
        const int fd = mkstemp(tmpl);
        FCITX_ASSERT(fd >= 0);
        path_ = tmpl;
        std::ofstream stream(path_, std::ios::binary);
        stream << text;
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    ~TempJson() { std::remove(path_.c_str()); }
    TempJson(const TempJson &) = delete;
    TempJson &operator=(const TempJson &) = delete;
    const std::string &path() const { return path_; }

private:
    std::string path_;
};

// A one-layer document whose metadata matches expectedStates = 2, the shape
// both zh metadata blocks declare. No mode array: a language keyboard picks
// its own layers.
std::string document(const std::string &row) {
    return std::string(R"JSON([
 {"Keyboard":{"label":"ZH","languageCode":"zh_CN","numberOfLayers":1,"layerOffset":[1]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [)JSON") + row + R"JSON(]
])JSON";
}

// The classes a future zh connection would allow; used only to reach the
// member checks. The production per-language sets are unchanged and stay
// covered by the US/RU/KO/Custom tests.
const std::set<std::string> &zhProbeClasses() {
    static const std::set<std::string> classes = {
        "DummyKey",
        "ChewingNumberKey",   "ChewingNumPadKey",    "ChewingEnterKey",
        "ChewingModeSwitchKey", "ChewingSpaceKey",   "ChewingMarkToggleKey",
        "PinyinModeSwitchKey", "PinyinSpaceKey",     "PinyinEnterKey",
        "PinyinMarkToggleKey",
    };
    return classes;
}

// Loads the row strictly and requires the given result.
std::unique_ptr<StrictLayerProbe> checkRow(const std::string &row,
                                          bool expected) {
    TempJson json(document(row));
    auto probe = std::make_unique<StrictLayerProbe>(json.path());
    const bool result = probe->loadLayer(0, zhProbeClasses(), 2);
    FCITX_ASSERT(result == expected);
    ++cases;
    return probe;
}

template <typename T>
void requireKey(const std::unique_ptr<StrictLayerProbe> &probe, size_t index) {
    FCITX_ASSERT(index < probe->keys().size());
    FCITX_ASSERT(dynamic_cast<T *>(probe->keys()[index].get()) != nullptr);
}

template <typename T>
size_t countKeys(StrictLayerProbe &probe) {
    size_t count = 0;
    for (const auto &key : probe.keys()) {
        if (dynamic_cast<T *>(key.get()) != nullptr) {
            ++count;
        }
    }
    return count;
}

// The classes a future Anthy connection would allow: the general keys the
// bundled ja.json data uses plus the Anthy-specific classes, exactly. The
// generic ModeSwitchKey, the other languages' specific keys and
// CustomModeSwitchKey are excluded: Anthy state switching is done by the
// Anthy*SwitchKey classes reading the AnthyKeyboard state, and the
// production per-language sets stay covered by their own tests.
const std::set<std::string> &anthyProbeClasses() {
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

// A one-layer document in the standard ja.json metadata shape: no
// ModeSwitchKey block. Only usable with the Anthy policy.
std::string anthyDocument(const std::string &row) {
    return std::string(R"JSON([
 {"Keyboard":{"label":"JA","languageCode":"ja","numberOfLayers":1,"layerOffset":[1]}},
 [)JSON") + row + R"JSON(]
])JSON";
}

// Loads the row strictly under the Anthy policy and requires the given
// result.
std::unique_ptr<StrictLayerProbe> checkAnthyRow(const std::string &row,
                                               bool expected) {
    TempJson json(anthyDocument(row));
    auto probe = std::make_unique<StrictLayerProbe>(json.path());
    const bool result = probe->loadLayerAnthy(0, anthyProbeClasses());
    FCITX_ASSERT(result == expected);
    ++cases;
    return probe;
}

// A six-layer document in the standard ja.json metadata shape (no
// ModeSwitchKey block), one row per layer, exercising the classes the
// Anthy policy must accept. The NormalKey metadata block mirrors the one
// the bundled ja.json carries: without the useLabelAsKeyName default
// pushNormalKey() generates no plain NormalKey at all.
std::string anthySixLayerDocument() {
    return R"JSON([
 {"Keyboard":{"label":"JA","languageCode":"ja","numberOfLayers":6,"layerOffset":[1,2,3,4,5,6]},
  "NormalKey":{"width":60.0,"useLabelAsKeyName":true}},
 [{"class":"NormalKey","code":24,"upperLabel":"Q"},"q"],
 [{"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},","],
 [{"class":"NumberKey"},"5"],
 [{"class":"MarkKey","keyName":"period"},"."],
 [{"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":"","isNumberKey":true},"ぬ"],
 [{"class":"AnthyKanaNumPadKey"},"7",{"class":"ZenkakuHankakuKey"},"全角",{"class":"AnthyModeSwitchKey"},"A#",{"class":"AnthyNumpadModeSwitchKey"},"#S",{"class":"AnthyTypingMethodSwitchKey"},"ローマ字",{"class":"AnthyInputModeSwitchKey"},"あ"]
])JSON";
}

} // namespace

int main() {
    std::cout << "TEST ChewingNumberKey valid form generates" << std::endl;
    {
        auto probe = checkRow(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")",
            true);
        requireKey<ChewingNumberKey>(probe, 0);
    }

    std::cout << "TEST ChewingNumPadKey valid form generates" << std::endl;
    {
        auto probe = checkRow(R"({"class":"ChewingNumPadKey"},"7")", true);
        requireKey<ChewingNumPadKey>(probe, 0);
    }

    std::cout << "TEST argument-free Pinyin/Chewing keys generate"
              << std::endl;
    {
        // No member is required on these classes: their constructors take
        // nothing and their label() is fixed. A following label string is
        // still what makes the loader generate the key at all.
        auto probe = checkRow(
            R"({"class":"PinyinModeSwitchKey"},"A#")"
            R"(,{"class":"PinyinSpaceKey"},"空格")"
            R"(,{"class":"PinyinEnterKey"},"确认")"
            R"(,{"class":"PinyinMarkToggleKey"},"更多")"
            R"(,{"class":"ChewingModeSwitchKey"},"注#")"
            R"(,{"class":"ChewingSpaceKey"},"空格")"
            R"(,{"class":"ChewingEnterKey"},"換行")"
            R"(,{"class":"ChewingMarkToggleKey"},"更多")",
            true);
        requireKey<PinyinModeSwitchKey>(probe, 0);
        requireKey<PinyinSpaceKey>(probe, 1);
        requireKey<PinyinEnterKey>(probe, 2);
        requireKey<PinyinMarkToggleKey>(probe, 3);
        requireKey<ChewingModeSwitchKey>(probe, 4);
        requireKey<ChewingSpaceKey>(probe, 5);
        requireKey<ChewingEnterKey>(probe, 6);
        requireKey<ChewingMarkToggleKey>(probe, 7);
    }

    std::cout << "TEST argument-free key with empty label still generates"
              << std::endl;
    {
        // The label is unused by these constructors, so the general
        // empty-label allowance stays; no dummy member is demanded.
        auto probe = checkRow(R"({"class":"PinyinSpaceKey"},"")", true);
        requireKey<PinyinSpaceKey>(probe, 0);
    }

    std::cout << "TEST ChewingNumberKey code 0 follows the NormalKey contract"
              << std::endl;
    {
        // The constructor takes uint32_t and KeyByNameAndCode falls back to
        // the key name; the existing strict NormalKey check also allows a
        // present code of 0, so this stays accepted.
        auto probe = checkRow(
            R"({"class":"ChewingNumberKey","code":0,"keyName":"1"},"ㄅ")",
            true);
        requireKey<ChewingNumberKey>(probe, 0);
    }

    std::cout << "TEST ChewingNumberKey keyName defects rejected" << std::endl;
    // Missing, null, non-string, embedded NUL and empty keyName: the first
    // four would hand NULL or a truncated value to std::string, and an
    // empty name_ would dispatch "None" instead of the number.
    checkRow(R"({"class":"ChewingNumberKey","code":10},"ㄅ")", false);
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":null},"ㄅ")",
             false);
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":1},"ㄅ")",
             false);
    checkRow(
        R"({"class":"ChewingNumberKey","code":10,"keyName":"1\u0000x"},"ㄅ")",
        false);
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":""},"ㄅ")",
             false);

    std::cout << "TEST ChewingNumberKey code defects rejected" << std::endl;
    // pushKey() reads code unconditionally and narrows it through int, so a
    // missing, non-integer, negative or out-of-range value is rejected, the
    // same contract as the existing strict NormalKey check.
    checkRow(R"({"class":"ChewingNumberKey","keyName":"1"},"ㄅ")", false);
    checkRow(R"({"class":"ChewingNumberKey","code":"10","keyName":"1"},"ㄅ")",
             false);
    checkRow(R"({"class":"ChewingNumberKey","code":-1,"keyName":"1"},"ㄅ")",
             false);
    checkRow(R"({"class":"ChewingNumberKey","code":2147483648,"keyName":"1"},"ㄅ")",
             false);

    std::cout << "TEST empty label rejected for the two number keys"
              << std::endl;
    // The label string is the display of ChewingNumberKey and the commit
    // text plus key name of ChewingNumPadKey; the built-in arrays never
    // leave them empty.
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"")",
             false);
    checkRow(R"({"class":"ChewingNumPadKey"},"")", false);

    std::cout << "TEST ChewingNumPadKey without a label string generates "
                 "nothing and fails strictly" << std::endl;
    checkRow(R"({"class":"ChewingNumPadKey"})", false);

    std::cout << "TEST a defective specific key fails the whole layer"
              << std::endl;
    {
        // A valid key before the defect must not turn the layer into a
        // partial success.
        checkRow(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")"
            R"(,{"class":"ChewingNumberKey","code":11},"ㄉ")",
            false);
    }

    std::cout << "TEST invalid width on a trailing specific key fails the "
                 "layer" << std::endl;
    {
        // The general width/scale check applies to specific keys too, and
        // the whole layer fails instead of applying the bad geometry to an
        // earlier valid key.
        checkRow(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")"
            R"(,{"class":"ChewingNumberKey","code":11,"keyName":"2","width":-5},"ㄉ")",
            false);
    }

    std::cout << "TEST class gate still runs before any member check"
              << std::endl;
    {
        // A set without ChewingNumberKey (the shape of the current US/RU/KO
        // and Custom sets) rejects the key before its members matter. The
        // production sets themselves are exercised by testkeyboardus.cpp
        // (PinyinSpaceKey/ChewingNumberKey fixtures) and
        // testkeyboardcustom.cpp.
        TempJson json(document(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")"));
        StrictLayerProbe probe(json.path());
        FCITX_ASSERT(!probe.loadLayer(0, {"DummyKey"}, 2));
        ++cases;
    }

    // ---- Anthy metadata policy ----

    std::cout << "TEST Anthy policy loads a six-layer document without "
                 "ModeSwitchKey metadata" << std::endl;
    {
        TempJson json(anthySixLayerDocument());
        StrictLayerProbe probe(json.path());
        for (size_t layer = 0; layer < 6; ++layer) {
            FCITX_ASSERT(probe.loadLayerAnthy(layer, anthyProbeClasses()));
            FCITX_ASSERT(!probe.keys().empty());
        }
        ++cases;
    }

    std::cout << "TEST the same document is rejected by the existing-language "
                 "policy" << std::endl;
    {
        // ModeSwitchKey metadata stays required under the default policy:
        // the Anthy shape never reaches the existing language keyboards.
        TempJson json(anthySixLayerDocument());
        StrictLayerProbe probe(json.path());
        for (size_t layer = 0; layer < 6; ++layer) {
            FCITX_ASSERT(!probe.loadLayer(layer, anthyProbeClasses(), 2));
        }
        ++cases;
    }

    std::cout << "TEST the existing-language ModeSwitchKey requirements stay"
              << std::endl;
    {
        // expectedStates must still match the metadata state count (the
        // document() helper declares numberOfStates 2).
        TempJson json(document(R"({"class":"PinyinSpaceKey"},"A#")"));
        StrictLayerProbe probe(json.path());
        FCITX_ASSERT(!probe.loadLayer(0, zhProbeClasses(), 3));
        ++cases;
        // numberOfStates must also match its own stateLabel array.
        TempJson mismatch(R"JSON([
 {"Keyboard":{"label":"ZH","languageCode":"zh_CN","numberOfLayers":1,"layerOffset":[1]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#","S"]}},
 [{"class":"PinyinSpaceKey"},"A#"]
])JSON");
        StrictLayerProbe strictMismatch(mismatch.path());
        FCITX_ASSERT(!strictMismatch.loadLayer(0, zhProbeClasses(), 2));
        ++cases;
    }

    std::cout << "TEST the Anthy policy still rejects invalid Keyboard and "
                 "offsets" << std::endl;
    {
        // The common metadata checks are shared by both policies.
        TempJson noLabel(R"JSON([
 {"Keyboard":{"languageCode":"ja","numberOfLayers":1,"layerOffset":[1]}},
 [{"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},","]
])JSON");
        StrictLayerProbe probe(noLabel.path());
        FCITX_ASSERT(!probe.loadLayerAnthy(0, anthyProbeClasses()));
        ++cases;
        TempJson badOffsets(R"JSON([
 {"Keyboard":{"label":"JA","languageCode":"ja","numberOfLayers":2,"layerOffset":[1,1]}},
 [{"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},","],
 [{"class":"AnthyMarkKey","keyName":"period","zenkakuMark":"。"},"."]
])JSON");
        StrictLayerProbe offsetsProbe(badOffsets.path());
        FCITX_ASSERT(!offsetsProbe.loadLayerAnthy(0, anthyProbeClasses()));
        ++cases;
    }

    std::cout << "TEST the Anthy policy rejects the generic ModeSwitchKey"
              << std::endl;
    {
        // Policy and allowed-class set must not contradict each other: the
        // Anthy policy has no ModeSwitchKey metadata, so a generic
        // ModeSwitchKey in the allowed set is rejected before anything is
        // generated.
        auto allowed = anthyProbeClasses();
        allowed.insert("ModeSwitchKey");
        TempJson json(anthyDocument(
            R"({"class":"NormalKey","code":24,"upperLabel":"Q"},"q")"));
        StrictLayerProbe probe(json.path());
        FCITX_ASSERT(!probe.loadLayerAnthy(0, allowed));
        FCITX_ASSERT(probe.keys().empty());
        ++cases;
        // Without the contradiction the class gate rejects the class
        // itself: the Anthy allowed set does not contain it.
        checkAnthyRow(R"({"class":"ModeSwitchKey"},"A#")", false);
    }

    std::cout << "TEST a present ModeSwitchKey metadata block is rejected "
                 "under the Anthy policy" << std::endl;
    {
        // The contract is explicit: the Anthy shape has no ModeSwitchKey
        // block, and a present one (well-formed object or explicit null)
        // is rejected, not ignored.
        TempJson present(R"JSON([
 {"Keyboard":{"label":"JA","languageCode":"ja","numberOfLayers":1,"layerOffset":[1]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [{"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},","]
])JSON");
        StrictLayerProbe probe(present.path());
        FCITX_ASSERT(!probe.loadLayerAnthy(0, anthyProbeClasses()));
        ++cases;
        TempJson explicitNull(R"JSON([
 {"Keyboard":{"label":"JA","languageCode":"ja","numberOfLayers":1,"layerOffset":[1]},
  "ModeSwitchKey":null},
 [{"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},","]
])JSON");
        StrictLayerProbe nullProbe(explicitNull.path());
        FCITX_ASSERT(!nullProbe.loadLayerAnthy(0, anthyProbeClasses()));
        ++cases;
    }

    // ---- Anthy specific key arguments ----

    std::cout << "TEST AnthyMarkKey valid form generates" << std::endl;
    {
        auto probe = checkAnthyRow(
            R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},",")",
            true);
        requireKey<AnthyMarkKey>(probe, 0);
    }

    std::cout << "TEST AnthyMarkKey keyName and zenkakuMark defects rejected"
              << std::endl;
    // Missing, null, non-string, embedded NUL and empty keyName: the first
    // four reach std::string as NULL or a truncated/stringified value, and
    // an empty name_ dispatches "None". zenkakuMark is the full-width
    // display of AnthyMarkKey::label(); the built-in arrays never leave it
    // missing, empty or NUL-truncated.
    checkAnthyRow(R"({"class":"AnthyMarkKey","zenkakuMark":"、"},",")", false);
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":null,"zenkakuMark":"、"},",")",
             false);
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":1,"zenkakuMark":"、"},",")",
             false);
    checkAnthyRow(
        R"({"class":"AnthyMarkKey","keyName":"c\u0000x","zenkakuMark":"、"},",")",
        false);
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":"","zenkakuMark":"、"},",")",
             false);
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":"comma"},",")", false);
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":null},",")",
             false);
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":""},",")",
             false);
    checkAnthyRow(
        R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、\u0000x"},",")",
        false);

    std::cout << "TEST AnthyMarkKey empty label rejected" << std::endl;
    // The row string is hankakuMark_, the display shown while the zenkaku
    // state is off; the built-in arrays never leave it empty.
    checkAnthyRow(R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},"")",
             false);

    std::cout << "TEST AnthyKanaKey valid form generates" << std::endl;
    {
        auto probe = checkAnthyRow(
            R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"ぁ","upperName":"numbersign","isNumberKey":true},"ぬ")",
            true);
        requireKey<AnthyKanaKey>(probe, 0);
    }

    std::cout << "TEST AnthyKanaKey required member defects rejected"
              << std::endl;
    // keyName, upperLabel and upperName are read with
    // json_object_get_string() and passed to std::string: missing, null,
    // non-string or NUL-truncated values are rejected before generating.
    // An empty keyName would dispatch "None" and, for isNumberKey, is the
    // label shown while selecting candidates.
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"upperLabel":"ぁ","upperName":"numbersign"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":null,"upperLabel":"ぁ","upperName":"numbersign"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1\u0000x","upperLabel":"ぁ","upperName":"numbersign"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"","upperLabel":"ぁ","upperName":"numbersign"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperName":"numbersign"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":1,"upperName":"numbersign"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"ぁ"},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"ぁ","upperName":null},"ぬ")",
             false);

    std::cout << "TEST AnthyKanaKey isNumberKey omitted, true, false and "
                 "invalid types" << std::endl;
    {
        // Omitted keeps the existing contract: the 5-argument constructor
        // defaults isNumberKey to false (76 of the 96 bundled kana keys
        // use this form).
        auto omitted = checkAnthyRow(
            R"({"class":"AnthyKanaKey","code":24,"keyName":"q","upperLabel":"","upperName":"Q"},"ぬ")",
            true);
        requireKey<AnthyKanaKey>(omitted, 0);
        checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":"","isNumberKey":true},"ぬ")",
             true);
        checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":"","isNumberKey":false},"ぬ")",
             true);
        // pushAnthyKanaKey() skips the key for any other type, so the
        // strict path rejects it (an explicit null included, even though
        // the tolerant path treats it as the omitted case).
        checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":"","isNumberKey":"x"},"ぬ")",
             false);
        checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":"","isNumberKey":1},"ぬ")",
             false);
        checkAnthyRow(R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":"","isNumberKey":null},"ぬ")",
             false);
    }

    std::cout << "TEST AnthyKanaKey empty upperLabel and upperName accepted"
              << std::endl;
    {
        // The current ja.json and the built-in setTextJisKanaKeys() array
        // both use empty strings here for keys without Shift information:
        // that is a Shift-information gap in the data, not an unsafe
        // constructor argument, so generation stays accepted.
        auto probe = checkAnthyRow(
            R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":""},"ぬ")",
            true);
        requireKey<AnthyKanaKey>(probe, 0);
    }

    std::cout << "TEST AnthyKanaKey code defects rejected" << std::endl;
    // pushAnthyKanaKey() reads code unconditionally and narrows it through
    // int into the uint32_t parameter, so the NormalKey contract applies:
    // required, integer, inside the loader's int range. A present code of
    // 0 stays accepted like the other NormalKey forms.
    checkAnthyRow(R"({"class":"AnthyKanaKey","keyName":"1","upperLabel":"","upperName":""},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":"10","keyName":"1","upperLabel":"","upperName":""},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":-1,"keyName":"1","upperLabel":"","upperName":""},"ぬ")",
             false);
    checkAnthyRow(R"({"class":"AnthyKanaKey","code":2147483648,"keyName":"1","upperLabel":"","upperName":""},"ぬ")",
             false);
    {
        auto probe = checkAnthyRow(
            R"({"class":"AnthyKanaKey","code":0,"keyName":"1","upperLabel":"","upperName":""},"ぬ")",
            true);
        requireKey<AnthyKanaKey>(probe, 0);
    }

    std::cout << "TEST AnthyKanaNumPadKey valid, empty and NUL label"
              << std::endl;
    {
        // The row string is both the commit text and the key name
        // (AnthyKanaNumPadKey::click()); an empty one would commit
        // nothing and dispatch "None", and a NUL-truncated one is not the
        // intended digit.
        auto probe = checkAnthyRow(R"({"class":"AnthyKanaNumPadKey"},"7")",
                                   true);
        requireKey<AnthyKanaNumPadKey>(probe, 0);
        checkAnthyRow(R"({"class":"AnthyKanaNumPadKey"},"")", false);
        checkAnthyRow(R"({"class":"AnthyKanaNumPadKey"},"7\u0000x")", false);
    }

    std::cout << "TEST argument-free Anthy keys generate" << std::endl;
    {
        // Their constructors take nothing and their label() is fixed, so
        // no member is required; the following label string is still what
        // makes the loader generate the key at all.
        auto probe = checkAnthyRow(
            R"({"class":"ZenkakuHankakuKey"},"全角")"
            R"(,{"class":"AnthyModeSwitchKey"},"A#")"
            R"(,{"class":"AnthyNumpadModeSwitchKey"},"#S")"
            R"(,{"class":"AnthyTypingMethodSwitchKey"},"ローマ字")"
            R"(,{"class":"AnthyInputModeSwitchKey"},"あ")",
            true);
        requireKey<ZenkakuHankakuKey>(probe, 0);
        requireKey<AnthyModeSwitchKey>(probe, 1);
        requireKey<AnthyNumpadModeSwitchKey>(probe, 2);
        requireKey<AnthyTypingMethodSwitchKey>(probe, 3);
        requireKey<AnthyInputModeSwitchKey>(probe, 4);
    }

    std::cout << "TEST argument-free Anthy key with empty label still "
                 "generates" << std::endl;
    {
        // The label is unused by these constructors: no dummy member is
        // demanded.
        auto probe = checkAnthyRow(R"({"class":"ZenkakuHankakuKey"},"")",
                                   true);
        requireKey<ZenkakuHankakuKey>(probe, 0);
    }

    std::cout << "TEST a defective Anthy key fails the whole layer"
              << std::endl;
    {
        // A valid key before the defect must not turn the layer into a
        // partial success.
        checkAnthyRow(
            R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},",")"
            R"(,{"class":"AnthyMarkKey","keyName":"period"})"
            R"(,{"class":"AnthyMarkKey","keyName":"period","zenkakuMark":"。"},".")",
            false);
    }

    std::cout << "TEST existing-language and Custom sets still reject Anthy "
                 "keys" << std::endl;
    {
        // The zh probe set (the shape of the current per-language sets:
        // general keys plus one language's specific keys) rejects the
        // Anthy classes before any member check.
        TempJson json(document(
            R"({"class":"AnthyKanaKey","code":10,"keyName":"1","upperLabel":"","upperName":""},"ぬ")"));
        StrictLayerProbe probe(json.path());
        FCITX_ASSERT(!probe.loadLayer(0, zhProbeClasses(), 2));
        ++cases;
        TempJson mark(document(
            R"({"class":"AnthyMarkKey","keyName":"comma","zenkakuMark":"、"},",")"));
        StrictLayerProbe markProbe(mark.path());
        FCITX_ASSERT(!markProbe.loadLayer(0, {"DummyKey"}, 2));
        ++cases;
        // And the Anthy set excludes CustomModeSwitchKey.
        checkAnthyRow(R"({"class":"CustomModeSwitchKey"},"A#")", false);
    }

#ifdef VIRTUALKEYBOARDUI_KEYBOARDS_DIR
    std::cout << "TEST the bundled zh data passes the new preconditions"
              << std::endl;
    {
        // The adopted zh data must stay strictly loadable once a language
        // keyboard connects; this checks the data against the new member
        // checks without connecting one. The class sets below are exactly
        // the classes each file uses.
        struct RealData {
            const char *file;
            std::set<std::string> classes;
        };
        const std::vector<RealData> files = {
            {"virtualkeyboardui-zh_CN.json",
             {"NormalKey", "NumberKey", "MarkKey", "BackSpaceKey", "DummyKey",
              "ShiftToggleKey", "UpKey", "DownKey", "LeftKey", "RightKey",
              "LanguageSwitchKey", "EnterKey", "PinyinModeSwitchKey",
              "PinyinSpaceKey", "PinyinEnterKey", "PinyinMarkToggleKey"}},
            {"virtualkeyboardui-zh_TW.json",
             {"NormalKey", "MarkKey", "BackSpaceKey", "DummyKey", "UpKey",
              "DownKey", "LeftKey", "RightKey", "LanguageSwitchKey",
              "ChewingNumberKey", "ChewingNumPadKey", "ChewingEnterKey",
              "ChewingModeSwitchKey", "ChewingSpaceKey",
              "ChewingMarkToggleKey"}},
        };
        for (const auto &data : files) {
            const std::string path =
                std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) + data.file;
            StrictLayerProbe probe(path);
            FCITX_ASSERT(probe.hasRoot());
            // Both metadata blocks declare numberOfLayers 3 and
            // numberOfStates 2.
            for (size_t layer = 0; layer < 3; ++layer) {
                FCITX_ASSERT(probe.loadLayer(layer, data.classes, 2));
                FCITX_ASSERT(!probe.keys().empty());
            }
            ++cases;
        }
    }

    std::cout << "TEST the bundled ja data loads strictly under the Anthy "
                 "policy" << std::endl;
    {
        // The adopted ja.json is exactly the shape the Anthy policy is
        // defined for: six layers, no ModeSwitchKey metadata block, and
        // only the classes of the Anthy probe set. A future Anthy
        // connection must be able to load every layer strictly; this
        // checks the data against the new member checks without
        // connecting one. The metadata block declares numberOfLayers 6.
        const std::string path = std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
                                 "virtualkeyboardui-ja.json";
        StrictLayerProbe probe(path);
        FCITX_ASSERT(probe.hasRoot());
        for (size_t layer = 0; layer < 6; ++layer) {
            FCITX_ASSERT(probe.loadLayerAnthy(layer, anthyProbeClasses()));
            FCITX_ASSERT(!probe.keys().empty());
            for (const auto &key : probe.keys()) {
                // Every generated key keeps a finite positive width: the
                // NormalKey metadata default and the per-key width and
                // scale handling stay applied through the strict path.
                const double width = key->width();
                FCITX_ASSERT(std::isfinite(width) && width > 0.0);
            }
        }
        ++cases;
    }

    std::cout << "TEST the bundled ja data generates the Anthy key classes"
              << std::endl;
    {
        // Generation and ownership only: the counts below are the per-class
        // key counts of the bundled data, so the strict path must
        // instantiate every one of them (a skipped key would also fail the
        // layer, but the counts pin the class mix against a later data
        // edit). label()/click() need an AnthyKeyboard state and are not
        // called here; only the dynamic_cast type check is used.
        const std::string path = std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
                                 "virtualkeyboardui-ja.json";
        StrictLayerProbe probe(path);
        size_t kana = 0, mark = 0, numpad = 0, zenkaku = 0;
        size_t mode = 0, numpadMode = 0, typing = 0, inputMode = 0;
        for (size_t layer = 0; layer < 6; ++layer) {
            FCITX_ASSERT(probe.loadLayerAnthy(layer, anthyProbeClasses()));
            kana += countKeys<AnthyKanaKey>(probe);
            mark += countKeys<AnthyMarkKey>(probe);
            numpad += countKeys<AnthyKanaNumPadKey>(probe);
            zenkaku += countKeys<ZenkakuHankakuKey>(probe);
            mode += countKeys<AnthyModeSwitchKey>(probe);
            numpadMode += countKeys<AnthyNumpadModeSwitchKey>(probe);
            typing += countKeys<AnthyTypingMethodSwitchKey>(probe);
            inputMode += countKeys<AnthyInputModeSwitchKey>(probe);
        }
        FCITX_ASSERT(kana == 96);
        // 84 before the approved data corrections; the 4 NumberKey keys
        // (5/6/8/9) and the 6 MarkKey keys (period/exclam/question on the
        // two Mark layers) became AnthyMarkKey.
        FCITX_ASSERT(mark == 94);
        FCITX_ASSERT(numpad == 10);
        FCITX_ASSERT(zenkaku == 6);
        FCITX_ASSERT(mode == 6);
        FCITX_ASSERT(numpadMode == 6);
        FCITX_ASSERT(typing == 3);
        FCITX_ASSERT(inputMode == 3);
        ++cases;
    }

    std::cout << "TEST the corrected ja.json data names the built-in Anthy "
                 "values"
              << std::endl;
    {
        // The approved ja.json corrections, pinned as values: each entry is
        // the keyName, zenkakuMark or code that the built-in Anthy arrays
        // use for the same key, so the bundled data and the built-in arrays
        // stay comparable. The generation and dispatch of these keys under a
        // real AnthyKeyboard are checked by testkeyboardanthydata.
        // The empty upperLabel/upperName pairs are a known gap that this
        // round did not change, and their count stays pinned here.
        const std::string path = std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) +
                                 "virtualkeyboardui-ja.json";
        json_object *root = json_object_from_file(path.c_str());
        FCITX_ASSERT(root != nullptr);
        std::unique_ptr<json_object, decltype(&json_object_put)> owner(
            root, &json_object_put);
        auto isStringEquals = [](json_object *item, const char *name,
                                 const char *expected) {
            json_object *value = nullptr;
            return json_object_object_get_ex(item, name, &value) &&
                   json_object_is_type(value, json_type_string) &&
                   !strcmp(json_object_get_string(value), expected);
        };
        auto isCodeEquals = [](json_object *item, int expected) {
            json_object *value = nullptr;
            return json_object_object_get_ex(item, "code", &value) &&
                   json_object_is_type(value, json_type_int) &&
                   json_object_get_int(value) == expected;
        };
        size_t commaWrong = 0, commaCorrect = 0;
        size_t semicolonMiddle = 0, semicolonFull = 0;
        size_t kana8Old = 0, kana9Old = 0, kana0Old = 0;
        size_t kana8 = 0, kana9 = 0, kana0 = 0;
        size_t emptyUpperPair = 0;
        for (size_t i = 0; i < json_object_array_length(root); ++i) {
            json_object *row = json_object_array_get_idx(root, i);
            if (!json_object_is_type(row, json_type_array)) {
                continue; // the metadata object
            }
            for (size_t j = 0; j < json_object_array_length(row); ++j) {
                json_object *item = json_object_array_get_idx(row, j);
                if (!json_object_is_type(item, json_type_object)) {
                    continue;
                }
                json_object *klass = nullptr;
                if (!json_object_object_get_ex(item, "class", &klass) ||
                    !json_object_is_type(klass, json_type_string)) {
                    continue;
                }
                const char *klassName = json_object_get_string(klass);
                if (!strcmp(klassName, "AnthyMarkKey")) {
                    // The 、 key must be named "comma", as the built-in
                    // AnthyMarkKey("comma", ",", "、") is; no 、 key may
                    // stay named "period".
                    if (isStringEquals(item, "zenkakuMark", "\u3001")) {
                        if (isStringEquals(item, "keyName", "period")) {
                            ++commaWrong;
                        } else if (isStringEquals(item, "keyName", "comma")) {
                            ++commaCorrect;
                        }
                    }
                    // The semicolon keys must carry the full-width
                    // semicolon, not the middle dot of the old data.
                    if (isStringEquals(item, "keyName", "semicolon")) {
                        if (isStringEquals(item, "zenkakuMark", "\u30fb")) {
                            ++semicolonMiddle;
                        } else if (isStringEquals(item, "zenkakuMark",
                                                 "\uff1b")) {
                            ++semicolonFull;
                        }
                    }
                } else if (!strcmp(klassName, "AnthyKanaKey")) {
                    // The JIS-kana array uses code 17 for "8", 18 for "9"
                    // and 19 for "0"; the old data had 16, 17 and 18.
                    if (isStringEquals(item, "keyName", "8")) {
                        if (isCodeEquals(item, 16)) ++kana8Old;
                        if (isCodeEquals(item, 17)) ++kana8;
                    } else if (isStringEquals(item, "keyName", "9")) {
                        if (isCodeEquals(item, 17)) ++kana9Old;
                        if (isCodeEquals(item, 18)) ++kana9;
                    } else if (isStringEquals(item, "keyName", "0")) {
                        if (isCodeEquals(item, 18)) ++kana0Old;
                        if (isCodeEquals(item, 19)) ++kana0;
                    }
                    if (isStringEquals(item, "upperLabel", "") &&
                        isStringEquals(item, "upperName", "")) {
                        ++emptyUpperPair;
                    }
                }
            }
        }
        FCITX_ASSERT(commaWrong == 0);
        FCITX_ASSERT(commaCorrect == 4); // one per layer that shows 、
        FCITX_ASSERT(semicolonMiddle == 0);
        FCITX_ASSERT(semicolonFull == 2); // the two Mark layers
        FCITX_ASSERT(kana8Old == 0);
        FCITX_ASSERT(kana9Old == 0);
        FCITX_ASSERT(kana0Old == 0);
        FCITX_ASSERT(kana8 == 2); // the two Kana layers
        FCITX_ASSERT(kana9 == 2);
        FCITX_ASSERT(kana0 == 2);
        FCITX_ASSERT(emptyUpperPair == 24);
        ++cases;
    }
#endif

    std::cout << "ALL " << cases << " CASES PASSED" << std::endl;
    return 0;
}
