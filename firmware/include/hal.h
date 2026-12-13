/*
 * hal.h — control.c'nin dış dünyaya eriştiği birkaç fonksiyon
 *
 * Kartta main.cpp (Arduino) tarafından, bilgisayarda test için
 * bir simülatör tarafından sağlanabilir. Böylece control.c hiç değişmeden
 * hem kartta hem bilgisayarda çalışır.
 */
#ifndef HAL_H
#define HAL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

int      hal_serial_read(void);                          /* bayt yoksa -1 */
void     hal_serial_write(const uint8_t *data, size_t len);
uint32_t hal_millis(void);
void     hal_set_outputs(uint8_t bits);                  /* OUT_* bitleri, 1 = açık */

#ifdef __cplusplus
}
#endif

#endif
