// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "EditorHost.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace jasperengine::editor::test {

    // The App's main loop wakes on a worker post, then runs the queued tasks on its next frame.
    // An idle editor draws no scene, so this queue never drains jobs::postToMain.
    class QueuedEditorHost : public EditorHost {
        using Clock = std::chrono::steady_clock;
        std::mutex mutex;
        std::condition_variable posted;
        std::vector<std::function<void()>> tasks;

    public:
        std::atomic<int> wakes{0};

        void enqueueMainThreadTask(std::function<void()> task) override {
            std::lock_guard<std::mutex> lock(mutex);
            tasks.push_back(std::move(task));
            wakes++;
            posted.notify_one();
        }

        void processMainThreadTasks() override {
            std::vector<std::function<void()>> now;
            {
                std::lock_guard<std::mutex> lock(mutex);
                now.swap(tasks);
            }
            for (auto& task : now) task();
        }

        bool waitForTask(Clock::time_point deadline = Clock::now() + std::chrono::seconds(60)) {
            std::unique_lock<std::mutex> lock(mutex);
            return posted.wait_until(lock, deadline, [this]() { return !tasks.empty(); });
        }

        bool runUntil(const bool& done, int seconds = 60) {
            const auto deadline = Clock::now() + std::chrono::seconds(seconds);
            while (!done) {
                if (!waitForTask(deadline)) return false;
                processMainThreadTasks();
            }
            return true;
        }
    };

    // Answers the question about the values a scene's file holds and the editor could not read
    class DegradedSaveHost : public QueuedEditorHost {
    public:
        DegradedSavePolicy answer = DegradedSavePolicy::SaveAnyway;
        int asked = 0;
        // Save Anyway pressed later, as in the editor's dialog
        std::function<void()> saveAnyway;
        DegradedSavePolicy confirmDegradedSave(const DegradedSaveRequest& request) override {
            asked++;
            saveAnyway = request.saveAnyway;
            return answer;
        }
    };

    struct HostScope {
        EditorHost& previous = getEditorHost();
        explicit HostScope(EditorHost& host) { setEditorHost(&host); }
        ~HostScope() { setEditorHost(&previous); }
    };

}
