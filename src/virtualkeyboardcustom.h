/*
 * SPDX-FileCopyrightText: 2024 Kentaro Hayashi <hayashi@clear-code.com>
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDCUSTOM_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDCUSTOM_H_

#if USE_CUSTOM_LAYOUT
#include "virtualkeyboardi18n.h"
#include "virtualkeygeneral.h"

namespace fcitx::virtualkeyboardui {

class KeyboardLayout;

class CustomKeyboard final : public I18nKeyboard,
                             public TrackableObject<CustomKeyboard> {
public:
    // No path lookup or selection policy: callers must supply an absolute path.
    static std::unique_ptr<CustomKeyboard> create(const std::string &path);
    ~CustomKeyboard() override;
    KeyboardType type() const override { return KeyboardType::Custom; }
    const char *label() const override { return label_.c_str(); }
    const std::string languageCode() const override { return languageCode_; }
    void updateKeys() override;
    void syncState(VirtualKeyboard *, const std::string &) override;
    int mode() const { return mode_; }
    bool switchMode();
    bool reloadKeys();

private:
    friend class VirtualKeyboard;
    bool bindInputMethod(const std::string &name);
    explicit CustomKeyboard(std::unique_ptr<KeyboardLayout> loader);
    bool loadMode(int mode);
    std::unique_ptr<KeyboardLayout> loader_;
    std::string label_;
    std::string languageCode_;
    std::string selectedInputMethod_;
    int mode_ = 0;
};

class CustomModeSwitchKey final : public SwitchKey {
public:
    CustomModeSwitchKey(const char *label, int numberOfStates,
                        std::vector<std::string> stateLabels,
                        bool updateInputPanel);
    const char *label(VirtualKeyboard *) const override { return label_.c_str(); }

protected:
    int numberOfStates() const override { return numberOfStates_; }
    const char *stateLabel(int index) const override;
    void switchState(VirtualKeyboard *keyboard, InputContext *) override;
    int currentIndex(VirtualKeyboard *) override;

private:
    friend class CustomKeyboard;
    // Non-owning identity. Normally the owner owns this key, but a key moved
    // out through keys() must also be safe after the owner has been destroyed.
    // A switch key made by the general loader stays unbound and inert.
    TrackableObjectReference<CustomKeyboard> owner_;
    std::string label_;
    int numberOfStates_;
    std::vector<std::string> stateLabels_;
    bool updateInputPanel_;
};

} // namespace fcitx::virtualkeyboardui
#endif // USE_CUSTOM_LAYOUT
#endif
