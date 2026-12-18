#pragma once
#include "Diagnostic.h"

namespace lamp {
constexpr unsigned maxLevel = 101;
constexpr unsigned powerState = 2;
constexpr unsigned hardResetAvailable = 1; // Captured L_HU_State, bit 2
constexpr unsigned canId = 0x041;
constexpr int firstPort = 2;
constexpr int lastPort = 9;
constexpr int portCount = lastPort-firstPort+1;
struct CurrentRequest {
    uds::Frame key{uds::physical.request,8,{4,0x31,0x01,0xFA,0xCC}};
    uds::Frame first{uds::physical.request,8,{0x10,0x0D,0x31,0x01,0xFA,0xCC,0x0A,0}};
    uds::Frame last{uds::physical.request,8,{0x21}};
};
inline bool currentRequest(unsigned port,unsigned value,CurrentRequest& out) {
    if (port<firstPort || port>lastPort || value>255U) return false;
    out=CurrentRequest{};
    out.first.data[7]=static_cast<uint8_t>(port);
    out.last.data[1]=static_cast<uint8_t>(value);
    return true;
}

inline bool encode(unsigned level, uds::Frame& out) {
    if (level > maxLevel) return false;
    out = {canId, 8};
    out.data[0] = powerState | (hardResetAvailable << 2U);
    // HU_L_AutoBrightState_New, Intel, start bit 30, width 10.
    out.data[3] = static_cast<uint8_t>((level & 3U) << 6U);
    out.data[4] = static_cast<uint8_t>(level >> 2U);
    return true;
}
}
