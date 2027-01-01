// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Two versions of a project shader on a real Android phone (docs/specs/S108-shader-cost.md R48).
//
// The phone runs the project's last Development Build five times from the start of one replay: with the shader before the
// change, after, after, before, and hidden. Only the shader's compiled files change between the runs. Each of the first
// four is timed and photographed at the same frame; the last one tells whether that frame shows the shader at all. Then
// the phone gets the build's own files back, whatever happened.
//
//     auto plan = planDeviceCompare(project, "shaders/water", type, {"auto", "assets/level.input.json"}, error);   // main thread
//     auto phone = DeviceComparison::start(plan, before, after, tolerance);    // its own thread
//     ... phone->done() ... shaderReport.device = phone->report(); decide(shaderReport);

#include "shadercost/DeviceTiming.h"
#include "shadercost/ImageCompare.h"
#include "shadercost/ShaderCostTier.h"
#include "shadercost/ShaderVersions.h"

#include "json.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    struct DeviceCompareReport {
        std::string error;             // nothing was compared on the phone, and why
        bool cancelled = false;
        std::string left;              // the phone was not given its files back: what it has now and how to undo it

        std::string id, name;          // of the device: "emulator-5554", "Pixel 7"
        std::string gpu, core, tier;   // core "": no Mali, or one malioc does not measure
        bool mali = false;
        std::string input;             // the replay's file; "" for none: the game ran with no input
        uint32_t frames = 0;           // compared of each run

        std::string failure;           // the new version draws with another shader, does not compile or ends the game there
        DeviceTiming timing;           // the answer about time; the pictures and the precision do not depend on it
        std::string pictureProblem;    // why the pictures say nothing
        ImageDifference difference;    // of the pictures, with no pictureProblem
        ImageDifference noise;         // the before version against itself
        bool looksTheSame = false;
        FloatImage beforeImage, afterImage;

        // The new version is right on this GPU: a Mali that ran both and drew the same
        bool passed() const { return error.empty() && failure.empty() && pictureProblem.empty() && looksTheSame; }
    };
    // Everything but the pictures
    nlohmann::json toJson(const DeviceCompareReport& report);

    // ---- the runs, with a seam for the tests

    class ComparePhone {
    public:
        enum class Version { Before, After, Hidden };
        struct Run {
            std::string gpu, tier;
            std::string failure;       // the shader fell back or did not compile, or the game ended
            bool hot = false;          // the phone lowered its quality for its heat
            std::string capture;       // the Profiler's file
            FloatImage picture;
        };

        virtual ~ComparePhone() = default;
        // False with `error` when the phone could not run it at all. `timed`: with a capture
        virtual bool run(Version version, bool timed, Run& out, std::string& error) = 0;
        // Gives the phone the build's own files back; `error` says what it has now
        virtual bool putBack(std::string& error) = 0;
    };

    // Told before each run ("Run 2 of 5: after") and how far it is, 0 to 1; false stops there
    using DeviceStep = std::function<bool(const std::string& step, float progress)>;
    // Fills `report`'s answers from the runs. putBack is called once, always.
    void compareOnPhone(ComparePhone& phone, ShaderType type, ImageTolerance tolerance, const std::vector<std::string>& cores, const DeviceStep& step,
                        DeviceCompareReport& report);

    // What a line of the game's log says against the shader `basename` ("shaders_water"), "" for nothing: it is not in the
    // build, or the phone's driver refused it
    std::string shaderProblem(const std::string& line, const std::string& basename);

    // ---- a real one

    struct DeviceCompareRequest {
        std::string device = "auto";   // a Run Device's id, or the one that is connected
        std::string input;             // a recording or input script, absolute or of the project; "": the game runs with no input
        uint32_t sceneId = 0;          // it starts in; 0: the recording's, else the build's start scene
    };
    // The GPU and tier the phone of a request has, as the last game there logged them: the cycles of a comparison on it are
    // of the variants it draws. nullopt when no game of the project told, or the last one ran on another phone.
    std::optional<CostDevice> comparedPhone(const std::filesystem::path& internalDir, const std::string& device);

    struct DeviceComparePlan;
    // Everything a comparison reads of the project: refuses what cannot work before anything is measured. Main thread.
    std::shared_ptr<const DeviceComparePlan> planDeviceCompare(Project* project, const std::string& shader, ShaderType type, const DeviceCompareRequest& request,
                                                               std::string& error);

    class DeviceComparison {
    public:
        // Any thread
        static std::shared_ptr<DeviceComparison> start(std::shared_ptr<const DeviceComparePlan> plan, const ShaderVersion& before, const ShaderVersion& after,
                                                       ImageTolerance tolerance);
        ~DeviceComparison();
        DeviceComparison(const DeviceComparison&) = delete;
        DeviceComparison& operator=(const DeviceComparison&) = delete;

        bool done() const { return finished.load(); }
        void cancel() { cancelled.store(true); }     // it gives the phone its files back first, then it is done
        float progress() const { return fraction.load(); }
        std::string step() const;
        const DeviceCompareReport& report() const { return result; }   // once done()

    private:
        DeviceComparison() = default;

        std::atomic<bool> finished{false}, cancelled{false};
        std::atomic<float> fraction{0.0f};
        mutable std::mutex mutex;
        std::string stepText;
        DeviceCompareReport result;
        std::thread thread;
    };

    // The newest file of the project written after `built`, "" for none: what makes a build old. `skip` names the files
    // that may be newer. Any thread.
    std::string newerThanBuild(const std::vector<std::filesystem::path>& roots, std::filesystem::file_time_type built,
                               const std::function<bool(const std::filesystem::path&)>& skip);

}
