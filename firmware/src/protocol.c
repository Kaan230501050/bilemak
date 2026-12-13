/*
 * protocol.c — COBS ve CRC16 (bkz. protocol.h, PROTOCOL.md)
 */
#include "protocol.h"

uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

/*
 * COBS: veriyi 0x00 içermeyecek şekilde kodlar. Her blok, bir sonraki
 * 0x00'a kadar olan uzaklığı tutan bir "kod" baytıyla başlar.
 */
size_t cobs_encode(const uint8_t *in, size_t len, uint8_t *out)
{
    size_t r = 0, w = 1, code_pos = 0;
    uint8_t code = 1;

    while (r < len) {
        if (in[r] == 0) {
            out[code_pos] = code;
            code_pos = w++;
            code = 1;
        } else {
            out[w++] = in[r];
            if (++code == 0xFF) {
                out[code_pos] = code;
                code_pos = w++;
                code = 1;
            }
        }
        r++;
    }
    out[code_pos] = code;
    return w;
}

size_t cobs_decode(const uint8_t *in, size_t len, uint8_t *out)
{
    size_t r = 0, w = 0;

    while (r < len) {
        uint8_t code = in[r++];
        if (code == 0)
            return 0;                       /* kodlanmış veride 0 olamaz */
        for (uint8_t i = 1; i < code; i++) {
            if (r >= len)
                return 0;                   /* blok yarım kalmış */
            out[w++] = in[r++];
        }
        if (code != 0xFF && r < len)
            out[w++] = 0;
    }
    return w;
}
