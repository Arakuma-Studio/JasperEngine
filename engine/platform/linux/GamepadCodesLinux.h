// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// The engine button of a kernel button code, for a pad the community database has no entry for.
// Shared by the exported games' GamepadLinux and the editor's BackendLinux.

#ifndef GamepadCodesLinux_h
#define GamepadCodesLinux_h

#include "Input.h"

#include <linux/input-event-codes.h>

#include <cstdlib>
#include <string>

namespace jasperengine {

    // The USB vendor in a database GUID (its 5th and 6th bytes, low byte first); 0 without one
    inline unsigned int linuxGamepadVendor(const std::string& guid) {
        if (guid.size() < 12) return 0;
        return (unsigned int)std::strtoul((guid.substr(10, 2) + guid.substr(8, 2)).c_str(), nullptr, 16);
    }

    // BTN_X is BTN_NORTH and BTN_Y is BTN_WEST, but on an Xbox pad X is the left button. The kernel's
    // documentation asks for positions; Sony's and Nintendo's drivers follow it. xpad, Steam's and the
    // generic HID driver report the button's label, as nearly every pad in the database does.
    inline int linuxGamepadButton(unsigned short code, unsigned int vendor) {
        const bool byPosition = vendor == 0x054c || vendor == 0x057e;
        switch (code) {
            case BTN_SOUTH: return D_GAMEPAD_BUTTON_A;
            case BTN_EAST: return D_GAMEPAD_BUTTON_B;
            case BTN_NORTH: return byPosition ? D_GAMEPAD_BUTTON_Y : D_GAMEPAD_BUTTON_X;
            case BTN_WEST: return byPosition ? D_GAMEPAD_BUTTON_X : D_GAMEPAD_BUTTON_Y;
            case BTN_TL: return D_GAMEPAD_BUTTON_LEFT_BUMPER;
            case BTN_TR: return D_GAMEPAD_BUTTON_RIGHT_BUMPER;
            case BTN_SELECT: return D_GAMEPAD_BUTTON_BACK;
            case BTN_START: return D_GAMEPAD_BUTTON_START;
            case BTN_MODE: return D_GAMEPAD_BUTTON_GUIDE;
            case BTN_THUMBL: return D_GAMEPAD_BUTTON_LEFT_THUMB;
            case BTN_THUMBR: return D_GAMEPAD_BUTTON_RIGHT_THUMB;
            case BTN_DPAD_UP: return D_GAMEPAD_BUTTON_DPAD_UP;
            case BTN_DPAD_RIGHT: return D_GAMEPAD_BUTTON_DPAD_RIGHT;
            case BTN_DPAD_DOWN: return D_GAMEPAD_BUTTON_DPAD_DOWN;
            case BTN_DPAD_LEFT: return D_GAMEPAD_BUTTON_DPAD_LEFT;
            default: return -1;
        }
    }

}

#endif /* GamepadCodesLinux_h */
