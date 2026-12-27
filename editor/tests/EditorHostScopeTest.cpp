// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// The test support that gives a test its own EditorHost (support/QueuedEditorHost.h). A worker's last act
// is often to wake the editor's loop through getEditorHost(): a host taken back meanwhile was a data
// race, and one the test then destroyed a call of a dead object (TSan, two suites of a nightly).

#include <gtest/gtest.h>

#include "EditorHost.h"
#include "jobs/JobSystem.h"
#include "support/QueuedEditorHost.h"

#include <atomic>
#include <optional>

namespace EditorHostScopeTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

// The jobs hold their wake-up until the scope has given the host back: a scope that does not wait for
// them lets them go at once, and they find the host before. One that waits is let go by the timeout.
TEST(EditorHostScope, GivesTheHostBackAfterTheLastWakeUp) {
    constexpr double HOLD_MS = 100.0;
    EditorHost* const before = &getEditorHost();
    const jobs::SubmitOptions background{jobs::Lane::Background, jobs::GateClass::Default, "host-scope"};
    editor::test::QueuedEditorHost host;
    jobs::Event started, givenBack;
    std::atomic<EditorHost*> seenByJob{nullptr}, seenByContinuation{nullptr}, seenByChannel{nullptr};
    std::optional<editor::test::HostScope> scope(std::in_place, host);
    ASSERT_EQ(&getEditorHost(), &host);
    jobs::Task<void> job = jobs::submit([&]() {
        started.set();
        givenBack.waitFor(HOLD_MS);
        seenByJob = &getEditorHost();
    }, background);
    // the shape of the asset scan's wake-up: nothing keeps the continuation's task
    jobs::Task<void> continuation = job.then([&]() { seenByContinuation = &getEditorHost(); }, background);
    jobs::Task<void> channel = jobs::system().ioWriteChannel().submit([&]() {
        givenBack.waitFor(HOLD_MS);
        seenByChannel = &getEditorHost();
    });
    if (jobs::system().getWorkerCount() > 0) started.wait();

    scope.reset();
    const bool ended = job.isReady() && continuation.isReady() && channel.isReady();
    givenBack.set();
    job.wait();
    continuation.wait();
    channel.wait();
    EXPECT_TRUE(ended) << "the host was given back while a job could still wake it";
    EXPECT_EQ(seenByJob.load(), &host);
    EXPECT_EQ(seenByContinuation.load(), &host);
    EXPECT_EQ(seenByChannel.load(), &host);
    EXPECT_EQ(&getEditorHost(), before);
}

}
