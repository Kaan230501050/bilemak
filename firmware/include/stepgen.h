/*
 * stepgen.h — DDA tabanlı step üreteci
 *
 * Çalışma prensibi:
 *  - Üretici (control.c, bilgisayardan gelen paketlerle) her 1 ms için
 *    5 eksenin MUTLAK hedef konumunu (adım cinsinden) kuyruğa koyar.
 *  - TIM2 her 10 µs'de kesme üretir. Kesme, aktif segmentteki adımları
 *    segment içine zamana eşit yayarak üretir (eksen başına akümülatör).
 *  - Pulse 1 tick LOW (aktif), en az 1 tick HIGH kalır -> eksen başına
 *    en fazla 50 kHz.
 *  - Yön değişince o eksen 1 tick bekler (DIR kurulum süresi), sonra adım atar.
 *  - Aynı kesme girişleri (prob, switch, acil stop) okur ve filtreler. Prob
 *    "kurulu" iken değme olursa konum o tick'te yakalanır.
 */
#ifndef STEPGEN_H
#define STEPGEN_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t target[NAXES];   /* segment sonundaki mutlak konum (adım) */
} segment_t;

typedef struct {
    uint32_t underruns;      /* hareket halindeyken kuyruk boşaldı      */
    uint32_t isr_max_cycles; /* en uzun kesme süresi (CPU döngüsü)      */
    uint32_t segments_done;  /* işlenen toplam segment                  */
    bool     fault;          /* hız sınırı aşıldı -> durduruldu         */
    uint8_t  fault_axis;
    int32_t  fault_steps;    /* sınırı aşan segmentteki adım sayısı     */
} sg_stats_t;

void     sg_init(void);                 /* GPIO + TIM2 kurulumu, tick başlar */

/* Kuyruk (tek üretici: ana döngü, tek tüketici: ISR) */
bool     sg_push(const segment_t *seg); /* dolu ise false                   */
uint32_t sg_queue_level(void);          /* kuyruktaki segment sayısı        */
uint32_t sg_queue_free(void);

/* Kuyruktaki son segmentin hedefi ve hızı (adım/segment).
 * Kuyruğa eklenecek bir sonraki segment bu konumdan devam eder. */
void     sg_get_commanded(int32_t out[NAXES]);
void     sg_get_queued_velocity(int32_t out[NAXES]);

/* Şu an çalışan segmentin hızı (adım/segment, işaretli). Duruyorsa 0. */
void     sg_get_velocity(int32_t out[NAXES]);

/* Bekleyen segmentleri sil (çalışan segment tamamlanır). Sonrasında
 * sg_get_commanded() çalışan segmentin hedefini, sg_get_queued_velocity()
 * çalışan segmentin hızını verir; rampa buradan eklenir. */
void     sg_flush(void);

/* Konum sayaçlarını ayarla. Sadece makine dururken (sg_is_busy()==false). */
bool     sg_set_position(const int32_t p[NAXES]);

/* Durum */
bool     sg_is_busy(void);              /* segment işleniyor veya adım bekliyor */
void     sg_get_position(int32_t out[NAXES]); /* gerçekten atılan adımlar   */
void     sg_get_stats(sg_stats_t *out);
void     sg_clear_fault(void);          /* kuyruğu boşaltır, hatayı siler   */
void     sg_reset_isr_max(void);        /* kesme süresi ölçümünü sıfırla    */

/* Girişler: filtrelenmiş mantıksal bitler (config.h IN_*, 1 = aktif) */
uint32_t sg_inputs(void);

/* Prob ("değene kadar git").
 *  sg_probe_arm(): probu kurar. in_mask hangi giriş(ler)in izleneceği.
 *    on_release = false: giriş aktif olunca (değince) tetiklenir
 *    on_release = true : giriş pasif olunca (temas kesilince) tetiklenir
 *    Koşul zaten sağlanıyorsa kurmaz, PROBE_REJECTED olur ve false döner.
 *  Tetiklenince kesme o anki konumu kaydeder, durum PROBE_HIT olur ve bir
 *  kerelik olay bayrağı kalkar (sg_probe_take_event). Durdurmak control.c'nin işi. */
typedef enum {
    PROBE_OFF      = 0,
    PROBE_ARMED    = 1,
    PROBE_HIT      = 2,
    PROBE_REJECTED = 3,     /* kurulurken prob zaten tetik konumundaydı */
} probe_state_t;

bool          sg_probe_arm(uint32_t in_mask, bool on_release);
void          sg_probe_disarm(void);           /* ARMED -> OFF (diğerleri kalır) */
probe_state_t sg_probe_get(int32_t pos_out[NAXES]); /* yakalanan konum (HIT ise) */
bool          sg_probe_take_event(void);       /* tetiklendiyse bir kez true  */

/* Sadece birim testi / simülatör için: tek bir tick'i donanım olmadan
 * çalıştırır. in_raw: girişlerin ham hali (mantıksal bitler, 1 = aktif,
 * filtre öncesi). Dönüş: bu tick'te pulse verilen eksenler (bit maskesi).
 * dir_out: her eksenin o anki yönü (+1/-1). */
uint32_t sg_core_tick(uint32_t in_raw, int8_t dir_out[NAXES]);

#ifdef HOST_TEST
/* Bilgisayarda kesme süresi ölçülmez; testler değeri elle verir. */
void     sg_test_set_isr_max(uint32_t cycles);
#endif

#ifdef __cplusplus
}
#endif

#endif
