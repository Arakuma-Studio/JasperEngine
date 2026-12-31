// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANDROID_GAMEPAD_SLOTS_H
#define ANDROID_GAMEPAD_SLOTS_H

// Which of the engine's gamepads each Android input device is. The NDK says nothing of a device that
// goes, so JasperGamepads.java posts the devices present whenever they change. Without Android headers, so
// the core tests run it on any host.

#include "Engine.h"
#include "Input.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine::android {

struct InputDeviceInfo {
    int32_t id = 0;
    std::string name;
    // sticks and an A button: connected from the moment it is there. Any other device (a fingerprint
    // reader that calls itself a gamepad) takes a slot only once it sends a gamepad's event.
    bool controller = false;
    // its maker's USB number, 0 when Android does not know it
    int32_t vendor = 0;
};

class GamepadSlots {
public:
    static constexpr int COUNT = 8;

    struct Pad {
        bool connected = false;
        int32_t deviceId = 0;
        std::array<float, 6> axes{};
        int hatX = 0;
        int hatY = 0;
    };

    // Every input device present now. Any thread.
    void post(std::vector<InputDeviceInfo> present) {
        std::lock_guard<std::mutex> lock(mMutex);
        mPosted = std::move(present);
    }

    // The game thread, before it reads the events: the devices posted since the last call
    void update() {
        std::optional<std::vector<InputDeviceInfo>> posted;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            posted.swap(mPosted);
        }
        if (!posted)
            return;
        mPresent = std::move(*posted);

        // first what went, so a controller plugged in again takes its old slot
        for (int slot = 0; slot < COUNT; slot++) {
            Pad& pad = mPads[slot];
            // (an event injected without a device has a negative id, which no list holds)
            if (!pad.connected || pad.deviceId < 0 || findPresent(pad.deviceId))
                continue;
            mGone.insert(pad.deviceId);
            pad = Pad();
            Engine::systemGamepadDisconnect(slot);
        }
        for (const InputDeviceInfo& device : mPresent) {
            mGone.erase(device.id);
            if (device.controller)
                slotOf(device.id);
        }
    }

    // The slot of the device an event came from, connected now when it had none; -1 without a free one,
    // and for a device that has gone (Android still sends the end of what it held)
    int slotOf(int32_t deviceId) {
        for (int slot = 0; slot < COUNT; slot++) {
            if (mPads[slot].connected && mPads[slot].deviceId == deviceId)
                return slot;
        }
        if (mGone.count(deviceId))
            return -1;
        for (int slot = 0; slot < COUNT; slot++) {
            Pad& pad = mPads[slot];
            if (pad.connected)
                continue;
            pad = Pad();
            pad.connected = true;
            pad.deviceId = deviceId;
            // triggers rest at -1: the first stick event must not move them there from 0
            pad.axes[D_GAMEPAD_AXIS_LEFT_TRIGGER] = -1.0f;
            pad.axes[D_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1.0f;
            const InputDeviceInfo* device = findPresent(deviceId);
            Engine::systemGamepadConnect(slot, device && !device->name.empty() ? device->name : "Gamepad",
                                         device ? device->vendor : 0);
            return slot;
        }
        return -1;
    }

    Pad& pad(int slot) { return mPads[slot]; }

    // The engine run ended: the next one in this process connects what is there again. No event: the
    // game and its scripts are gone.
    void clear() {
        for (int slot = 0; slot < COUNT; slot++) {
            if (mPads[slot].connected)
                Input::removeGamepad(slot);
            mPads[slot] = Pad();
        }
        mPresent.clear();
        mGone.clear();
    }

private:
    const InputDeviceInfo* findPresent(int32_t id) const {
        const auto found = std::find_if(mPresent.begin(), mPresent.end(), [id](const InputDeviceInfo& device) { return device.id == id; });
        return found == mPresent.end() ? nullptr : &*found;
    }

    std::mutex mMutex;
    std::optional<std::vector<InputDeviceInfo>> mPosted;

    std::array<Pad, COUNT> mPads;
    std::vector<InputDeviceInfo> mPresent;
    std::set<int32_t> mGone;
};

}

#endif /* ANDROID_GAMEPAD_SLOTS_H */
