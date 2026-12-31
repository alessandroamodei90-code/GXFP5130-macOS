// SPDX-License-Identifier: GPL-2.0-only
// Risveglio col tocco: il pin di interrupt del lettore, visto dal controller GPIO.
// Pad 0x0902000B = GPP_A11, controller GPI0 (INTC1055), community 0, gruppo 2, bit 11.
// Offset dal BIOS (tabella GPCL) e da VoodooGPIO TigerLake-LP; pin software 64 + 11 = 75.
// Solo logica sui registri: R fornisce rd(off) e wr(off, val), cosi' si prova anche fuori dal kernel.
#pragma once
#include <stdint.h>

namespace tocco {

enum : uint32_t {
    kGpioPhys   = 0xFD6E0000,   // community 0
    kGpioPin    = 75,           // numerazione VoodooGPIO
    kBit        = 1u << 11,
    kRevId      = 0x000,
    kPadBar     = 0x00C,
    kPadOwn     = 0x03C,        // 4 bit per pad
    kPadOwnMask = 0xFu << 12,
    kCfgLock    = 0x090,
    kHostOwn    = 0x0B8,
    kIntStatus  = 0x108,        // si azzera scrivendo 1
    kIntEnable  = 0x128,
    kPadCfg0    = 0xA50,        // 0x700 + (42 + 11) * 16
    kRegsLen    = 0xA60,

    kCfgRxState = 1u << 1,
    kCfgRxDis   = 1u << 9,
    kCfgMode    = 0xFu << 10,
    kCfgRouted  = 7u << 17,     // NMI, SMI, SCI
    kCfgInvert  = 1u << 23,
    kCfgEvent   = 3u << 25,     // 0 = livello
};

enum Check : uint32_t { Ok = 0, BadController, NotHost, NotGpio, Routed, Locked };
enum Arm : uint32_t { NotArmed = 0, Armed, AlreadyTouched, ArmFailed };

// Il pin e' davvero quello che pensiamo, ed e' nostro? Non scrive niente.
template <class R> Check check(R &r) {
    if ((r.rd(kPadBar) & 0xFFFF) != 0x700 || (r.rd(kRevId) >> 16) < 0x94 || r.rd(kRevId) == 0xFFFFFFFF) return BadController;
    if (r.rd(kPadOwn) & kPadOwnMask) return NotHost;
    uint32_t c = r.rd(kPadCfg0);
    if (c & (kCfgMode | kCfgRxDis)) return NotGpio;
    if (c & kCfgRouted) return Routed;
    if ((c & (kCfgInvert | kCfgEvent)) && (r.rd(kCfgLock) & kBit)) return Locked;
    return Ok;
}

template <class R> void disarm(R &r) {
    r.wr(kIntEnable, r.rd(kIntEnable) & ~kBit);
    r.wr(kIntStatus, kBit);
}

// Interrupt a livello, attivo alto (come dichiara il BIOS). Chiamata a driver gia' addormentati.
template <class R> Arm arm(R &r) {
    if (check(r) != Ok) return ArmFailed;
    uint32_t own = r.rd(kHostOwn);
    if (!(own & kBit)) {        // come VoodooGPIO: senza, lo stato dell'interrupt non si aggiorna
        r.wr(kHostOwn, own | kBit);
        if (!(r.rd(kHostOwn) & kBit)) return ArmFailed;
    }
    uint32_t c = r.rd(kPadCfg0);
    if (c & (kCfgInvert | kCfgEvent)) {
        r.wr(kPadCfg0, c & ~(kCfgInvert | kCfgEvent));
        c = r.rd(kPadCfg0);
        if (c & (kCfgInvert | kCfgEvent)) return ArmFailed;
    }
    if (c & kCfgRxState) return AlreadyTouched;
    r.wr(kIntStatus, kBit);
    r.wr(kIntEnable, r.rd(kIntEnable) | kBit);
    if (!(r.rd(kIntEnable) & kBit)) return ArmFailed;
    return Armed;
}

// Al risveglio: il dito ha acceso l'interrupt? Poi spegne tutto.
template <class R> bool collect(R &r) {
    bool t = (r.rd(kIntStatus) & kBit) != 0;
    disarm(r);
    return t;
}

} // namespace tocco
