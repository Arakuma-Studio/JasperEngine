// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef JASPERENGINE_SHA1_DIGEST_H
#define JASPERENGINE_SHA1_DIGEST_H

#include <array>
#include <cstdint>
#include <string_view>

namespace jasperengine {

    // Only for formats requiring SHA-1: the RFC 6455 handshake and HTML UI content IDs.
    std::array<uint8_t, 20> sha1Digest(std::string_view data);
}

#endif
