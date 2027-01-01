// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What FluidSimulation answers in a process without a view, as the first scene's init sees it (the
// rest of the wrapper needs a GPU: engine/tests/htmlui/TestFluidSimulation.cpp).

#include "Engine.h"
#include "Log.h"
#include "object/FluidSimulation.h"
#include "LogCapture.h"

#include <gtest/gtest.h>

namespace FluidSimulationTest_cpp {

using namespace jasperengine;
using namespace jasperengine::test;

namespace {

    // the GPU suites of this process leave their view loaded
    struct WithoutView {
        const bool loaded = Engine::isViewLoaded();
        WithoutView(){ if (loaded) Engine::systemViewDestroyed(); }
        ~WithoutView(){
            if (!loaded) return;
            Engine::systemViewLoaded();
            Engine::systemViewChanged();
        }
    };

}

// a game that keeps a "no" from init would go without its fluid on every device
TEST(FluidSimulationWithoutView, IsSupportedIsNotANoAndNamesTheMistakeOnce){
    const WithoutView withoutView;
    LogCapture log;
    EXPECT_TRUE(FluidSimulation::isSupported());
    EXPECT_TRUE(FluidSimulation::isSupported());
    EXPECT_EQ(log.count(D_LOG_WARN, "FluidSimulation.isSupported() was asked before"), 1u);
}

}
