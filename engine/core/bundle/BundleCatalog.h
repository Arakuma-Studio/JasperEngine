// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef BUNDLE_BUNDLECATALOG_H
#define BUNDLE_BUNDLECATALOG_H

// The catalog of exported bundles (docs/specs/content-bundles.md R65) and its comparison with
// what a device has (R66). These are the plain JSON bytes: the signature and the encryption
// around them are the caller's.

#include "Export.h"

#include "json.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace jasperengine::bundle {

    struct CatalogEntry {
        std::string name;
        int64_t stamp = 0;
        std::string version;                    // the project's display version
        std::string file;                       // <name>-<platform>[-<backend>].jbundle
        uint64_t downloadSize = 0;
        uint64_t unpackedSize = 0;
        std::string sha256;                     // of the file, lowercase hex
        std::string contentFormat;              // "<major>.<minor>", as a content manifest's
        std::vector<std::string> modules;       // player modules its content needs
        std::vector<std::string> cppClasses;    // C++ script classes its scenes use
        bool ownKey = false;                    // R54: opened by a key of its own, not the project's
        std::map<std::string, std::string> data;
        nlohmann::json extra = nlohmann::json::object();   // keys of a newer minor, kept
    };

    struct JASPERENGINE_API BundleCatalog {
        // a newer minor only adds keys; a newer major is refused
        static constexpr int SCHEMA_MAJOR = 1;
        static constexpr int SCHEMA_MINOR = 0;

        std::string platform;
        std::string backend;                    // empty where the platform has one
        std::string shaderLanguage;
        std::vector<CatalogEntry> entries;      // sorted by name
        nlohmann::json extra = nlohmann::json::object();

        std::string toJson() const;
        static bool fromJson(std::string_view bytes, BundleCatalog& out, std::string& error);
    };

    // bundles-<platform>[-<backend>].jcatalog
    JASPERENGINE_API std::string catalogFileName(const std::string& platform, const std::string& backend);

    // R65: exporting a bundle replaces its entry and keeps the others. True when it replaced one
    JASPERENGINE_API bool mergeEntry(BundleCatalog& catalog, const CatalogEntry& entry);

    // What the device has of one bundle name
    enum class InstalledFileState : uint8_t {
        Active,
        PendingRestart,
        Disabled,
        Other,          // superseded, locked, corrupt ...: on the device, not in use
    };
    struct InstalledFile {
        int64_t stamp = 0;
        InstalledFileState state = InstalledFileState::Other;
    };
    struct InstalledBundle {
        std::string name;
        int64_t stampInUse = 0;                 // 0: none of that name is in use
        bool embedded = false;                  // the one in use is the build's
        std::vector<InstalledFile> files;       // its files in data://bundles/
    };

    // Whether this player can mount an entry (R25 decides; the caller supplies it)
    struct Compatibility {
        enum class Code : uint8_t {
            Ok,
            NeedsAppUpdate,
            WrongPlatform,
        };
        Code code = Code::Ok;
        std::string reason;
    };
    using CompatibilityCheck = std::function<Compatibility(const CatalogEntry&)>;

    enum class CompareStatus : uint8_t {
        NotInstalled,
        UpdateAvailable,
        UpToDate,
        InstalledNewer,
        Disabled,
        Incompatible,
    };
    JASPERENGINE_API const char* compareStatusName(CompareStatus status);
    // needs_app_update or wrong_platform; empty for Ok
    JASPERENGINE_API const char* compatibilityCodeName(Compatibility::Code code);

    struct CompareRow {
        std::string name;
        std::string file;
        std::string version;
        uint64_t downloadSize = 0;
        uint64_t unpackedSize = 0;
        std::string sha256;
        std::map<std::string, std::string> data;
        int64_t installedStamp = 0;             // the newest in use or waiting for a restart; 0 none
        int64_t catalogStamp = 0;
        bool ownKey = false;
        CompareStatus status = CompareStatus::NotInstalled;
        Compatibility::Code code = Compatibility::Code::Ok;   // set when Incompatible
        std::string reason;
    };

    struct CompareTarget {
        std::string platform;
        std::string backend;
    };

    // R66: one row per entry, in the catalog's order. A catalog of another platform or backend
    // gives no rows and false with `error`. A null `check` takes every entry as mountable.
    JASPERENGINE_API bool compare(const BundleCatalog& catalog, const CompareTarget& target,
                                  const std::vector<InstalledBundle>& installed, const CompatibilityCheck& check,
                                  std::vector<CompareRow>& rows, std::string& error);

}

#endif // BUNDLE_BUNDLECATALOG_H
