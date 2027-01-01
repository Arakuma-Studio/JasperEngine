// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

#import <Cocoa/Cocoa.h>

#include <algorithm>

namespace jasperengine {

    // Cocoa screen points have their origin at the bottom left of the primary screen; the Quartz
    // warping calls want the top left.
    inline CGPoint cocoaPointToQuartz(NSPoint point) {
        NSScreen* primary = NSScreen.screens.firstObject;
        return CGPointMake(point.x, NSMaxY(primary.frame) - point.y);
    }

    // macOS confines no pointer: one that left the view is put back at its edge (MouseMode.CONFINED).
    // A header, because an Xcode project's game has MacInputRouter but no WindowMac, and the editor the reverse.
    inline void confinePointerToView(NSView* view) {
        NSWindow* window = view.window;
        if (!window) return;
        const NSRect rect = [window convertRectToScreen:[view convertRect:view.bounds toView:nil]];
        const NSPoint point = NSEvent.mouseLocation;
        // the pointer's y is the upper edge of its row, so the lowest one in the view is 1 above its bottom
        const NSPoint inside = NSMakePoint(
            std::clamp(point.x, NSMinX(rect), NSMaxX(rect) - 1.0),
            std::clamp(point.y, NSMinY(rect) + 1.0, NSMaxY(rect)));
        if (NSEqualPoints(point, inside)) return;
        CGWarpMouseCursorPosition(cocoaPointToQuartz(inside));
        // the system holds the mouse back for a quarter of a second after a warp; associating it again ends that
        CGAssociateMouseAndMouseCursorPosition(true);
    }

}
