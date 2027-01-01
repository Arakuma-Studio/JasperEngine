// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "MainQueueCheck.h"

#include "jobs/JobSystem.h"

#include <cstddef>

namespace {

    size_t& mainQueueAtTestStart(){
        static size_t queued = 0;
        return queued;
    }

}

void jasperengine::test::MainQueueCheck::OnTestStart(const ::testing::TestInfo&){
    mainQueueAtTestStart() = jobs::mainQueueSize();
}

void jasperengine::test::MainQueueCheck::OnTestEnd(const ::testing::TestInfo&){
    const size_t left = jobs::mainQueueSize();
    if (left == 0)
        return;
    // (OnTestEnd runs before googletest stops counting results as this test's) Before the drain: a callback
    // that captured the fixture, which is gone now, may crash, and this message is printed by then
    ADD_FAILURE() << "the test ends with " << left << " callback(s) of jobs::postToMain that no drain ran ("
                  << mainQueueAtTestStart() << " of them from a job that an earlier test left running): wait for the work that posts them, "
                     "then call jobs::drainMainQueue()";
    jobs::drainMainQueue();
}
