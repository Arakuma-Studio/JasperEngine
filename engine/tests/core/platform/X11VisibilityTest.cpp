// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The hidden state of an exported game's X11 window (engine/platform/linux/X11Visibility;
// platform-lifecycle spec D3): unmapped, or _NET_WM_STATE_HIDDEN as mutter sets it when it
// minimizes without unmapping. On the tests' Xvfb (no window manager: the test sets the property
// itself), on a display connection of its own, not WindowLinux's. And WindowLinux's quit before
// its window exists (#1073), which the entry point honours instead of dropping, and the captured
// mouse of a game that loses the focus and gets it back.

#if defined(__linux__) && defined(JASPER_TEST_HAS_GPU)

// these first: Xlib defines None, Bool and Status as macros, which break their declarations
#include <gtest/gtest.h>
#include "Engine.h"
#include "Input.h"
#include "TestSystem.h"

#include "LinuxInputRouter.h"
#include "WindowLinux.h"
#include "X11Pen.h"
#include "X11Visibility.h"

#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <dlfcn.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace X11VisibilityTest_cpp {

using namespace jasperengine;

namespace {

    class X11VisibilityTest : public ::testing::Test {
    protected:
        Display* display = nullptr;
        Window window = 0;
        X11Visibility visibility;
        Atom netWmState = 0;
        Atom netWmStateHidden = 0;

        void SetUp() override {
            display = XOpenDisplay(nullptr);
            ASSERT_NE(display, nullptr) << "no X display (the unit tests run under Xvfb)";
            const int screen = DefaultScreen(display);
            XSetWindowAttributes attributes{};
            attributes.event_mask = StructureNotifyMask | PropertyChangeMask;
            window = XCreateWindow(display, RootWindow(display, screen), 0, 0, 64, 64, 0, CopyFromParent, InputOutput,
                                   CopyFromParent, CWEventMask, &attributes);
            netWmState = XInternAtom(display, "_NET_WM_STATE", False);
            netWmStateHidden = XInternAtom(display, "_NET_WM_STATE_HIDDEN", False);
            visibility.attach(display, window, false);
            XMapWindow(display, window);
            drainEvents();
            ASSERT_FALSE(visibility.isHidden()) << "no MapNotify";
        }

        void TearDown() override {
            if (display) {
                if (window) XDestroyWindow(display, window);
                XCloseDisplay(display);
            }
        }

        // XSync queues every event from our requests on this connection before returning.
        int drainEvents(int* changes = nullptr) {
            XSync(display, False);
            int properties = 0;
            while (XPending(display)) {
                XEvent event{};
                XNextEvent(display, &event);
                if (event.type == PropertyNotify) properties++;
                if (visibility.handleEvent(event) && changes) (*changes)++;
            }
            return properties;
        }

        void setStates(const Atom* states, int count) {
            XChangeProperty(display, window, netWmState, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(states), count);
        }
    };

}

TEST_F(X11VisibilityTest, UnmapAndMapAreHiddenAndShown){
    int changes = 0;
    XUnmapWindow(display, window);
    drainEvents(&changes);
    EXPECT_TRUE(visibility.isHidden());
    XMapWindow(display, window);
    drainEvents(&changes);
    EXPECT_FALSE(visibility.isHidden());
    EXPECT_EQ(changes, 2);
}

TEST_F(X11VisibilityTest, NetWmStateHiddenIsHidden){
    const Atom hidden[] = {netWmStateHidden};
    setStates(hidden, 1);
    drainEvents();
    EXPECT_TRUE(visibility.isHidden());
    EXPECT_TRUE(visibility.isWmHidden());
    EXPECT_TRUE(X11Visibility::hasNetWmState(display, window, netWmStateHidden));

    setStates(nullptr, 0);
    drainEvents();
    EXPECT_FALSE(visibility.isHidden());

    setStates(hidden, 1);
    drainEvents();
    EXPECT_TRUE(visibility.isHidden());
    XDeleteProperty(display, window, netWmState);
    drainEvents();
    EXPECT_FALSE(visibility.isHidden());
}

TEST_F(X11VisibilityTest, OtherPropertiesChangeNothing){
    int changes = 0;
    XStoreName(display, window, "JasperEngine");
    const Atom maximized[] = {XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_VERT", False),
                              XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", False)};
    setStates(maximized, 2);
    EXPECT_GE(drainEvents(&changes), 2);
    EXPECT_EQ(changes, 0);
    EXPECT_FALSE(visibility.isHidden());
}

// the one property read WindowLinux's maximize state shares
TEST_F(X11VisibilityTest, HasNetWmStateReadsMaximized){
    const Atom vertical = XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_VERT", False);
    const Atom horizontal = XInternAtom(display, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
    EXPECT_FALSE(X11Visibility::hasNetWmState(display, window, vertical));
    const Atom maximized[] = {vertical, horizontal};
    setStates(maximized, 2);
    XSync(display, False);
    EXPECT_TRUE(X11Visibility::hasNetWmState(display, window, vertical));
    EXPECT_TRUE(X11Visibility::hasNetWmState(display, window, horizontal));
    EXPECT_FALSE(X11Visibility::hasNetWmState(display, window, netWmStateHidden));
}

TEST_F(X11VisibilityTest, AttachReadsAHiddenWindow){
    const Atom hidden[] = {netWmStateHidden};
    setStates(hidden, 1);
    XSync(display, False);
    X11Visibility adopted;
    adopted.attach(display, window, true);
    EXPECT_TRUE(adopted.isHidden());
}

// System.quit in a script's init() runs before JasperEngineLinux::init creates the window: there
// is no window to send WM_DELETE_WINDOW to, so the quit is kept for the entry point to end the run
TEST(WindowLinuxQuit, BeforeTheWindowIsKept){
    // in a process of its own: this one may hold the GPU tests' window
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT({
        if (WindowLinux::handle() != 0 || WindowLinux::quitPending()) std::exit(2);
        WindowLinux::quit();
        std::exit(WindowLinux::quitPending() ? 0 : 1);
    }, ::testing::ExitedWithCode(0), "");
}

namespace {

    // A game with Mouse Delta Raw and a captured mouse, in the tests' own window; the mouse is XTest's
    class CapturedGame {
    public:
        // false: why is on stderr
        bool start(){
            test::TestSystem::get().setScreenSize(640, 360);
            Engine::setCanvasSize(640, 360);
            Engine::setScalingMode(Scaling::FITWIDTH);
            Engine::systemViewChanged();
            void* xtst = dlopen("libXtst.so.6", RTLD_NOW);
            if (xtst) fakeMotion = reinterpret_cast<FakeMotion>(dlsym(xtst, "XTestFakeRelativeMotionEvent"));
            if (!fakeMotion || !WindowLinux::openDisplay()) return fail("no libXtst (xdotool needs it too) or no X display");
            display = WindowLinux::display();
            WindowLinuxConfig config;
            config.width = 200;
            config.height = 150;
            config.visual = DefaultVisual(display, WindowLinux::screen());
            config.depth = DefaultDepth(display, WindowLinux::screen());
            if (!WindowLinux::create(config)) return fail("no window");
            other = XCreateSimpleWindow(display, DefaultRootWindow(display), 400, 300, 50, 50, 0, 0, 0);
            XMapWindow(display, WindowLinux::handle());
            XMapWindow(display, other);
            X11Pen::start(display, WindowLinux::handle());
            focus(WindowLinux::handle());
            Input::setRawMouseDelta(true);
            Engine::setMouseMode(MouseMode::CAPTURED);
            WindowLinux::setMouseMode(MouseMode::CAPTURED);
            pump();
            return WindowLinux::isPointerGrabbed() || fail("no grab");
        }

        // how far the game's mouse went for a move of the real one, in canvas units
        float move(int x){
            const float before = Input::getMousePosition().x;
            fakeMotion(display, x, 0, 0);
            pump();
            return Input::getMousePosition().x - before;
        }

        void loseFocus(){ focus(other); }
        void getFocus(){ focus(WindowLinux::handle()); }

    private:
        using FakeMotion = int (*)(Display*, int, int, unsigned long);
        FakeMotion fakeMotion = nullptr;
        Display* display = nullptr;
        Window other = 0;
        LinuxInputRouter router;

        static bool fail(const char* why){
            std::fprintf(stderr, "%s\n", why);
            return false;
        }

        void focus(Window window){
            XSync(display, False);
            XSetInputFocus(display, window, RevertToParent, CurrentTime);
            pump();
        }

        // what JasperEngineLinux does with these events. XSync: the server has handled the request, and
        // its events are here
        void pump(){
            XSync(display, False);
            while (XPending(display)){
                XEvent event;
                XNextEvent(display, &event);
                if (X11Pen::handleEvent(event) || router.handleEvent(event)) continue;
                if (event.type == FocusOut && event.xfocus.window == WindowLinux::handle())
                    WindowLinux::releasePointerGrab();
                else if (event.type == FocusIn && event.xfocus.window == WindowLinux::handle() && WindowLinux::isRelativeMouse())
                    WindowLinux::setMouseMode(MouseMode::CAPTURED);
                XSync(display, False);
            }
        }
    };

    int lookAfterTheFocusReturns(){
        CapturedGame game;
        if (!game.start()) return 2;
        game.move(8);   // (the first one starts the reading)
        const float playing = game.move(8);
        game.loseFocus();
        // out of the game's window, over it beside its centre, and out again
        float elsewhere = 0.0f;
        for (int x : {300, -280, 300, 25}) elsewhere += std::abs(game.move(x));
        game.getFocus();
        const float first = game.move(8), second = game.move(8);
        std::fprintf(stderr, "8 moves the look by %g while playing, by %g and %g back in the game, and another window's mouse by %g\n", playing, first, second, elsewhere);
        return 0;
    }

}

// What the mouse does in another window is not the game's: it does not turn the look once the game has
// the focus again, also when it crossed the game's window meanwhile
TEST(WindowLinuxCapture, TheMouseOfAnotherWindowDoesNotTurnTheLook){
    // in a process of its own, for a window of its own
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT(std::exit(lookAfterTheFocusReturns()), ::testing::ExitedWithCode(0),
                "8 moves the look by 8 while playing, by 8 and 8 back in the game, and another window's mouse by 0");
}

}  // namespace X11VisibilityTest_cpp

#endif
