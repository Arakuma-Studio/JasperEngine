// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "System.h"
#include "AppSettings.h"
#include "device/Device.h"
#include "device/PhoneTier.h"
#include "math/EdgeInsets.h"
#include "math/Rect.h"

#include <optional>
#include <string>
#include <vector>

struct ImDrawList;
struct ImVec2;

namespace jasperengine {
    enum class Platform;   // Engine.h
}

namespace jasperengine::editor {

    enum class CutoutShape { None, Notch, Island, PunchHole };

    // A phone or tablet the Game view simulates (the Device menu, MCP configure_game_view
    // device): its screen, the model and dpi System and Screen report in Play, and the
    // safe-area data the device overlay draws. Editor only, never in builds.
    struct DeviceProfile {
        const char* id;
        const char* name;
        const char* platform;        // "ios" | "android"
        int width, height;           // portrait pixels
        float dpi;
        float scale;                 // pixels per point (iOS) / per dp (Android)
        float cornerRadius;          // pixels
        CutoutShape cutout;
        Rect cutoutRect;             // portrait pixels (PunchHole: the circle's bounding box)
        // pixels, each in that orientation's frame
        EdgeInsets portrait, landscapeLeft, landscapeRight, portraitUpsideDown;
        bool homeIndicator;          // the iOS bar at the bottom
        bool supportsUpsideDown;     // iPhones with a notch do not turn upside down
        const char* model;           // System.getDeviceModel() in Play
        const char* gpu;             // as its driver names it: what the Device Tier is detected from
        const char* osVersion;       // System.getOperatingSystemVersion() in Play ("" the computer's)
        int memoryMiB;               // on the box, what System.getSystemMemorySize() says in Play (0 the computer's). A real phone
                                     // reports less, so the Device Detection rules (profileTier) never get it
    };

    const std::vector<DeviceProfile>& deviceProfiles();
    // whose quality defaults the device takes: iOS or Android
    jasperengine::Platform profilePlatform(const DeviceProfile& profile);
    // the Device Tier the phone detects at startup, by the project's rules too; none for the Custom device
    std::optional<PhoneTier> profileTier(const DeviceProfile& profile, const DeviceDetectionSettings& detection);
    // What Play simulates for the Game view's choices (device: the simulated phone, or nullptr). The
    // platform: the one chosen, else the phone's, else none. The tier: the one chosen, else the one an
    // exported game would apply there without a detected GPU: the project's Forced Tier of that platform,
    // else the phone's own; none on this computer without a Forced Tier
    DeviceSimulation gameViewSimulation(const GameViewSettings& settings, const DeviceProfile* device, const DeviceSettings& project);
    // what the Game view says beside that tier when a real phone may get another one (PhoneTier::unsureRule), else ""
    std::string gameViewTierNote(const GameViewSettings& settings, const DeviceProfile* device, const DeviceSettings& project);
    // nullptr when there is no profile of that id; "custom" is the Custom device
    const DeviceProfile* findDeviceProfile(const std::string& id);
    // the Custom device's profile (id "custom"), as last set: the Game view's CustomDeviceSettings
    // (a screen and its portrait insets, turned for the other orientations; no cutout shape)
    const DeviceProfile& customDeviceProfile();
    void setCustomDevice(const CustomDeviceSettings& device);
    // portrait insets turned to an orientation's frame (LandscapeLeft: the portrait top on the left)
    EdgeInsets rotateInsets(const EdgeInsets& portrait, ScreenOrientation orientation);
    // the cutout in an orientation's frame, pixels (empty without one)
    Rect profileCutout(const DeviceProfile& profile, ScreenOrientation orientation);
    // the safe rectangle of the device's screen in an orientation, pixels
    Rect profileSafeRect(const DeviceProfile& profile, ScreenOrientation orientation);

    // The device's screen over a game image of w x h (the device's aspect): black outside the
    // rounded corners and in the cutout, the home indicator (light gray, 60% opacity), and with
    // safeAreaOutline a 1-pixel dashed green rectangle around `safeRect` (image pixels; the
    // device's safe rectangle when null). RGBA rows top first (MCP screenshots).
    // screen = false: the outline only (Device Overlay off, Safe Area on)
    void rasterizeDeviceOverlay(uint8_t* rgba, int w, int h, const DeviceProfile& profile, ScreenOrientation orientation,
                                bool safeAreaOutline, const Rect* safeRect = nullptr, bool screen = true);
    // The on-screen keyboard's height in an orientation, as a share of the screen's (an iPhone's: 0.4
    // upright, 0.54 on its side)
    float profileKeyboardHeight(ScreenOrientation orientation);
    // Keyboard Avoidance over a game image: it goes `shift` rows up, and the keyboard covers the rows from
    // keyboardTop down. RGBA rows top first (MCP screenshots); the Game view draws the same with ImGui
    void rasterizeKeyboard(uint8_t* rgba, int w, int h, int shift, int keyboardTop);
    void drawKeyboard(ImDrawList* drawList, ImVec2 min, ImVec2 max);
    // The same over the Game view's image (ImGui)
    void drawDeviceOverlay(ImDrawList* drawList, ImVec2 min, ImVec2 max, const DeviceProfile& profile, ScreenOrientation orientation,
                           bool safeAreaOutline, const Rect* safeRect = nullptr, bool screen = true);
    // the orientations the device can show (PlatformRules::orientationBit mask)
    uint8_t profileOrientationMask(const DeviceProfile& profile);
    // the screen in an orientation: width and height swapped in landscape
    void profileSize(const DeviceProfile& profile, ScreenOrientation orientation, int& width, int& height);
    // the insets in an orientation's frame, pixels
    EdgeInsets profileInsets(const DeviceProfile& profile, ScreenOrientation orientation);
    // the next orientation of the Rotate button: portrait -> landscape left -> landscape right
    // (-> upside down where the device has it) -> portrait, skipping what `allowed` leaves out;
    // `current` when nothing else is allowed
    ScreenOrientation nextProfileOrientation(const DeviceProfile& profile, ScreenOrientation current, uint8_t allowed);

}
