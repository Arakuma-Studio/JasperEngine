// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// `jasperengine-editor shader-cost` (docs/specs/S108-shader-cost.md R59): setting up Mali Offline Compiler from a shell.
//
//   shader-cost setup [--json]                    whether it is installed and measures a shader, else the steps to install it
//   shader-cost setup --package <file> [--json]   unpacks the package downloaded from Arm, then the same
//
// Exit 0 only when it is ready; 1 when it is not, or the package was refused; 2 on a usage error.

namespace jasperengine::editor {

    class ShaderCostCommand {
    public:
        // argv[0] is the subcommand itself
        static int run(int argc, char** argv, const char* executableName);
    };

}
