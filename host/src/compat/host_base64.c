// SPDX-License-Identifier: MIT
// Base64 for the host (replaces mbedtls).

#include <stdint.h>
#include <string.h>
#include "mbedtls/base64.h"

static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int decode_char(unsigned char c) {
    const char* p = c ? strchr(alphabet, c) : NULL;
    return p ? (int)(p - alphabet) : -1;
}

int mbedtls_base64_decode(unsigned char* dst, size_t dlen, size_t* olen, const unsigned char* src, size_t slen) {
    size_t   out   = 0;
    uint32_t accum = 0;
    int      bits  = 0;
    size_t   pad   = 0;
    // First pass: validate and count
    for (size_t i = 0; i < slen; i++) {
        unsigned char c = src[i];
        if (c == '\r' || c == '\n' || c == ' ') {
            continue;
        }
        if (c == '=') {
            pad++;
            continue;
        }
        if (pad > 0 || decode_char(c) < 0) {
            return MBEDTLS_ERR_BASE64_INVALID_CHARACTER;
        }
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out++;
        }
    }
    *olen = out;
    if (dst == NULL || dlen < out) {
        return MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL;
    }
    out  = 0;
    bits = 0;
    for (size_t i = 0; i < slen; i++) {
        int value = decode_char(src[i]);
        if (value < 0) {
            continue;
        }
        accum = (accum << 6) | (uint32_t)value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            dst[out++] = (accum >> bits) & 0xff;
        }
    }
    return 0;
}

int mbedtls_base64_encode(unsigned char* dst, size_t dlen, size_t* olen, const unsigned char* src, size_t slen) {
    size_t needed = 4 * ((slen + 2) / 3);
    *olen         = needed + 1;
    if (dst == NULL || dlen < needed + 1) {
        return MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL;
    }
    size_t out = 0;
    for (size_t i = 0; i < slen; i += 3) {
        uint32_t chunk = (uint32_t)src[i] << 16;
        if (i + 1 < slen) chunk |= (uint32_t)src[i + 1] << 8;
        if (i + 2 < slen) chunk |= src[i + 2];
        dst[out++] = alphabet[(chunk >> 18) & 63];
        dst[out++] = alphabet[(chunk >> 12) & 63];
        dst[out++] = i + 1 < slen ? alphabet[(chunk >> 6) & 63] : '=';
        dst[out++] = i + 2 < slen ? alphabet[chunk & 63] : '=';
    }
    dst[out] = '\0';
    *olen    = out;
    return 0;
}
