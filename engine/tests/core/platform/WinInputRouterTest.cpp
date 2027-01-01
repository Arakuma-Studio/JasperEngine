// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What a game's Windows window hands to WinInputRouter when it loses the focus while a finger or a
// mouse button is held: the messages in the order the window gets them, on a hidden window.

#if defined(_WIN32)

#include "Engine.h"
#include "Input.h"
#include "TestSystem.h"
#include "WinInputRouter.h"

#include <gtest/gtest.h>

namespace WinInputRouterTest_cpp {

using namespace jasperengine;

namespace {

    const char* winRouterTag = "core-tests-win-input-router";
    constexpr WPARAM winRouterFinger = 7;

    class WinInputRouterTest : public ::testing::Test {
    protected:
        HWND window = nullptr;
        // (no touch screen behind the messages: every pointer is a finger)
        WinInputRouter router{[](UINT32){ return WIN_POINTER_TYPE_TOUCH; }};
        int touchMoves = 0, touchEnds = 0, touchCancels = 0, mouseUps = 0;

        void SetUp() override{
            test::TestSystem::get().setScreenSize(640, 360);
            Engine::setCanvasSize(640, 360);
            Engine::setScalingMode(Scaling::FITWIDTH);
            Engine::systemViewChanged();
            Engine::systemFocusChanged(true);
            Input::resetFrameState();
            window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 640, 360, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            ASSERT_NE(window, nullptr) << GetLastError();
            Engine::onTouchMove.add(winRouterTag, [this](int, float, float){ touchMoves++; });
            Engine::onTouchEnd.add(winRouterTag, [this](int, float, float){ touchEnds++; });
            Engine::onTouchCancel.add(winRouterTag, [this](int, float, float){ touchCancels++; });
            Engine::onMouseUp.add(winRouterTag, [this](int, float, float, int){ mouseUps++; });
        }

        void TearDown() override{
            Engine::onTouchMove.remove(winRouterTag);
            Engine::onTouchEnd.remove(winRouterTag);
            Engine::onTouchCancel.remove(winRouterTag);
            Engine::onMouseUp.remove(winRouterTag);
            if (window)
                DestroyWindow(window);
            Engine::systemFocusChanged(true);
            Input::resetFrameState();
        }

        void send(UINT message, WPARAM wParam = 0, LPARAM lParam = MAKELPARAM(100, 100)){
            LRESULT result = 0;
            router.handleMessage(window, message, wParam, lParam, result);
        }

        // as JasperEngineWin's window does it
        void loseFocus(){
            Engine::systemFocusChanged(false);
            send(WM_KILLFOCUS, 0, 0);
        }
    };

}

TEST_F(WinInputRouterTest, AFingerHeldOverALostFocusIsCancelledAndNotEndedAgain){
    send(WM_POINTERDOWN, winRouterFinger);
    loseFocus();
    EXPECT_EQ(touchCancels, 1);
    send(WM_POINTERUPDATE, winRouterFinger, MAKELPARAM(120, 100));
    send(WM_POINTERUP, winRouterFinger, MAKELPARAM(120, 100));
    EXPECT_EQ(touchMoves, 0);
    EXPECT_EQ(touchEnds, 0);

    // the next press is a new one
    Engine::systemFocusChanged(true);
    send(WM_POINTERDOWN, winRouterFinger);
    send(WM_POINTERUP, winRouterFinger);
    EXPECT_EQ(touchEnds, 1);
}

// a pen too: Windows makes these messages of it
TEST_F(WinInputRouterTest, AButtonHeldOverALostFocusIsReleasedOnce){
    send(WM_LBUTTONDOWN);
    loseFocus();
    EXPECT_EQ(mouseUps, 1);
    send(WM_LBUTTONUP);
    EXPECT_EQ(mouseUps, 1);

    Engine::systemFocusChanged(true);
    send(WM_LBUTTONDOWN);
    send(WM_LBUTTONUP);
    EXPECT_EQ(mouseUps, 2);
}

}

#endif
