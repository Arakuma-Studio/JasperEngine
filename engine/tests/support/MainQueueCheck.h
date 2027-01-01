// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPER_TEST_MAIN_QUEUE_CHECK_H
#define JASPER_TEST_MAIN_QUEUE_CHECK_H

#include <gtest/gtest.h>

namespace jasperengine::test {

    // Fails a test that ends with callbacks on the engine's main queue (jobs::postToMain), and runs them.
    // The process shares one queue: a later test's drain would run them, inside a test that has nothing to
    // do with them, and count them as its own. TestMain installs it in every test binary.
    class MainQueueCheck : public ::testing::EmptyTestEventListener {
    public:
        void OnTestStart(const ::testing::TestInfo&) override;
        void OnTestEnd(const ::testing::TestInfo&) override;
    };

}

#endif
