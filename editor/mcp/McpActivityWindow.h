// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

namespace jasperengine::editor::mcp {

    // Window > MCP > MCP Server: the embedded MCP server's status (stdio / HTTP, connected
    // clients), the HTTP switch and port, the HTTP bearer token (copy, connect command, new
    // token) and the "Allow changes" switch for HTTP clients (all persisted in settings.yaml),
    // the recent tool calls with their result and duration, the calls and error rate per tool, and
    // Log Calls To File (the call log, McpCallLog.h).
    class McpActivityWindow {
    public:
        static constexpr const char* WINDOW_NAME = "MCP Server";

        void show();
        void setOpen(bool open);
        bool isOpen() const { return windowOpen; }

    private:
        bool windowOpen = false;
        bool focusRequested = false;
        bool settingsLoaded = false;
        bool httpEnabled = false;
        int httpPort = 0;
        bool autoScroll = true;
        bool showToken = false;
        float toolsShare = 0.35f;   // the per-tool counts' part of the panel, and the pane shown when only one fits
        int shownPane = 1;
        int connectionOpen = -1;    // the Connection section: -1 as the height allows, else the user's 0 or 1

        void drawStatus();
        void drawActivity();
        void drawCallLog();
        void drawToolCounts();
        void drawCalls();
    };

}
