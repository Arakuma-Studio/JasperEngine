// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "VfxExport.h"

#include "vfx/VfxCodec.h"
#include "vfx/VfxDocument.h"

using namespace jasperengine;
using namespace jasperengine::editor;

bool vfxedit::strippedForExport(std::string_view text, std::string& out){
    vfx::VfxDocument document;
    std::vector<vfx::Issue> issues;
    if (!vfx::VfxCodec::read(text, document, issues) || !vfx::VfxCodec::canSave(document)) return false;
    // a default preview is not written; no library entry is written without hasLibrary
    document.preview = vfx::Preview();
    document.hasLibrary = false;
    document.library = vfx::LibraryInfo();
    out = vfx::VfxCodec::write(document);
    return true;
}

std::vector<std::string> vfxedit::bakeFileNames(const std::filesystem::path& vfxPath){
    const std::string stem = vfxPath.stem().string();
    return {stem + ".vfxbake.png", stem + ".vfxbake.json"};
}
