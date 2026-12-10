// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef RESOURCEPACK_H
#define RESOURCEPACK_H

#include "Export.h"
#include "JPak.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace jasperengine {

    // The packed content Data::open() and File::open() read through (the editor never opens a
    // pack: it mounts none). Two formats:
    //  - a .jpak v1 content pack (JPak.h; docs/specs/S30-shipping.md D6): what Build Settings >
    //    Pack Content writes (content.jpak), found next to the executable or mounted by the
    //    player (the web player mounts the one it fetched, in memory);
    //  - the older "resources.pak" (DXPK1, obfuscated), still read.
    // Keys are the pack's paths: asset://x is "assets/x", shader://x "assets/shaders/x", lua://x
    // "lua/x", content://x "x" (game.json, cooked scenes), a plain relative path "assets/<path>".
    // Every query asks the .jpak first, then resources.pak. ContentFiles (ContentFiles.h) adds the
    // loose files behind them; File::open and Data::open read in that same order.
    class JASPERENGINE_API ResourcePack {
    public:
        struct DirEntry {
            std::string name;
            bool folder = false;
        };

        // Paths are the ones Data::open() takes: asset://, lua://, shader://, content:// or
        // asset-relative
        // (a view: nothing is made of the path while nothing is mounted, as File::open asks on
        // every read)
        static bool contains(std::string_view path);
        // the unpacked size of an entry, false when the pack does not hold it
        static bool size(const std::string& path, uint64_t& outSize);
        // Adds to `out` the files and folders directly in a content folder ("shader://",
        // "asset://images") that the packs hold, each name once; false when they hold nothing there
        static bool list(const std::string& dir, std::vector<DirEntry>& out);
        static bool read(const std::string& path, std::vector<unsigned char>& outData);
        // The entry's bytes in place, where the content pack lives in memory (the web): no copy to
        // read, none to keep. False elsewhere; a caller then reads.
        static bool view(const std::string& path, std::span<const uint8_t>& out);
        // Data::open can take ownership directly, without copying the packed bytes.
        static bool readOwned(const std::string& path, std::unique_ptr<unsigned char[]>& outData,
                              unsigned int& outSize);

        // Mounts a content pack before anything reads (replacing one mounted earlier): a file, or
        // memory the caller keeps alive. False with a message when it is not a valid pack.
        static bool mountContentPack(const std::filesystem::path& path, std::string* error = nullptr);
        static bool mountContentPack(std::span<const uint8_t> bytes, std::string* error = nullptr);
        // Takes the content pack away (a mounted one or the one found beside the executable): reads
        // go to the loose files. A RangeReader open on it keeps reading it.
        static void unmountContentPack();
        static const JPak* contentPack();
        // Changes whenever what is mounted changes (mountContentPack, unmountContentPack), never
        // otherwise: a cache of what the content holds (a lookup that found nothing, an index read
        // once) keeps the value it was made at and is made again when it differs. One atomic load.
        static uint64_t contentGeneration();
        // the pack key of a path (empty: no pack holds it, e.g. data:// or an absolute path)
        static std::string packKey(const std::string& path);
        // A packed entry read in parts (videos, streamed files: their readers ask for positions,
        // never the whole file in memory): open() gives the entry's size; readRange() the bytes
        // [from, from + count) of the entry. A .jpak range is not hash-checked (JPak::readRange).
        class JASPERENGINE_API RangeReader {
        public:
            ~RangeReader();
            bool open(const std::string& path);
            uint64_t size() const { return entrySize; }
            bool readRange(uint64_t from, unsigned char* dst, size_t count);
        private:
            // a .jpak's entry; the pack lives while it is read, a mount after open() notwithstanding
            std::shared_ptr<const JPak> pack;
            const JPak::Entry* packEntry = nullptr;
            // resources.pak's
            void* file = nullptr;
            uint64_t entryOffset = 0;
            uint64_t entrySize = 0;
            uint8_t key = 0;
            uint32_t shift = 0;
        };
    };

}

#endif
