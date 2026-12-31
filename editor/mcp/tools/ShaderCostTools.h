// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A shader comparison as an MCP job (analyze_shader compare_to): apart from the tool so that what the job keeps is
// tested alone (ShaderCompare.AFinishedJobKeepsNoPictures).

#include <functional>
#include <memory>

namespace jasperengine::editor::shadercost {
    class ShaderComparison;
    struct ShaderCompareReport;
}

namespace jasperengine::editor::mcp {

    class McpJob;

    // The job shows the comparison's progress and cancels it; `finish` ends the job with its report. The comparison lives
    // no longer than its own run: finished jobs stay listed, and its pictures would stay with them. `share`: how much of
    // the job it is, when `finish` starts more work.
    void followComparison(const std::shared_ptr<McpJob>& job, const std::shared_ptr<shadercost::ShaderComparison>& comparison,
                          std::function<void(McpJob& job, const shadercost::ShaderCompareReport& report)> finish, float share = 1.0f);

}
