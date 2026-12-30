// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "export/SaveFolderScan.h"

#include "bundle/LuaAst.h"
#include "util/FileUtils.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace jasperengine::editor {

SaveFolderUse scanSaveFolderUse(const std::string& source) {
    static constexpr std::array<std::pair<const char*, const char*>, 6> FILE_FUNCTIONS = {{
        {"io", "open"}, {"io", "lines"}, {"io", "input"}, {"io", "output"}, {"os", "remove"}, {"os", "rename"}}};
    SaveFolderUse out;
    const LuaAstTree tree = parseLuaAst(source);
    for (size_t i = 0; i < tree.exprs.size(); i++) {
        const std::string* name = tree.indexName(static_cast<int32_t>(i));
        if (!name) continue;
        const LuaAstExpr& expr = tree.exprs[i];
        if (*name == "getUserDataPath" && tree.isGlobal(expr.a, "System")) out.folderLines.push_back(expr.line);
        for (const auto& [library, function] : FILE_FUNCTIONS)
            if (*name == function && tree.isGlobal(expr.a, library)) out.rawFiles = true;
    }
    std::sort(out.folderLines.begin(), out.folderLines.end());
    out.folderLines.erase(std::unique(out.folderLines.begin(), out.folderLines.end()), out.folderLines.end());
    return out;
}

std::vector<std::string> saveFolderRawUses(const fs::path& root) {
    std::vector<std::pair<std::string, uint32_t>> found;
    bool rawFiles = false;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code typeError;
        if (it->path().extension() != ".lua" || !it->is_regular_file(typeError)) continue;
        std::ifstream in(it->path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const SaveFolderUse use = scanSaveFolderUse(text);
        rawFiles = rawFiles || use.rawFiles;
        for (uint32_t line : use.folderLines) found.emplace_back(FileUtils::pathToGenericUtf8(it->path().lexically_relative(root)), line);
    }
    std::vector<std::string> out;
    if (!rawFiles) return out;
    std::sort(found.begin(), found.end());
    for (const auto& [file, line] : found) out.push_back(file + ":" + std::to_string(line));
    return out;
}

std::string saveFolderWarning(const std::vector<std::string>& uses) {
    if (uses.empty()) return "";
    constexpr size_t SHOWN = 10;
    std::string list;
    for (size_t i = 0; i < uses.size() && i < SHOWN; i++) list += (i ? ", " : "") + uses[i];
    if (uses.size() > SHOWN) list += " and " + std::to_string(uses.size() - SHOWN) + " more";
    return "The scripts use System.getUserDataPath() (" + list + ") and Lua's io or os file functions. If players saved with a prebuilt "
           "build of this game, files opened that way are not brought over from the game's folder: read and write them with "
           "File or Json and a \"data://\" path. SaveGame and UserSettings are brought over.";
}

}
