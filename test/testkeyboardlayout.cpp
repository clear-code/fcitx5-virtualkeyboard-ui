/*
 * SPDX-FileCopyrightText: 2024 Kentaro Hayashi <hayashi@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */

#include "testkeyboardutils.h"
#include "virtualkeyboard.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeygeneral.h"

int main() {

    KeyboardTester *tester = new KeyboardTester();

    // DummyKey
    std::cout << "TEST DummyKey" << std::endl;
    std::vector<fcitx::virtualkeyboardui::VirtualKey *> keys;
    keys.emplace_back(new fcitx::virtualkeyboardui::DummyKey());
    keys.back()->setCustomLayout(0.5);
    tester->testLoadKey(keys, "{\"class\":\"DummyKey\",\"scale\":0.5}");

    // NormalKey
    std::cout << "TEST NormalKey" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("й", 24, "Й", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"Й\"},\"й\"");
    std::cout << "TEST NormalKey width(int)" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("й", 24, "Й", false, 60.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(keys,
                        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":"
                        "\"Й\",\"width\": 60},\"й\"");
    std::cout << "TEST NormalKey width(double)" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("й", 24, "Й", false, 60.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(keys,
                        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":"
                        "\"Й\",\"width\": 60.0},\"й\"");

    // ModeSwitchKey
    std::cout << "TEST ModeSwitchKey" << std::endl;
    keys.clear();
    std::vector<std::string> labels;
    labels.push_back("A");
    keys.emplace_back(new fcitx::virtualkeyboardui::ModeSwitchKey("A#", 2, labels));
    keys.back()->setCustomLayout(2.0);
    tester->testLoadKey(keys,
                        "{\"class\":\"ModeSwitchKey\",\"scale\":2.0},\"A#\"");
    std::cout << "TEST ModeSwitchKey width" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::ModeSwitchKey("A#", 2, labels));
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys,
                        "{\"class\":\"ModeSwitchKey\",\"width\":100.0},\"A#\"");

    // ShiftToggleKey
    std::cout << "TEST ShiftToogleKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::ShiftToggleKey());
    // FIXME: don't ignore label
    tester->testLoadKey(keys, "{\"class\":\"ShiftToggleKey\"},\"⇧\"");
    std::cout << "TEST ShiftToogleKey(int)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::ShiftToggleKey(40.0));
    tester->testLoadKey(keys,
                        "{\"class\":\"ShiftToggleKey\",\"width\":40},\"⇧\"");
    std::cout << "TEST ShiftToogleKey(double)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::ShiftToggleKey(40.0));
    tester->testLoadKey(keys,
                        "{\"class\":\"ShiftToggleKey\",\"width\":40.0},\"⇧\"");

    // LanguageSwitchKey
    std::cout << "TEST LanguageSwitchKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::LanguageSwitchKey());
    tester->testLoadKey(keys, "{\"class\":\"LanguageSwitchKey\"},\"JP\"");
    // LanguageSwitchKey (width)
    std::cout << "TEST LanguageSwitchKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::LanguageSwitchKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(
        keys, "{\"class\":\"LanguageSwitchKey\", \"width\": 100.0},\"JP\"");

    // NumberKey
    std::cout << "TEST NumberKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::NumberKey("1", 10));
    tester->testLoadKey(keys, "{\"class\":\"NumberKey\",\"code\":10},\"1\"");
    std::cout << "TEST NumberKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::NumberKey("1", 10));
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(
        keys, "{\"class\":\"NumberKey\",\"code\":10,\"width\":100.0},\"1\"");

    // BackSpaceKey
    std::cout << "TEST BackSpaceKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::BackSpaceKey());
    tester->testLoadKey(keys, "{\"class\":\"BackSpaceKey\"},\"Back\"");
    std::cout << "TEST BackSpaceKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::BackSpaceKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(
        keys, "{\"class\":\"BackSpaceKey\",\"width\": 100.0},\"Back\"");

    // SpaceKey
    std::cout << "TEST SpaceKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::SpaceKey());
    keys.back()->setCustomLayout(2.0);
    tester->testLoadKey(keys, "{\"class\":\"SpaceKey\",\"scale\":2.0},\"\"");
    std::cout << "TEST SpaceKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::SpaceKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys, "{\"class\":\"SpaceKey\",\"width\":100.0},\"\"");

    // EnterKey
    std::cout << "TEST EnterKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::EnterKey());
    keys.back()->setCustomLayout(1.5);
    tester->testLoadKey(keys,
                        "{\"class\":\"EnterKey\",\"scale\":1.5},\"Enter\"");
    std::cout << "TEST EnterKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::EnterKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys,
                        "{\"class\":\"EnterKey\",\"width\":100.0},\"Enter\"");

    // MarkKey
    std::cout << "TEST MarkKey (label only)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::MarkKey("."));
    tester->setMarkKey("\"width\":60.0");
    tester->testLoadKey(keys, "{\"class\":\"MarkKey\"},\".\"");
    std::cout << "TEST MarkKey (label, keyName)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::MarkKey(".", "period"));
    tester->testLoadKey(keys,
                        "{\"class\":\"MarkKey\",\"keyName\":\"period\"},\".\"");
    std::cout << "TEST MarkKey (label, keyName, code, withShift)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::MarkKey(",", "comma", 61, true));
    tester->testLoadKey(keys,
                        "{\"class\":\"MarkKey\",\"keyName\":\"comma\",\"code\":"
                        "61, \"withShift\":true},\",\"");
    std::cout << "TEST MarkKey rouble sign (label)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::MarkKey("\u20BD"));
    tester->testLoadKey(keys, "{\"class\":\"MarkKey\"},\"\u20BD,\"");
    std::cout << "TEST MarkKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::MarkKey("."));
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys, "{\"class\":\"MarkKey\",\"width\":100.0},\".\"");
    std::cout << "TEST MarkKey (default width=50.0)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::MarkKey("."));
    keys.back()->setCustomWidth(50.0);
    tester->setMarkKey("\"width\":50.0");
    tester->testLoadKey(keys, "{\"class\":\"MarkKey\"},\".\"");
    tester->reset();

    // UpKey
    std::cout << "TEST UpKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::UpKey());
    tester->testLoadKey(keys, "{\"class\":\"UpKey\"},\"↑\"");
    std::cout << "TEST UpKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::UpKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys, "{\"class\":\"UpKey\",\"width\":100.0},\"↑\"");

    // DownKey
    std::cout << "TEST DownKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::DownKey());
    tester->testLoadKey(keys, "{\"class\":\"DownKey\"},\"↓\"");
    std::cout << "TEST DownKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::DownKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys, "{\"class\":\"DownKey\",\"width\":100.0},\"↓\"");

    // RightKey
    std::cout << "TEST RightKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::RightKey());
    tester->testLoadKey(keys, "{\"class\":\"RightKey\"},\"→\"");
    std::cout << "TEST RightKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::RightKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys, "{\"class\":\"RightKey\",\"width\":100.0},\"→\"");

    // LeftKey
    std::cout << "TEST LeftKey" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::LeftKey());
    tester->testLoadKey(keys, "{\"class\":\"LeftKey\"},\"←\"");
    std::cout << "TEST LeftKey (width)" << std::endl;
    keys.clear();
    keys.emplace_back(new fcitx::virtualkeyboardui::LeftKey());
    keys.back()->setCustomWidth(100.0);
    tester->testLoadKey(keys, "{\"class\":\"LeftKey\",\"width\":100.0},\"←\"");

    // Invalid key definitions.
    //
    // The layout_json argument below is the content of one row, so
    // "..." ] , [ "..." continues the same temporary JSON with a second row.
    // The last element of a row that is not the last row is marked as a line
    // break, which is how the newLine cases below are observed.

    // Unknown class with width and scale, and no key before it: no key is
    // added and the loader does not crash.
    std::cout << "TEST unknown class without a previous key" << std::endl;
    tester->testLoadInvalidKey(
        "{\"class\":\"UnknownKey\",\"width\":100.0,\"scale\":2.0},\"a\"",
        "unknown klass of key name: UnknownKey");

    // Unknown class with width and scale after a valid key: the key before it
    // keeps its own width and line break.
    std::cout << "TEST unknown class after a valid key" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"UnknownKey\",\"width\":100.0,\"scale\":2.0},\"b\"");

    // Known class that is not created because its conditions are not met
    // (ModeSwitchKey without stateLabel in the metadata).
    std::cout << "TEST ModeSwitchKey without state labels" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->setModeSwitchKey("");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"ModeSwitchKey\",\"width\":100.0,\"scale\":2.0},\"A#\"");

    // class missing, null or not a string: the properties object is diagnosed
    // and the key that would follow it is skipped.
    std::cout << "TEST properties object without class" << std::endl;
    tester->testLoadInvalidKey("{\"width\":50.0},\"a\"",
                               "class must be string");
    std::cout << "TEST properties object with null class" << std::endl;
    tester->testLoadInvalidKey("{\"class\":null},\"a\"",
                               "class must be string");
    std::cout << "TEST properties object with non-string class" << std::endl;
    tester->testLoadInvalidKey("{\"class\":123},\"a\"", "class must be string");

    // A row that starts with a key and has no class before it.
    std::cout << "TEST key without any class" << std::endl;
    tester->testLoadInvalidKey("\"a\"", "key data has no valid class");

    // An invalid class must not keep the class of the previous properties
    // object, and the next valid class must be read again.
    std::cout << "TEST class is not reused after an invalid class" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("c", 24, "C", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":null},\"b\","
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"C\"},\"c\"");

    // An invalid key at the end of a row must not move that row's line break
    // and scale to the key before it. The second row has no class, so its key
    // is skipped as well.
    std::cout << "TEST invalid key at the end of a row" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->setLayerOffset("1,3");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"UnknownKey\",\"scale\":2.0},\"b\"] , [\"c\"");

    // MarkKey rejects the key without pushing it when withShift is not a
    // boolean, code is not an integer, or keyName is not a string. The
    // branches are tried in that order, so every case below leaves the
    // fields checked before the target one absent.

    // Rejected MarkKey without a key before it: no key is added, no empty
    // keys_ is referenced, and the diagnosis is logged.
    std::cout << "TEST MarkKey with non-boolean withShift" << std::endl;
    tester->testLoadInvalidKey(
        "{\"class\":\"MarkKey\",\"withShift\":1},\".\"",
        "MarkKey.withShift must be boolean");
    std::cout << "TEST MarkKey with non-integer code" << std::endl;
    tester->testLoadInvalidKey(
        "{\"class\":\"MarkKey\",\"code\":\"x\"},\".\"",
        "MarkKey.code must be integer");
    std::cout << "TEST MarkKey with non-string keyName" << std::endl;
    tester->testLoadInvalidKey(
        "{\"class\":\"MarkKey\",\"keyName\":5},\".\"",
        "MarkKey.keyName must be string");

    // Rejected MarkKey with an explicit width and scale after a valid key:
    // the key count, class, label, width and line break of the key before
    // it do not change.
    std::cout << "TEST rejected MarkKey does not change the previous key"
              << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"MarkKey\",\"withShift\":1,\"width\":100.0,"
        "\"scale\":2.0},\".\"");
    std::cout << "TEST rejected MarkKey (code) does not change the "
                 "previous key"
              << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"MarkKey\",\"code\":\"x\",\"width\":100.0,"
        "\"scale\":2.0},\".\"");
    std::cout << "TEST rejected MarkKey (keyName) does not change the "
                 "previous key"
              << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"MarkKey\",\"keyName\":5,\"width\":100.0,"
        "\"scale\":2.0},\".\"");

    // A rejected MarkKey without its own width must not apply the MarkKey
    // default width from the metadata to the key before it. The default
    // width 60.0 differs from the previous key's width 50.0.
    std::cout << "TEST rejected MarkKey does not apply the default width"
              << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->setMarkKey("\"width\":60.0");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"MarkKey\",\"withShift\":1},\".\"");

    // A rejected MarkKey at the end of a row must not apply that row's
    // line break and scale to the key before it.
    std::cout << "TEST rejected MarkKey at the end of a row" << std::endl;
    keys.clear();
    keys.emplace_back(
        new fcitx::virtualkeyboardui::NormalKey("a", 24, "A", false, 50.0));
    tester->setNormalKey("\"useLabelAsKeyName\":false,\"width\":50.0");
    tester->setLayerOffset("1,3");
    tester->testLoadKey(
        keys,
        "{\"class\":\"NormalKey\",\"code\":24,\"upperLabel\":\"A\"},\"a\","
        "{\"class\":\"MarkKey\",\"code\":\"x\",\"scale\":2.0},\".\"] , [\"c\"");

    return 0;
}
