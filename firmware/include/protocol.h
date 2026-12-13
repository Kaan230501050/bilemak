/*
 * protocol.h — Çerçeveleme yardımcıları: COBS + CRC16 (bkz. PROTOCOL.md)
 *
 * Donanımdan bağımsız; PC tarafı da aynı kuralları uygulamalıdır.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mesaj tipleri */
enum {
    MSG_HELLO        = 0x01,
    MSG_SEGMENTS     = 0x10,
    MSG_STOP         = 0x20,
    MSG_RESUME       = 0x21,
    MSG_SET_POSITION = 0x22,
    MSG_PROBE_ARM    = 0x23,
    MSG_PROBE_DISARM = 0x24,
    MSG_SET_OUTPUTS  = 0x25,
    MSG_HEARTBEAT    = 0x26,

    MSG_INFO         = 0x81,
    MSG_STATUS       = 0x82,
};

#define FRAME_MAX        255u   /* kodlanmış çerçeve en fazla (0x00 hariç) */
#define PAYLOAD_MAX      240u   /* tip + veri + CRC en fazla              */
#define SEGMENTS_MAX     40u    /* bir SEGMENTS paketindeki en fazla segment */

uint16_t crc16_ccitt(const uint8_t *data, size_t len);

/* COBS kodla: out en az len + len/254 + 1 bayt olmalı. Dönüş: yazılan bayt
 * (sondaki 0x00 ayırıcı hariç). */
size_t cobs_encode(const uint8_t *in, size_t len, uint8_t *out);

/* COBS çöz. Hatalıysa 0 döner. */
size_t cobs_decode(const uint8_t *in, size_t len, uint8_t *out);

/* Little-endian okuma/yazma */
static inline void put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void put_u32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static inline uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

#ifdef __cplusplus
}
#endif

#endif
