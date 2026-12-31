// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Archives a test writes byte by byte, to stand for downloaded ones: also names and links no packer would write.

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace jaspertest::archive {

struct Entry {
    Entry(std::string name, std::string bytes, char type = '0', std::string link = "", unsigned mode = 0644)
        : name(std::move(name)), bytes(std::move(bytes)), type(type), link(std::move(link)), mode(mode) {}
    std::string name;
    std::string bytes;
    char type;          // '0' file, '5' folder, '2' symlink, '1' hard link
    std::string link;
    unsigned mode;
};

// a zero-padded octal field of length - 1 digits and a NUL
inline void octal(char* field, size_t length, uint64_t value) {
    for (size_t i = length - 1; i-- > 0;) {
        field[i] = char('0' + (value & 7));
        value >>= 3;
    }
    field[length - 1] = '\0';
}

inline std::string header(const std::string& name, uint64_t size, char type, const std::string& link, unsigned mode) {
    std::string block(512, '\0');
    std::memcpy(&block[0], name.data(), std::min<size_t>(name.size(), 100));
    octal(&block[100], 8, mode);
    octal(&block[108], 8, 0);
    octal(&block[116], 8, 0);
    octal(&block[124], 12, size);
    octal(&block[136], 12, 0);
    block[156] = type;
    std::memcpy(&block[157], link.data(), std::min<size_t>(link.size(), 100));
    std::memcpy(&block[257], "ustar\0" "00", 8);
    std::memset(&block[148], ' ', 8);
    unsigned sum = 0;
    for (unsigned char c : block) sum += c;
    octal(&block[148], 7, sum);   // six digits and a NUL, then the blank already there
    return block;
}

inline std::string padded(const std::string& bytes) {
    return bytes + std::string((512 - bytes.size() % 512) % 512, '\0');
}

// a tar; names over 100 bytes get a GNU long-name entry, and `pax` puts the name in a pax header instead
inline std::string tar(const std::vector<Entry>& entries, bool pax = false) {
    std::string out;
    for (const Entry& e : entries) {
        std::string name = e.name;
        if (name.size() > 99) {
            if (pax) {
                std::string record = " path=" + name + "\n";
                std::string length = std::to_string(record.size() + 3);
                record = length + record;
                if (record.size() != std::stoul(length)) record = std::to_string(record.size()) + record.substr(length.size());
                out += header("PaxHeader", record.size(), 'x', "", 0644) + padded(record);
            } else {
                out += header("././@LongLink", name.size() + 1, 'L', "", 0644) + padded(name + '\0');
            }
            name = name.substr(0, 99);
        }
        const uint64_t size = e.type == '0' ? e.bytes.size() : 0;
        out += header(name, size, e.type, e.link, e.mode);
        if (size) out += padded(e.bytes);
    }
    return out + std::string(1024, '\0');
}

inline uint32_t crc32Of(const std::string& data) {
    uint32_t crc = 0xffffffffu;
    for (unsigned char c : data) {
        crc ^= c;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// gzip with stored deflate blocks (RFC 1951 BTYPE 00): what the reader inflates, with no compressor here
inline std::string gzip(const std::string& data) {
    std::string out = std::string("\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x03", 10);
    size_t pos = 0;
    do {
        const size_t n = std::min<size_t>(data.size() - pos, 65535);
        const bool last = pos + n == data.size();
        out += char(last ? 1 : 0);
        out += char(n & 0xff);
        out += char(n >> 8);
        out += char(~n & 0xff);
        out += char((~n >> 8) & 0xff);
        out.append(data, pos, n);
        pos += n;
    } while (pos < data.size());
    const uint32_t crc = crc32Of(data);
    for (int i = 0; i < 4; i++) out += char((crc >> (8 * i)) & 0xff);
    for (int i = 0; i < 4; i++) out += char((data.size() >> (8 * i)) & 0xff);
    return out;
}

}
