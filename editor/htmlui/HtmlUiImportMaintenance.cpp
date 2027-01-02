// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "HtmlUiImportMaintenance.h"
#include "util/FileUtils.h"
#include "io/watch/FileWatcher.h"
#include "io/watch/LinkedFolders.h"
#include "io/watch/SharedFileReader.h"
#include "util/SafeWrite.h"

#include "ImportManifestWriter.h"

#include "htmlui/HtmlUIDependencies.h"
#include "util/FileUtils.h"
#include "asset/ExcludedFolders.h"

#include <algorithm>
#include <set>

using namespace jasperengine;
using namespace jasperengine::editor::htmlui;
using jasperengine::htmlui::compat::ImportEntry;
using jasperengine::htmlui::compat::ImportManifest;
namespace fs = std::filesystem;

namespace {

    bool isDocumentFile(const fs::path& path){
        const std::string extension = lowerAscii(path.extension().string());
        return extension == ".html" || extension == ".htm" || extension == ".css" || extension == ".rml" || extension == ".rcss";
    }

    bool skippedDirectory(const fs::path& name){
        return watch::isExcludedName(name.string());
    }

}

std::vector<RemoteResourceState> jasperengine::editor::htmlui::remoteResourceStates(const ImportTarget& target, const std::string& documentPath){
    std::vector<RemoteResourceState> states;
    const ImportManifest manifest = ImportManifestWriter(target.assetsDir).read();
    std::error_code ec;
    for (const DiscoveredReference& reference : discoverRemoteReferences(target, documentPath)){
        RemoteResourceState state;
        state.reference = reference;
        if (const ImportEntry* entry = manifest.find(reference.url)){
            state.localPath = entry->path;
            state.licenseName = entry->licenseName;
            state.imported = fs::is_regular_file(target.toAbsolute(entry->path), ec);
            state.fileMissing = !state.imported;
        }
        states.push_back(std::move(state));
    }
    return states;
}

std::vector<std::string> jasperengine::editor::htmlui::findProjectDocuments(const ImportTarget& target, std::string* error){
    std::vector<std::string> documents;
    std::error_code ec;
    if (!fs::is_directory(target.assetsDir, ec))
        return documents;
    // a folder it may not read ends the listing for a caller that asks: a page in it would be missed
    const fs::directory_options options = error ? fs::directory_options::none : fs::directory_options::skip_permission_denied;
    fs::path at = target.assetsDir;
    // (linked folders too: their pages are the project's)
    watch::LinkedDirectoryIterator it(target.assetsDir, options, ec);
    for (; !ec && it != watch::LinkedDirectoryIterator(); it.increment(ec)){
        at = it->path();
        if (it->is_directory(ec)){
            if (skippedDirectory(it->path().filename()) || ExcludedFolders::isExcluded(it->path()))
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || !isDocumentFile(it->path()))
            continue;
        const std::string assetPath = target.toAssetPath(it->path());
        if (!assetPath.empty())
            documents.push_back(assetPath);
    }
    if (ec && error)
        *error = "the folders of the project cannot all be listed (" + editor::FileUtils::pathToGenericUtf8(at) + ": " + ec.message() + ")";
    std::sort(documents.begin(), documents.end());
    return documents;
}

RemoveUnusedResult jasperengine::editor::htmlui::removeUnusedImports(const ImportTarget& target){
    RemoveUnusedResult result;
    ImportManifestWriter writer(target.assetsDir);
    const ImportManifest manifest = writer.read();
    if (manifest.empty())
        return result;

    // what the documents reference
    std::set<std::string> referenced;
    std::string unreadable;
    const fs::path assetsDir = target.assetsDir;
    const HtmlUIFileReader reader = [assetsDir, &unreadable](const std::string& path, std::string* content){
        const fs::path file = assetsDir / editor::FileUtils::pathFromUtf8(path);
        std::error_code ec;
        if (!fs::is_regular_file(file, ec))
            return false;
        if (content && !SharedFileReader::readAll(file, *content)){
            if (unreadable.empty())
                unreadable = path;
            return false;
        }
        return true;
    };
    const std::vector<std::string> documents = findProjectDocuments(target, &result.error);
    if (!result.error.empty()){
        result.error += ", and a page there may use any of the imports: nothing was removed";
        return result;
    }
    for (const std::string& document : documents){
        for (const DiscoveredReference& reference : discoverRemoteReferences(target, document, &unreadable))
            referenced.insert(ImportManifest::normalizeUrl(reference.url));
        for (const HtmlUIReference& reference : collectHtmlUIReferences(document, reader)){
            if (reference.remote)
                referenced.insert(ImportManifest::normalizeUrl(reference.raw.empty() ? reference.path : reference.raw));
        }
    }

    if (!unreadable.empty()){
        result.error = unreadable + " cannot be read whole, and it may use any of the imports: nothing was removed";
        return result;
    }

    // entries referenced directly, then the ones whose file a used entry lists
    std::set<std::string> used;
    for (const ImportEntry& entry : manifest.entries()){
        if (referenced.count(entry.url))
            used.insert(entry.url);
    }
    for (bool grew = true; grew;){
        grew = false;
        std::set<std::string> usedFiles;
        for (const ImportEntry& entry : manifest.entries()){
            if (!used.count(entry.url))
                continue;
            usedFiles.insert(entry.path);
            usedFiles.insert(entry.files.begin(), entry.files.end());
        }
        for (const ImportEntry& entry : manifest.entries()){
            if (!used.count(entry.url) && usedFiles.count(entry.path)){
                used.insert(entry.url);
                grew = true;
            }
        }
    }

    std::set<std::string> keptFiles;
    std::vector<const ImportEntry*> unused;
    for (const ImportEntry& entry : manifest.entries()){
        if (used.count(entry.url)){
            keptFiles.insert(entry.path);
            keptFiles.insert(entry.files.begin(), entry.files.end());
            if (!entry.license.empty())
                keptFiles.insert(entry.license);
        }else{
            unused.push_back(&entry);
        }
    }
    if (unused.empty())
        return result;

    std::set<std::string> toDelete;
    for (const ImportEntry* entry : unused){
        result.removedUrls.push_back(entry->url);
        toDelete.insert(entry->path);
        toDelete.insert(entry->files.begin(), entry->files.end());
        if (!entry->license.empty())
            toDelete.insert(entry->license);
    }
    if (!writer.remove(result.removedUrls, &result.error))
        return result;

    // the removals beneath the project (util/SafeWrite.h)
    jasperengine::editor::safewrite::Scope scope(std::vector<std::filesystem::path>{target.projectRoot, target.assetsDir});
    std::error_code ec;
    for (const std::string& file : toDelete){
        if (file.empty() || keptFiles.count(file))
            continue;
        const fs::path absolute = target.toAbsolute(file);
        if (target.toAssetPath(absolute).empty())
            continue;   // never outside the assets
        // (beneath the project: the entry itself, never through a link)
        if (jasperengine::editor::FileUtils::removePath(absolute, ec))
            result.deletedFiles.push_back(file);
        // directories the import created and left empty
        fs::path parent = absolute.parent_path();
        while (!target.toAssetPath(parent).empty() && fs::is_directory(parent, ec) && fs::is_empty(parent, ec)){
            jasperengine::editor::FileUtils::removePath(parent, ec);
            parent = parent.parent_path();
        }
    }
    return result;
}
