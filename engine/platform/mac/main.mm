// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "JasperEngineMac.h"
#include "../common/PlatformDefaults.h"
#include "player/PlayerLaunch.h"
#include "player/StartError.h"

#import <Foundation/Foundation.h>
#include <unistd.h>

namespace {
    // Why the game did not start, to a player who has no terminal; code: the process exit code
    int endStart(int code) {
        const std::string text = jasperengine::player::StartError::message();
        if (text.empty() || isatty(STDERR_FILENO)) return code;
        @autoreleasepool {
            NSString* title = [[NSProcessInfo processInfo] processName];
            NSString* message = [NSString stringWithUTF8String:text.c_str()];
            CFOptionFlags answer = 0;
            CFUserNotificationDisplayAlert(0, kCFUserNotificationStopAlertLevel, nullptr, nullptr, nullptr, (__bridge CFStringRef)title,
                                           (__bridge CFStringRef)(message ? message : @"The game could not start."), nullptr, nullptr, nullptr, &answer);
        }
        return code;
    }
}

int main(int argc, char* argv[]) {
    // the build's window settings, then the launch options (and a player's game.json) over them
    jasperengine::applyPlatformDefaults();
    const int launched = jasperengine::player::launch(argc, argv);
    if (launched >= 0)
        return endStart(launched);
    return JasperEngineMac::init(argc, argv);
}
