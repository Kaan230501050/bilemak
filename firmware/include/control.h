/*
 * control.h — Makinenin durum yönetimi ve bilgisayarla haberleşme
 *
 * Bilgisayardan gelen paketleri okur, segmentleri step üretecine verir,
 * güvenli duruşları yönetir ve düzenli olarak durum bildirir.
 * Ayrıntılar: PROTOCOL.md
 */
#ifndef CONTROL_H
#define CONTROL_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ST_IDLE     = 0,    /* duruyor, segment bekliyor          */
    ST_RUN      = 1,    /* segment işleniyor                  */
    ST_STOPPING = 2,    /* rampalı duruş sürüyor              */
    ST_HOLD     = 3,    /* STOP sonrası durdu, RESUME bekliyor */
    ST_FAULT    = 4,    /* hata sonrası durdu, RESUME bekliyor */
} ctl_state_t;

typedef enum {
    FAULT_NONE      = 0,
    FAULT_OVERSPEED = 1,
    FAULT_SEQ       = 2,
    FAULT_OVERFLOW  = 3,
    FAULT_LINK_LOST = 4,
    FAULT_ESTOP     = 5,
} ctl_fault_t;

void        ctl_init(void);
void        ctl_poll(void);              /* ana döngüde sürekli çağır      */
void        ctl_request_stop(void);      /* kart butonu: rampalı dur, HOLD */
void        ctl_set_button(bool down);   /* mavi buton durumu (STATUS'ta gösterilir) */
ctl_state_t ctl_state(void);
ctl_fault_t ctl_fault(void);

#ifdef __cplusplus
}
#endif

#endif
