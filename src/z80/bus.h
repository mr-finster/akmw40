#pragma once
#include <cstdint>

struct ZBus {
    const uint8_t* rpage[64];
    uint8_t* wpage[64];
    void (*wslow)(uint16_t a, uint8_t v);
    uint8_t (*in)(uint16_t port);
    void (*out)(uint16_t port, uint8_t v);
};
extern ZBus zbus;

inline uint8_t rd8(uint16_t a) { return zbus.rpage[a >> 10][a & 0x3ff]; }
inline void wr8(uint16_t a, uint8_t v) {
    uint8_t* p = zbus.wpage[a >> 10];
    if (p) p[a & 0x3ff] = v;
    else zbus.wslow(a, v);
}
inline uint16_t rd16(uint16_t a) { return rd8(a) | (rd8(uint16_t(a + 1)) << 8); }
inline void wr16(uint16_t a, uint16_t v) { wr8(a, uint8_t(v)); wr8(uint16_t(a + 1), uint8_t(v >> 8)); }
inline uint8_t port_in(uint16_t port) { return zbus.in(port); }
inline void port_out(uint16_t port, uint8_t v) { zbus.out(port, v); }
