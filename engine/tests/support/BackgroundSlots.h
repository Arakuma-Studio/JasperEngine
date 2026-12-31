// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPER_TEST_BACKGROUND_SLOTS_H
#define JASPER_TEST_BACKGROUND_SLOTS_H

#include "jobs/JobSystem.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

namespace jasperengine::test {

    // Waits until no Background slot of the shared job system is taken: a worker gives one back only
    // after its job made its result ready, so what a test waited for can still hold it for a moment.
    // Slots still taken after `guardSeconds` fail the test and return false.
    inline bool waitForFreeBackgroundSlots(double guardSeconds){
        const jobs::BackgroundGate& gate = jobs::system().getGate();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(guardSeconds);
        while (gate.taken() > 0){
            if (std::chrono::steady_clock::now() >= deadline){
                ADD_FAILURE() << "the Background slots were not free within " << (int)(guardSeconds * 1000.0) << " ms: "
                              << gate.taken() << " taken (" << gate.heavyTaken() << " Heavy)";
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // Takes the only Background slot of the shared job system, once it is free: until release() (or
    // the end of the scope) no worker starts a Background job and no asset reader starts a read.
    class OnlyBackgroundSlot {
    public:
        // held() is false, with a test failure, when the slot was not free within `guardSeconds`
        explicit OnlyBackgroundSlot(double guardSeconds){
            gate.setMaxOverride(1);
            // (a job queued before can take the slot first)
            while (waitForFreeBackgroundSlots(guardSeconds) && !(taken = gate.tryAcquire(jobs::GateClass::Default))){
            }
        }
        ~OnlyBackgroundSlot(){ release(); }
        OnlyBackgroundSlot(const OnlyBackgroundSlot&) = delete;
        OnlyBackgroundSlot& operator=(const OnlyBackgroundSlot&) = delete;

        bool held() const { return taken; }

        // Gives the slot back and restores the gate's maximum
        void release(){
            if (taken)
                gate.release(jobs::GateClass::Default);
            taken = false;
            if (!restored)
                gate.setMaxOverride(previous);
            restored = true;
        }

    private:
        jobs::BackgroundGate& gate = jobs::system().getGate();
        const int previous = gate.getMaxOverride();
        bool taken = false;
        bool restored = false;
    };

}

#endif
