/*
 * SPDX-FileCopyrightText: 2016-2016 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */

#include "borrowed_display.h"
#include "wl_output.h"
#include "wl_registry.h"

namespace fcitx::virtualkeyboardui::wayland {

void BorrowedDisplay::createGlobalHelper(
    GlobalsFactoryBase *factory,
    std::pair<const uint32_t, std::tuple<std::string, uint32_t, uint32_t,
                                         std::shared_ptr<void>>> &globalsPair) {
    auto &interface = std::get<std::string>(globalsPair.second);
    auto &data = std::get<std::shared_ptr<void>>(globalsPair.second);
    data = factory->create(*registry(), globalsPair.first,
                           std::get<2>(globalsPair.second));
    if (!data) {
        return;
    }

    // Prepare the internal output information before notifying listeners,
    // so outputInformation() is available inside globalCreated handlers.
    if (interface == WlOutput::interface) {
        addOutput(static_cast<WlOutput *>(data.get()));
    }

    globalCreatedSignal_(interface, data);
}

BorrowedDisplay::BorrowedDisplay(wl_display *display) : display_(display) {
    auto *reg = registry();
    reg->global().connect(
        [this](uint32_t name, const char *interface, uint32_t version) {
            auto result = globals_.emplace(std::make_pair(
                name, std::make_tuple(interface, name, version, nullptr)));
            auto iter = requestedGlobals_.find(interface);
            if (iter != requestedGlobals_.end()) {
                createGlobalHelper(iter->second.get(), *result.first);
            }
        });
    reg->globalRemove().connect([this](uint32_t name) {
        auto iter = globals_.find(name);
        if (iter == globals_.end()) {
            return;
        }
        // Keep the interface by value (the tuple is erased below) and the
        // wrapper in a local shared_ptr.
        const auto interface = std::get<std::string>(iter->second);
        auto data = std::get<std::shared_ptr<void>>(iter->second);

        // Exclude the entry from every lookup before notifying:
        // getGlobals()/output() no longer return it and
        // outputInformation() returns nullptr for it.
        if (interface == WlOutput::interface) {
            removeOutput(static_cast<WlOutput *>(data.get()));
        }
        auto localGlobalIter = requestedGlobals_.find(interface);
        if (localGlobalIter != requestedGlobals_.end()) {
            localGlobalIter->second->erase(name);
        }
        globals_.erase(iter);

        // Notify with the saved copies. The wrapper stays alive during
        // the notification through data; it is destroyed when the
        // notification returns unless a listener kept a shared_ptr.
        globalRemovedSignal_(interface, data);
    });

    requestGlobals<wayland::WlOutput>();
}

// The wl_display is borrowed and left untouched. Members are released in
// the reverse of their declaration order: the signals disconnect any
// remaining listeners, then outputInfo_ releases its connections while
// the WlOutput wrappers in globals_ are still alive, then the bound
// proxies are destroyed, and finally the registry itself.
BorrowedDisplay::~BorrowedDisplay() {}

WlRegistry *BorrowedDisplay::registry() {
    if (!registry_) {
        registry_ =
            std::make_unique<WlRegistry>(wl_display_get_registry(display_));
    }

    return registry_.get();
}

WlOutput *BorrowedDisplay::output() const {
    WlOutput *selected = nullptr;
    uint32_t selectedName = 0;
    for (const auto &p : globals_) {
        if (std::get<std::string>(p.second) != WlOutput::interface) {
            continue;
        }
        auto *output = static_cast<WlOutput *>(
            std::get<std::shared_ptr<void>>(p.second).get());
        if (!output) {
            continue;
        }
        if (!selected || p.first < selectedName) {
            selected = output;
            selectedName = p.first;
        }
    }
    return selected;
}

const OutputInfomation *
BorrowedDisplay::outputInformation(wayland::WlOutput *output) const {
    auto iter = outputInfo_.find(output);
    if (iter == outputInfo_.end()) {
        return nullptr;
    }
    return &iter->second;
}

void BorrowedDisplay::addOutput(wayland::WlOutput *output) {
    outputInfo_.emplace(std::piecewise_construct, std::forward_as_tuple(output),
                        std::forward_as_tuple(output));
}

void BorrowedDisplay::removeOutput(wayland::WlOutput *output) {
    outputInfo_.erase(output);
}

} // namespace fcitx::virtualkeyboardui::wayland
