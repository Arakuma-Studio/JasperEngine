// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "VfxLibraryCli.h"

#include "CallCommand.h"
#include "asset/AssetTypes.h"
#include "io/AtomicFile.h"
#include "pose/PoseImage.h"
#include "titleart/library/TitleLibraryCliTools.h"
#include "util/FileUtils.h"
#include "vfx/VfxBuiltinResources.h"
#include "vfx/VfxCodec.h"
#include "vfx/VfxLibrary.h"
#include "vfx/VfxLibraryVerify.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    constexpr int VFX_CLI_OK = 0;
    constexpr int VFX_CLI_FINDINGS = 1;
    constexpr int VFX_CLI_USAGE = 2;
    // the frames a thumbnail's capture takes over the effect's duration (the still is the busiest,
    // the hover strip the middle of each eighth)
    constexpr int VFX_CLI_THUMB_FRAMES = 16;
    // the capture's square cell; the frames are cropped to what they cover and fitted into 240 x 135
    constexpr int VFX_CLI_THUMB_CELL = 256;

    struct VfxCliArgs {
        std::map<std::string, std::string> values;
        std::set<std::string> flags;
        std::string error;
    };

    VfxCliArgs vfxCliParse(int argc, char** argv, const std::set<std::string>& withValue, const std::set<std::string>& flags) {
        VfxCliArgs out;
        for (int i = 0; i < argc; i++) {
            const std::string a = argv[i];
            if (withValue.count(a)) {
                if (i + 1 >= argc) {
                    out.error = a + " takes a value";
                    return out;
                }
                out.values[a] = argv[++i];
            } else if (flags.count(a)) {
                out.flags.insert(a);
            } else {
                out.error = "unknown argument " + a;
                return out;
            }
        }
        return out;
    }

    bool vfxCliGlob(const std::string& glob, const std::string& text) {
        std::string re;
        for (const char c : glob) {
            if (c == '*') re += ".*";
            else if (c == '?') re += '.';
            else if (std::string("\\^$.|+()[]{}").find(c) != std::string::npos) re += std::string("\\") + c;
            else re += c;
        }
        return std::regex_match(text, std::regex(re));
    }

    // a comma-separated list of globs over the id and the thumbnail stem; empty: everything
    bool vfxCliWanted(const std::string& only, const vfxedit::VfxLibraryEntry& entry) {
        if (only.empty()) return true;
        const std::string stem = vfxedit::vfxThumbnailStem(entry);
        for (size_t from = 0; from < only.size();) {
            const size_t comma = only.find(',', from);
            const std::string glob = only.substr(from, comma == std::string::npos ? std::string::npos : comma - from);
            if (!glob.empty() && (vfxCliGlob(glob, entry.id) || vfxCliGlob(glob, stem))) return true;
            from = comma == std::string::npos ? only.size() : comma + 1;
        }
        return false;
    }

    bool vfxCliWrite(const fs::path& path, const std::string& bytes, std::string& error) {
        const io::WriteResult written = io::writeFileAtomic(path, bytes);
        if (written.ok()) return true;
        error = path.string() + ": cannot be written: " + io::describeWriteError(written);
        return false;
    }

    // a project the one-shot headless editor opens, holding the documents to render
    bool vfxCliScratch(const fs::path& dir, std::string& error) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "assets" / "items", ec);
        fs::create_directories(dir / "scripts", ec);
        return vfxCliWrite(dir / "project.yaml", "name: Visual Effects Library Scratch\nassetsDir: assets\nluaDir: scripts\nscenes: []\n", error);
    }

    // the headless editor `runCalls` starts inherits it: shaders compiled once survive the run
    void vfxCliShaderCache() {
#if !defined(_WIN32)
        const std::string mesaCache =
            titlelibrary::mesaShaderCacheDir(std::getenv("MESA_SHADER_CACHE_DIR"), std::getenv("XDG_CACHE_HOME"), std::getenv("HOME"));
        if (!mesaCache.empty()) setenv("MESA_SHADER_CACHE_DIR", mesaCache.c_str(), 0);
#endif
    }

    struct VfxCliItem {
        const vfxedit::VfxLibraryEntry* entry = nullptr;
        std::string document;       // assets-relative .vfx in the scratch project
        std::string name;           // the rendered sequence's name
        std::string recipe;
        double duration = 1.0;      // seconds
    };

    // the built-in entries with pre-rendered thumbnails that `only` selects
    std::vector<const vfxedit::VfxLibraryEntry*> vfxCliThumbnailEntries(vfxedit::VfxLibrary& library, const std::string& only) {
        std::vector<const vfxedit::VfxLibraryEntry*> out;
        for (const vfxedit::VfxLibraryKind kind : vfxedit::VFX_LIBRARY_KINDS) {
            if (!vfxedit::vfxHasPrerenderedThumbnail(kind)) continue;
            for (const vfxedit::VfxLibraryEntry& entry : library.entries(kind)) {
                if (entry.scope == vfxedit::VfxLibraryScope::BuiltIn && vfxCliWanted(only, entry)) out.push_back(&entry);
            }
        }
        return out;
    }

    // the built-in images (patterns, sprites) `doc` names, with their .meta, into the scratch
    // project, as a committed edit writes them into a real one (missingBuiltinWriteItems): the
    // documents here are written as files, so nothing else puts them there, and an effect's
    // pattern the project lacks never loads
    bool vfxCliWriteBuiltins(const fs::path& scratch, const vfx::VfxDocument& doc, std::string& error) {
        for (const std::string& path : vfxedit::collectBuiltinResources(doc)) {
            const fs::path target = scratch / "assets" / FileUtils::pathFromUtf8(path);
            std::error_code ec;
            if (fs::exists(target, ec)) continue;
            std::string bytes;
            if (!vfxedit::vfxBuiltinResource(path, bytes)) continue;
            if (!vfxCliWrite(target, bytes, error) || !vfxCliWrite(AssetTypes::metaPathFor(target), vfxedit::builtinResourceMeta(path), error))
                return false;
        }
        return true;
    }

    // writes each entry's document into the scratch project; the items that wrote
    std::vector<VfxCliItem> vfxCliPlan(vfxedit::VfxLibrary& library, const std::vector<const vfxedit::VfxLibraryEntry*>& entries,
                                       const fs::path& scratch, std::vector<std::string>& failures) {
        std::vector<VfxCliItem> items;
        for (const vfxedit::VfxLibraryEntry* entry : entries) {
            vfx::VfxDocument doc;
            std::string error;
            if (!vfxedit::vfxLibraryEntryDocument(*entry, library, doc, error)) {
                failures.push_back(entry->id + ": " + error);
                continue;
            }
            VfxCliItem item;
            item.entry = entry;
            item.name = "t" + std::to_string(items.size());
            item.document = "items/" + item.name + vfx::kVfxExtension;
            item.recipe = vfxedit::vfxThumbnailRecipe(*entry, library);
            item.duration = doc.duration;
            if (!vfxCliWrite(scratch / "assets" / item.document, vfx::VfxCodec::write(doc), error) ||
                    !vfxCliWriteBuiltins(scratch, doc, error)) {
                failures.push_back(entry->id + ": " + error);
                continue;
            }
            items.push_back(std::move(item));
        }
        return items;
    }

    int vfxCliBakeThumbnails(int argc, char** argv, const char* executable) {
        const VfxCliArgs a = vfxCliParse(argc, argv, {"--only", "--out", "--scratch"}, {"--check"});
        if (!a.error.empty()) {
            std::cerr << "vfx-library bake-thumbnails: " << a.error << "\n";
            return VFX_CLI_USAGE;
        }
        const fs::path out = a.values.count("--out") ? fs::path(a.values.at("--out")) : fs::path(vfxedit::VFX_THUMBNAILS_SOURCE_DIR);
        const std::string only = a.values.count("--only") ? a.values.at("--only") : std::string();
        vfxedit::VfxLibrary library;
        const std::vector<const vfxedit::VfxLibraryEntry*> entries = vfxCliThumbnailEntries(library, only);
        if (entries.empty()) {
            std::cerr << "vfx-library bake-thumbnails: no built-in Starter, Kit or Layer Preset matches \"" << only << "\"\n";
            return VFX_CLI_USAGE;
        }
        if (a.flags.count("--check")) {
            int stale = 0;
            for (const vfxedit::VfxLibraryEntry* entry : entries) {
                const std::string recipe = vfxedit::vfxThumbnailRecipe(*entry, library);
                for (const std::string& file : {vfxedit::vfxThumbnailFileName(*entry), vfxedit::vfxThumbnailHoverFileName(*entry)}) {
                    const std::string have = vfxedit::vfxReadThumbnailRecipe(out / file);
                    if (have.empty()) std::cout << "missing " << entry->id << ": " << (out / file).string() << "\n";
                    else if (have != recipe) std::cout << "stale " << entry->id << ": " << (out / file).string() << "\n";
                    if (have != recipe) stale++;
                }
            }
            std::cout << "vfx-library bake-thumbnails --check: " << entries.size() * 2 << " thumbnails, " << stale << " stale or missing\n";
            return stale ? VFX_CLI_FINDINGS : VFX_CLI_OK;
        }

        const fs::path scratch = a.values.count("--scratch") ? fs::path(a.values.at("--scratch")) : fs::temp_directory_path() / "vfx-thumbnails";
        std::string error;
        if (!vfxCliScratch(scratch, error)) {
            std::cerr << "vfx-library bake-thumbnails: " << error << "\n";
            return VFX_CLI_USAGE;
        }
        std::vector<std::string> failures;
        const std::vector<VfxCliItem> items = vfxCliPlan(library, entries, scratch, failures);
        std::vector<std::pair<std::string, nlohmann::json>> calls;
        for (const VfxCliItem& item : items) {
            // bake_vfx caps fps at 60: a short effect takes fewer frames
            const int frames = std::clamp((int)std::floor(item.duration * 60.0), 1, VFX_CLI_THUMB_FRAMES);
            calls.push_back({"bake_vfx", nlohmann::json{{"path", "assets/" + item.document}, {"output", "sequence"}, {"frames", frames},
                                                        {"cell", VFX_CLI_THUMB_CELL}, {"view", "three_quarter"}, {"name", item.name},
                                                        {"folder", "assets/renders"}, {"overwrite", true}, {"timeout_seconds", 600}}});
        }
        vfxCliShaderCache();
        const auto start = std::chrono::steady_clock::now();
        std::vector<cli::CallResult> results;
        if (!calls.empty()) cli::CallCommand::runCalls(scratch.string(), calls, true, results, executable);
        int written = 0;
        size_t bytes = 0;
        for (size_t i = 0; i < items.size(); i++) {
            const VfxCliItem& item = items[i];
            if (i < results.size() && !results[i].ok) {
                failures.push_back(item.entry->id + ": " + results[i].text);
                continue;
            }
            std::vector<PoseImage> frames;
            for (int k = 0;; k++) {
                char suffix[16];
                std::snprintf(suffix, sizeof(suffix), "_%04d.png", k);
                PoseImage frame;
                if (!PoseImage::readPng((scratch / "assets" / "renders" / (item.name + suffix)).string(), frame)) break;
                frames.push_back(std::move(frame));
            }
            PoseImage still, strip;
            std::string why;
            if (frames.empty()) why = "no render (the headless editor answered: " + (i < results.size() ? results[i].text : std::string("nothing")) + ")";
            else vfxedit::vfxThumbnailImages(frames, still, strip, why);
            std::string stillPng, stripPng;
            if (why.empty() && (!vfxedit::vfxEncodePngWithText(still, vfxedit::VFX_THUMBNAIL_TEXT_KEY, item.recipe, stillPng) ||
                                !vfxedit::vfxEncodePngWithText(strip, vfxedit::VFX_THUMBNAIL_TEXT_KEY, item.recipe, stripPng)))
                why = "the thumbnail does not encode";
            if (why.empty() && (!vfxCliWrite(out / vfxedit::vfxThumbnailFileName(*item.entry), stillPng, why) ||
                                !vfxCliWrite(out / vfxedit::vfxThumbnailHoverFileName(*item.entry), stripPng, why)))
                why = "cannot write: " + why;
            if (!why.empty()) {
                failures.push_back(item.entry->id + ": " + why);
                continue;
            }
            bytes += stillPng.size() + stripPng.size();
            written++;
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        for (const std::string& f : failures) std::cout << "failed " << f << "\n";
        std::cout << "vfx-library bake-thumbnails: " << written << " written (" << bytes << " bytes, " << seconds << " s), " << failures.size()
                  << " failed, into " << out.string() << "\n";
        return failures.empty() ? VFX_CLI_OK : VFX_CLI_FINDINGS;
    }

    int vfxCliVerify(int argc, char** argv, const char* executable) {
        const VfxCliArgs a = vfxCliParse(argc, argv, {"--thumbnails", "--platform", "--scratch"}, {"--no-thumbnails", "--pixels"});
        if (!a.error.empty() || (a.flags.count("--no-thumbnails") && a.values.count("--thumbnails"))) {
            std::cerr << "vfx-library verify: " << (a.error.empty() ? std::string("--thumbnails and --no-thumbnails exclude each other") : a.error) << "\n";
            return VFX_CLI_USAGE;
        }
        vfxedit::VfxLibraryVerifyOptions options;
        options.platform = a.values.count("--platform") ? a.values.at("--platform") : std::string("desktop");
        options.thumbnails = !a.flags.count("--no-thumbnails");
        options.thumbnailsDir = a.values.count("--thumbnails") ? fs::path(a.values.at("--thumbnails")) : fs::path(vfxedit::VFX_THUMBNAILS_SOURCE_DIR);
        vfxedit::VfxLibrary library;
        std::vector<vfxedit::VfxLibraryFinding> findings = vfxedit::verifyVfxLibrary(library, options);

        size_t rendered = 0;
        if (a.flags.count("--pixels")) {
            // AC33's pixel half: each entry's filmstrip and its pixel checks at default thresholds
            const fs::path scratch = a.values.count("--scratch") ? fs::path(a.values.at("--scratch")) : fs::temp_directory_path() / "vfx-verify";
            std::string error;
            if (!vfxCliScratch(scratch, error)) {
                std::cerr << "vfx-library verify: " << error << "\n";
                return VFX_CLI_USAGE;
            }
            std::vector<const vfxedit::VfxLibraryEntry*> entries;
            for (const vfxedit::VfxLibraryKind kind : vfxedit::VFX_LIBRARY_KINDS) {
                if (kind == vfxedit::VfxLibraryKind::ColorScheme) continue;
                for (const vfxedit::VfxLibraryEntry& entry : library.entries(kind)) {
                    if (entry.scope == vfxedit::VfxLibraryScope::BuiltIn) entries.push_back(&entry);
                }
            }
            std::vector<std::string> failures;
            const std::vector<VfxCliItem> items = vfxCliPlan(library, entries, scratch, failures);
            for (const std::string& f : failures) findings.push_back({f.substr(0, f.find(": ")), "invalid", f});
            std::vector<std::pair<std::string, nlohmann::json>> calls;
            for (const VfxCliItem& item : items)
                calls.push_back({"preview_vfx", nlohmann::json{{"path", "assets/" + item.document}, {"frames", 6}, {"platform", options.platform},
                                                               {"timeout_seconds", 600}}});
            vfxCliShaderCache();
            std::vector<cli::CallResult> results;
            if (!calls.empty()) cli::CallCommand::runCalls(scratch.string(), calls, true, results, executable);
            for (size_t i = 0; i < items.size(); i++) {
                const std::string item = std::string(vfxedit::vfxLibraryKindName(items[i].entry->kind)) + ":" + items[i].entry->id;
                if (i >= results.size()) {
                    findings.push_back({item, "render_failed", "the headless editor did not render it"});
                    continue;
                }
                const nlohmann::json& report = results[i].structured;
                if (!report.is_object() || !report.contains("checks")) {
                    findings.push_back({item, "render_failed", results[i].text});
                    continue;
                }
                rendered++;
                for (const nlohmann::json& check : report["checks"]) {
                    if (check.value("status", "") == "FAIL")
                        findings.push_back({item, "check_failed", check.value("id", "") + " (rendered): " +
                                                                      (check.contains("measured") ? check["measured"].dump() : std::string("FAIL"))});
                }
            }
        }
        for (const vfxedit::VfxLibraryFinding& f : findings) std::cout << f.code << " " << f.item << ": " << f.message << "\n";
        size_t entries = 0;
        for (const vfxedit::VfxLibraryKind kind : vfxedit::VFX_LIBRARY_KINDS) entries += library.entries(kind).size();
        std::cout << "vfx-library verify: " << entries << " entries, " << rendered << " rendered, " << findings.size() << " finding(s)\n";
        return findings.empty() ? VFX_CLI_OK : VFX_CLI_FINDINGS;
    }

    struct VfxCliSubcommand {
        const char* name;
        const char* usage;
        const char* summary;
        int (*run)(int argc, char** argv, const char* exe);
    };

    const VfxCliSubcommand VFX_CLI_SUBCOMMANDS[] = {
        {"bake-thumbnails", "bake-thumbnails [--only <glob>] [--check] [--out <dir>] [--scratch <dir>]",
         "Render every built-in Starter, Kit and Layer Preset's thumbnail and hover strip in a headless editor (GPU); --check compares recipes only",
         vfxCliBakeThumbnails},
        {"verify", "verify [--thumbnails <dir> | --no-thumbnails] [--pixels] [--platform <p>] [--scratch <dir>]",
         "Every built-in entry: clean read, name, provenance, denied terms, the checks at default thresholds, current thumbnails; --pixels "
         "renders them too (GPU)",
         vfxCliVerify},
    };

    void vfxCliHelp(std::ostream& out, const char* exe) {
        out << "usage: " << exe << " vfx-library <subcommand> [options]\n\nSubcommands:\n";
        for (const VfxCliSubcommand& s : VFX_CLI_SUBCOMMANDS) out << "  " << s.usage << "\n      " << s.summary << "\n";
        out << "\nExit codes: 0 ok, 1 findings, 2 usage or I/O error.\n";
    }

}

int VfxLibraryCli::run(int argc, char** argv, const char* executableName) {
    if (argc < 2 || std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0 || std::strcmp(argv[1], "help") == 0) {
        vfxCliHelp(argc < 2 ? std::cerr : std::cout, executableName);
        return argc < 2 ? VFX_CLI_USAGE : VFX_CLI_OK;
    }
    for (const VfxCliSubcommand& s : VFX_CLI_SUBCOMMANDS) {
        if (std::strcmp(argv[1], s.name) == 0) return s.run(argc - 2, argv + 2, executableName);
    }
    std::cerr << "vfx-library: unknown subcommand `" << argv[1] << "`\n";
    vfxCliHelp(std::cerr, executableName);
    return VFX_CLI_USAGE;
}
