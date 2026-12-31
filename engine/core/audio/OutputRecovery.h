// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The sound output after the OS stopped it: on iOS a call, an alarm, Siri or a stay in the background
// interrupts the audio session, miniaudio stops its device, and nothing else starts it again.
// request() asks for it back (the interruption ended, the app resumed); the game's frames then start
// a device found stopped. Never from the notification itself: miniaudio forbids it, and its own
// handler may not have stopped the device yet, which is why a request looks for WINDOW seconds.
// lose() is for a device that will never play again (iOS restarted its media services): a new one is opened.

#ifndef JASPERENGINE_OUTPUTRECOVERY_H
#define JASPERENGINE_OUTPUTRECOVERY_H

#include "audio/OtherApps.h"

#include <atomic>

namespace jasperengine::audio {

#if defined(__APPLE__)
    // iOS (engine/platform/apple/JasperEngineApple.mm): reports interruptions to
    // AudioSystem::onOutputInterruption and a lost device to onOutputLost, once a process
    void watchOutputInterruptions();
    // the session the interruption deactivated, active again; false while the OS refuses it
    bool activateOutputSession();
    // the session's category and options; active or not as it was
    void setOutputSession(const IosSessionPlan& plan);
#endif

    // The device the recovery looks at (tests give their own)
    struct OutputDevice {
        bool (*isStopped)();
        bool (*start)();
        // a new device in place of a lost one, stopped
        bool (*reopen)();
    };

    class OutputRecovery {
    public:
        static constexpr double WINDOW = 2.0;          // seconds a request looks for a stopped device
        static constexpr double RETRY = 0.5;           // seconds between two starts the OS refused
        static constexpr int WARN_AFTER = 4;           // refused starts

        // any thread
        void request() { asked.store(Ask::Start, std::memory_order_release); }
        // an interruption begins: the output is not ours until it ends or the app resumes. Any thread
        void hold() { asked.store(Ask::Hold, std::memory_order_release); }

        // the device is dead, whatever it says of itself. Any thread
        void lose() {
            lost.store(true, std::memory_order_release);
            request();
        }

        // a device opens anew by itself: a loss told before was of the one gone. Before it opens
        void opening() { lost.store(false, std::memory_order_release); }
        // nothing asked for
        void reset() {
            asked.store(Ask::Nothing, std::memory_order_release);
            opening();
            active = false;
        }

        enum class Result { Idle, Started, Refused, GaveWarning };

        // the thread of the game's frames; now in seconds, of a clock that never goes back
        Result update(double now, const OutputDevice& device) {
            const Ask ask = asked.exchange(Ask::Nothing, std::memory_order_acq_rel);
            if (ask == Ask::Hold) active = false;
            if (ask == Ask::Start) {
                active = true;
                until = now + WINDOW;
                nextStart = now;
                refused = 0;
            }
            if (!active) return Result::Idle;
            const bool gone = lost.load(std::memory_order_acquire);
            if (!gone && !device.isStopped()) {
                if (now >= until) active = false;
                return Result::Idle;
            }
            // stopped: tried until the OS gives it back, past the window too
            if (now < nextStart) return Result::Idle;
            // one new device a loss: while the OS refuses it (a call that goes on), it is started like any
            // stopped one. Cleared first: a loss told meanwhile is of the new device
            bool open = true;
            if (gone) {
                lost.store(false, std::memory_order_release);
                open = device.reopen();
                if (!open) lost.store(true, std::memory_order_release);
            }
            if (open && device.start()) return Result::Started;
            nextStart = now + RETRY;
            return ++refused == WARN_AFTER ? Result::GaveWarning : Result::Refused;
        }

    private:
        // the last thing told stands: frames may not run between two (no sound, so nothing to recover)
        enum class Ask { Nothing, Start, Hold };
        std::atomic<Ask> asked{Ask::Nothing};
        std::atomic<bool> lost{false};
        bool active = false;
        double until = 0.0;
        double nextStart = 0.0;
        int refused = 0;
    };

}

#endif //JASPERENGINE_OUTPUTRECOVERY_H
