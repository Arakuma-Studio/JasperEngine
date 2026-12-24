// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "Hash.h"

#include "util/Sha1Digest.h"
#include "util/Sha256.h"

std::string jasperengine::htmlui::compat::sha1Hex(std::string_view data){
    const auto digest = sha1Digest(data);
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(40);
    for (auto byte : digest){
        out += hex[byte >> 4];
        out += hex[byte & 15];
    }
    return out;
}

std::string jasperengine::htmlui::compat::sha256Hex(std::string_view data){
    return jasperengine::sha256Hex(data);
}

uint64_t jasperengine::htmlui::compat::fnv1a64(std::string_view data, uint64_t seed){
    uint64_t hash = seed;
    for (unsigned char c : data){
        hash ^= c;
        hash *= 0x100000001b3ull;
    }
    return hash;
}

std::string jasperengine::htmlui::compat::toHex(uint64_t value, int digits){
    static const char* hex = "0123456789abcdef";
    std::string out((size_t)digits, '0');
    for (int i = digits - 1; i >= 0; i--){
        out[(size_t)i] = hex[value & 0xF];
        value >>= 4;
    }
    return out;
}
