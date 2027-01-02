// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// io/watch/SharedFileReader::readAll: the whole file or a failure, never a part taken for the whole

#include "io/watch/SharedFileReader.h"

#include "support/TestTempDir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace SharedFileReaderTest_cpp {

using namespace jasperengine;
using jasperengine::test::TestTempDir;
namespace fs = std::filesystem;

namespace {

    struct ReadFaults {
        explicit ReadFaults(ReadFaultInjector fault){ setReadFaultInjector(std::move(fault)); }
        ~ReadFaults(){ setReadFaultInjector(nullptr); }
    };

    std::string patterned(size_t size){
        std::string text(size, '\0');
        for (size_t i = 0; i < size; i++) text[i] = static_cast<char>('a' + i % 23);
        return text;
    }

}

// Every read of a file fails in turn, the one that finds its end too (the only one of an empty file)
TEST(SharedFileReader, AFailedReadIsNotTheEndOfTheFile){
    const TestTempDir dir("sharedfilereader");
    for (const size_t size : {size_t{0}, size_t{1}, size_t{kFaultChunkSize}, size_t{kFaultChunkSize} * 3 + 5}){
        const fs::path file = dir / std::to_string(size);
        TestTempDir::write(file, patterned(size));
        for (uint64_t at = 0;; at = std::min<uint64_t>(at + kFaultChunkSize, size)){
            const ReadFaults faults([&](const fs::path& path, uint64_t offset) { return path == file && offset == at; });
            std::string text = "before";
            std::vector<uint8_t> bytes(3);
            EXPECT_FALSE(SharedFileReader::readAll(file, text)) << size << " bytes, at " << at;
            EXPECT_FALSE(SharedFileReader::readAll(file, bytes)) << size << " bytes, at " << at;
            EXPECT_TRUE(text.empty() && bytes.empty()) << size << " bytes, at " << at;
            if (at == size) break;
        }
        std::string text = "before";
        EXPECT_TRUE(SharedFileReader::readAll(file, text)) << size;
        EXPECT_EQ(text, patterned(size));
    }
    std::string text;
    EXPECT_FALSE(SharedFileReader::readAll(dir.path(), text)) << "a folder";
    EXPECT_FALSE(SharedFileReader::readAll(dir / "none", text));
}

// The size at the open is no promise: another program writes on, or cuts the file, while it is read
TEST(SharedFileReader, ReadsToTheEndOfAFileThatChangesItsSize){
    const TestTempDir dir("sharedfilereader");
    const fs::path file = dir / "file";
    const std::string whole = patterned(static_cast<size_t>(kFaultChunkSize) * 5 + 11);
    for (const size_t before : {size_t{0}, size_t{10}, whole.size() + 70000}){
        TestTempDir::write(file, patterned(before));
        bool changed = false;
        const ReadFaults faults([&](const fs::path&, uint64_t) {
            if (!changed) TestTempDir::write(file, whole);
            changed = true;
            return false;
        });
        std::string text;
        EXPECT_TRUE(SharedFileReader::readAll(file, text)) << before;
        EXPECT_TRUE(text == whole) << before << ": " << text.size() << " of " << whole.size() << " bytes";
    }
}

}
