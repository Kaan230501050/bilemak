/*
 * control.c — Durum yönetimi ve haberleşme (bkz. control.h, PROTOCOL.md)
 */
#include <string.h>
#include "control.h"
#include "config.h"
#include "hal.h"
#include "protocol.h"
#include "stepgen.h"

/* ------------------------------------------------------------------ */
/* Durum                                                               */
/* ------------------------------------------------------------------ */
static ctl_state_t state = ST_IDLE;
static ctl_state_t stop_target;          /* duruş bitince geçilecek durum */
static ctl_fault_t fault = FAULT_NONE;

static uint8_t  next_seq;
static uint32_t rx_total;                /* kabul edilen toplam segment */
static uint16_t rx_errors;               /* bozuk çerçeve               */
static uint16_t dropped;                 /* yok sayılan segment paketi  */
static bool     button_down;
static uint8_t  outputs;                 /* OUT_* bitleri, 1 = açık     */

static uint32_t last_rx_ms;
static uint32_t last_status_ms;

/* Gelen çerçeve tamponu */
static uint8_t  rx_buf[FRAME_MAX + 1];
static size_t   rx_len;
static bool     rx_overflow;

/* ------------------------------------------------------------------ */
/* Gönderme                                                            */
/* ------------------------------------------------------------------ */
static void send_frame(uint8_t type, const uint8_t *data, size_t len)
{
    uint8_t raw[PAYLOAD_MAX];
    uint8_t enc[FRAME_MAX + 2];

    if (len + 3 > sizeof(raw))
        return;
    raw[0] = type;
    if (len) memcpy(&raw[1], data, len);
    put_u16(&raw[1 + len], crc16_ccitt(raw, 1 + len));

    size_t n = cobs_encode(raw, len + 3, enc);
    enc[n++] = 0x00;                     /* çerçeve sonu */
    hal_serial_write(enc, n);
}

static void send_info(void)
{
    uint8_t d[8];
    d[0] = PROTO_VERSION;
    d[1] = FW_VERSION;
    d[2] = NAXES;
    d[3] = MAX_STEPS_PER_SEG;
    put_u16(&d[4], SEG_QUEUE_LEN);
    put_u16(&d[6], (uint16_t)(SEG_TICKS * 1000000u / TICK_HZ));
    send_frame(MSG_INFO, d, sizeof(d));
}

static void send_status(void)
{
    int32_t pos[NAXES], end[NAXES], ppos[NAXES];
    sg_stats_t st;
    sg_get_position(pos);
    sg_get_commanded(end);
    sg_get_stats(&st);
    probe_state_t probe = sg_probe_get(ppos);
    uint16_t inputs = (uint16_t)(sg_inputs() & ~IN_BUTTON);
    if (button_down) inputs |= IN_BUTTON;

    uint8_t d[81];
    uint8_t *p = d;
    *p++ = (uint8_t)state;
    *p++ = (uint8_t)fault;
    put_u16(p, (uint16_t)sg_queue_level()); p += 2;
    put_u32(p, rx_total);                   p += 4;
    *p++ = next_seq;
    put_u16(p, inputs);                     p += 2;
    *p++ = (uint8_t)probe;
    *p++ = outputs;
    for (int i = 0; i < NAXES; i++) { put_u32(p, (uint32_t)pos[i]); p += 4; }
    for (int i = 0; i < NAXES; i++) { put_u32(p, (uint32_t)end[i]); p += 4; }
    for (int i = 0; i < NAXES; i++) { put_u32(p, (uint32_t)ppos[i]); p += 4; }
    put_u16(p, (uint16_t)(st.underruns > 0xFFFF ? 0xFFFF : st.underruns)); p += 2;
    put_u16(p, rx_errors);                  p += 2;
    put_u16(p, dropped);                    p += 2;
    put_u16(p, (uint16_t)(st.isr_max_cycles > 0xFFFF ? 0xFFFF : st.isr_max_cycles)); p += 2;
    send_frame(MSG_STATUS, d, (size_t)(p - d));
}

/* ------------------------------------------------------------------ */
/* Güvenli duruş                                                       */
/* ------------------------------------------------------------------ */

static void set_outputs(uint8_t bits)
{
    outputs = bits;
    hal_set_outputs(bits);
}

static void outputs_off(void)
{
    if (outputs != 0)
        set_outputs(0);
}

/* Kuyruğun sonuna, son segmentin hızından sıfıra inen bir rampa ekler.
 * Tüm eksenler aynı oranda yavaşlar, yani hareketin yönü bozulmaz.
 * decel: her ms'de hız kaç adım/ms azalır. */
static void append_stop_ramp(float decel)
{
    int32_t p0[NAXES], v0[NAXES];
    sg_get_commanded(p0);
    sg_get_queued_velocity(v0);

    int32_t vmax = 0;
    for (int i = 0; i < NAXES; i++) {
        int32_t a = v0[i] < 0 ? -v0[i] : v0[i];
        if (a > vmax) vmax = a;
    }
    if (vmax == 0)
        return;

    uint32_t n = (uint32_t)((float)vmax / decel + 0.999f);
    if (n < 1) n = 1;

    /* k. segmentteki hız v0 * (n - k) / n. Konum, bu hızların toplamından
     * doğrudan hesaplanır, böylece yuvarlama hatası birikmez. */
    segment_t s;
    for (uint32_t k = 1; k <= n; k++) {
        float sum = ((float)k * (float)n - (float)k * (float)(k + 1) * 0.5f) / (float)n;
        for (int i = 0; i < NAXES; i++) {
            float x = (float)v0[i] * sum;
            s.target[i] = p0[i] + (int32_t)(x >= 0 ? x + 0.5f : x - 0.5f);
        }
        if (!sg_push(&s))
            break;
    }
}

static void begin_stop(ctl_state_t target, ctl_fault_t why, bool flush, float decel)
{
    if (state == ST_STOPPING || state == ST_HOLD || state == ST_FAULT)
        return;
    sg_probe_disarm();                   /* kurulu prob kalmasın (HIT ise korunur) */
    if (flush)
        sg_flush();
    append_stop_ramp(decel);
    fault = why;
    stop_target = target;
    state = ST_STOPPING;
}

void ctl_request_stop(void)
{
    outputs_off();
    begin_stop(ST_HOLD, FAULT_NONE, true, STOP_DECEL);
}

static bool estop_active(void) { return (sg_inputs() & IN_ESTOP) != 0; }

/* Hangi durumda olursa olsun FAULT'a geç */
static void force_fault(ctl_fault_t why)
{
    if (state == ST_STOPPING) {
        stop_target = ST_FAULT;
        fault = why;
    } else if (state == ST_HOLD) {
        state = ST_FAULT;
        fault = why;
    } else if (state != ST_FAULT) {
        begin_stop(ST_FAULT, why, true, STOP_DECEL);
    }
}

/* ------------------------------------------------------------------ */
/* Gelen mesajlar                                                      */
/* ------------------------------------------------------------------ */
static void on_segments(const uint8_t *d, size_t len)
{
    if (state != ST_IDLE && state != ST_RUN) {
        dropped++;
        return;
    }
    if (len < 2) { rx_errors++; return; }

    uint8_t seq = d[0];
    uint8_t n = d[1];
    if (n == 0 || n > SEGMENTS_MAX || len != 2u + 5u * n) { rx_errors++; return; }

    if (seq != next_seq) {
        begin_stop(ST_FAULT, FAULT_SEQ, true, STOP_DECEL);
        return;
    }
    const int8_t *delta = (const int8_t *)&d[2];
    for (size_t i = 0; i < 5u * n; i++) {
        int v = delta[i];
        if (v > (int)MAX_STEPS_PER_SEG || v < -(int)MAX_STEPS_PER_SEG) {
            begin_stop(ST_FAULT, FAULT_OVERSPEED, true, STOP_DECEL);
            return;
        }
    }
    if (sg_queue_free() < n) {
        begin_stop(ST_FAULT, FAULT_OVERFLOW, true, STOP_DECEL);
        return;
    }

    segment_t s;
    sg_get_commanded(s.target);
    for (uint8_t k = 0; k < n; k++) {
        for (int i = 0; i < NAXES; i++)
            s.target[i] += delta[k * 5 + i];
        sg_push(&s);
    }
    next_seq = (uint8_t)(seq + 1);
    rx_total += n;
    state = ST_RUN;
}

static void on_frame(const uint8_t *f, size_t len)
{
    if (len < 3 || get_u16(&f[len - 2]) != crc16_ccitt(f, len - 2)) {
        rx_errors++;
        return;
    }
    last_rx_ms = hal_millis();

    uint8_t type = f[0];
    const uint8_t *d = &f[1];
    size_t dlen = len - 3;

    switch (type) {
    case MSG_HELLO:
        sg_reset_isr_max();              /* RESET'e basmadan yeni ölçüm */
        send_info();
        break;

    case MSG_SEGMENTS:
        on_segments(d, dlen);
        break;

    case MSG_STOP:
        ctl_request_stop();
        break;

    case MSG_SET_OUTPUTS:
        /* Kapatma her zaman geçerli. Açma, acil stop veya FAULT / duruş
         * sırasında reddedilir (PC sonucu STATUS.outputs'tan okur). */
        if (dlen == 1) {
            uint8_t bits = d[0] & (OUT_SPINDLE | OUT_COOLANT);
            if (estop_active() || (state != ST_IDLE && state != ST_RUN))
                bits &= outputs;
            set_outputs(bits);
        }
        break;

    case MSG_HEARTBEAT:
        break;                           /* last_rx_ms yukarıda güncellendi */

    case MSG_RESUME:
        /* Acil stop basılıyken çıkılmaz */
        if (dlen == 1 && state != ST_RUN && state != ST_STOPPING && !sg_is_busy() && !estop_active()) {
            sg_stats_t st;
            sg_get_stats(&st);
            if (st.fault)
                sg_clear_fault();
            fault = FAULT_NONE;
            next_seq = d[0];
            state = ST_IDLE;
        }
        break;

    case MSG_SET_POSITION:
        if (dlen == 4u * NAXES && state != ST_RUN && state != ST_STOPPING) {
            int32_t p[NAXES];
            for (int i = 0; i < NAXES; i++)
                p[i] = (int32_t)get_u32(&d[4 * i]);
            sg_set_position(p);
        }
        break;

    case MSG_PROBE_ARM:
        /* Sadece dururken kurulur; PC sonucu STATUS.probe alanından okur */
        /* Giriş numarası = STATUS.inputs bit numarası: 1-3 prob, 4-7 home X/Y/Z/C */
        if (dlen == 2 && state == ST_IDLE && !sg_is_busy() && d[0] >= 1 && d[0] <= 7)
            sg_probe_arm(1u << d[0], (d[1] & 0x01u) != 0);
        break;

    case MSG_PROBE_DISARM:
        sg_probe_disarm();
        break;

    default:
        rx_errors++;
        break;
    }
}

static void read_serial(void)
{
    int c;
    /* Bir seferde en fazla 512 bayt: ana döngü takılmasın */
    for (int budget = 512; budget > 0 && (c = hal_serial_read()) >= 0; budget--) {
        if (c == 0x00) {
            if (!rx_overflow && rx_len > 0) {
                uint8_t dec[FRAME_MAX];
                size_t n = cobs_decode(rx_buf, rx_len, dec);
                if (n > 0)
                    on_frame(dec, n);
                else
                    rx_errors++;
            } else if (rx_overflow) {
                rx_errors++;
            }
            rx_len = 0;
            rx_overflow = false;
        } else if (rx_len < FRAME_MAX) {
            rx_buf[rx_len++] = (uint8_t)c;
        } else {
            rx_overflow = true;          /* çok uzun: sonraki 0x00'a kadar at */
        }
    }
}

/* ------------------------------------------------------------------ */
/* Ana döngü                                                           */
/* ------------------------------------------------------------------ */
void ctl_init(void)
{
    state = ST_IDLE;
    fault = FAULT_NONE;
    next_seq = 0;
    rx_total = 0;
    set_outputs(0);
    last_rx_ms = last_status_ms = hal_millis();
}

void ctl_poll(void)
{
    read_serial();

    uint32_t now = hal_millis();
    sg_stats_t st;
    sg_get_stats(&st);

    /* Kesme içinde hız sınırı aşıldıysa (normalde paket kontrolü bunu
     * önler) step üreteci zaten durdu; durumu bildir. */
    if (st.fault && state != ST_FAULT) {
        fault = FAULT_OVERSPEED;
        state = ST_FAULT;
    }

    /* Acil stop: rampayla dur, FAULT. Zaten durmuşsa (HOLD) doğrudan FAULT. */
    if (estop_active())
        force_fault(FAULT_ESTOP);

    /* Taş veya su açıkken PC sustu: PC çökmüş olabilir */
    if (outputs != 0 && (now - last_rx_ms) > HEARTBEAT_TIMEOUT_MS)
        force_fault(FAULT_LINK_LOST);

    /* Prob değdi (konumu kesme yakaladı): sert rampayla dur, HOLD.
     * PC sonucu okuyup RESUME ile kendisi devam eder. */
    if (sg_probe_take_event())
        begin_stop(ST_HOLD, FAULT_NONE, true, PROBE_DECEL);

    switch (state) {
    case ST_IDLE:
    case ST_RUN: {
        bool busy = sg_is_busy();
        state = busy ? ST_RUN : ST_IDLE;

        /* Bağlantı kaybı: hareket sürerken kuyruk bitmek üzere ve PC
         * susmuşsa, kuyruk boşalmadan sonuna rampa ekle. PC her hareketi
         * hızı sıfır olan bir segmentle bitirir, bu yüzden normal duruşta
         * bu koşul oluşmaz. */
        uint32_t level = sg_queue_level();
        if (busy && level > 0 && level <= LINK_LOW_WATER && (now - last_rx_ms) > LINK_TIMEOUT_MS) {
            int32_t v[NAXES];
            sg_get_queued_velocity(v);
            bool moving = false;
            for (int i = 0; i < NAXES; i++) moving |= (v[i] != 0);
            if (moving)
                begin_stop(ST_FAULT, FAULT_LINK_LOST, false, STOP_DECEL);
        }
        break;
    }
    case ST_STOPPING:
        if (!sg_is_busy())
            state = stop_target;
        break;
    case ST_HOLD:
    case ST_FAULT:
        break;
    }

    /* Taş ve su: acil stop veya FAULT'ta (veya FAULT'a giderken) kart kapatır */
    if (estop_active() || state == ST_FAULT || (state == ST_STOPPING && stop_target == ST_FAULT))
        outputs_off();

    if (now - last_status_ms >= STATUS_PERIOD_MS) {
        last_status_ms = now;
        send_status();
    }
}

void ctl_set_button(bool down) { button_down = down; }
ctl_state_t ctl_state(void) { return state; }
ctl_fault_t ctl_fault(void) { return fault; }
