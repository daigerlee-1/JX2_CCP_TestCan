#pragma once
#include <array>
#include <cstdint>
#include <string_view>

namespace uds {
struct Route { unsigned request, response; };
constexpr Route physical{0x784, 0x78C};
constexpr Route functional{0x7DF, 0x780};
struct Frame {
    unsigned id{};
    unsigned dlc{};
    std::array<uint8_t,8> data{};
};
inline int digit(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c-L'0';
    if (c >= L'A' && c <= L'F') return c-L'A'+10;
    if (c >= L'a' && c <= L'f') return c-L'a'+10;
    return -1;
}
inline bool encode(Route route, std::wstring_view hex, Frame& out) {
    Frame f{route.request,8};
    int high = -1;
    for (auto c : hex) {
        if (c == L' ' && high < 0) continue;
        int n = digit(c);
        if (n < 0 || f.data[0] == 7) return false;
        if (high < 0) high = n;
        else {
            ++f.data[0];
            f.data[f.data[0]] = static_cast<uint8_t>(high*16+n);
            high = -1;
        }
    }
    if (high >= 0 || !f.data[0]) return false;
    out = f;
    return true;
}
enum class Result { Ignore, Positive, Negative, Pending, Unsupported, Invalid };
inline Result classify(Route route, const Frame& tx, const Frame& rx) {
    if (rx.id != route.response) return Result::Ignore;
    const auto& d = rx.data;
    if (rx.dlc < 2 || rx.dlc > 8) return Result::Invalid;
    if ((d[0] & 0xF0) == 0x10) return Result::Unsupported;
    if (!d[0] || d[0] >= rx.dlc) return Result::Invalid;
    const auto sid = tx.data[1];
    if (d[1] == 0x7F) {
        if (d[0] != 3) return Result::Invalid;
        if (d[2] != sid) return Result::Ignore;
        return d[3] == 0x78 ? Result::Pending : Result::Negative;
    }
    if (d[1] != sid+0x40) return Result::Ignore;
    unsigned echo = 0;
    switch (sid) {
    case 0x10: case 0x11: case 0x27: case 0x3E: echo = 1; break;
    case 0x22: case 0x2E: case 0x2F: echo = 2; break;
    case 0x31: echo = 3; break;
    default: break;
    }
    if (d[0] <= echo || tx.data[0] <= echo) return Result::Invalid;
    for (unsigned i=0; i<echo; ++i) {
        const auto mask = (i==0 && (echo==1 || sid==0x31)) ? 0x7F : 0xFF;
        if ((tx.data[i+2] & mask) != d[i+2]) return Result::Ignore;
    }
    return Result::Positive;
}
}
