/*
 * stepgen.c — DDA step üreteci (bkz. stepgen.h)
 */
#include "stepgen.h"
#ifndef HOST_TEST
#include "stm32f4xx.h"
/* Kritik bölge: ISR'nin aynı anda değiştirdiği değişkenleri tutarlı okumak için */
#define CRIT_ENTER()  NVIC_DisableIRQ(TIM2_IRQn)
#define CRIT_EXIT()   NVIC_EnableIRQ(TIM2_IRQn)
#define MEM_BARRIER() __DMB()
/* ISR_IN_RAM 1 ise kesme kodu RAM'e konur (bkz. config.h). Açılış kodu bu
 * bölümü .data ile birlikte flash'tan RAM'e kopyalar (linker script: .RamFunc). */
#if ISR_IN_RAM
#define RAMFUNC       __attribute__((section(".RamFunc")))
#else
#define RAMFUNC
#endif
#else
#define CRIT_ENTER()  ((void)0)
#define CRIT_EXIT()   ((void)0)
#define MEM_BARRIER() ((void)0)
#define RAMFUNC
#endif

/* ------------------------------------------------------------------ */
/* Segment kuyruğu (lock-free, tek üretici / tek tüketici)             */
/* ------------------------------------------------------------------ */
/* Segmentin kesmenin ihtiyaç duyduğu özeti. sg_push (ana döngü) önceden
 * hesaplar; böylece segment değişimi kesmede kısa sürer. */
typedef struct __attribute__((aligned(4))) {
    uint8_t steps[NAXES];   /* eksen başına adım sayısı (mutlak)            */
    uint8_t mask;           /* adımı olan eksenler                          */
    uint8_t neg;            /* negatif yönlü eksenler                       */
    uint8_t bad;            /* hız sınırını aşan eksen + 1 (0 = sorun yok)  */
} seg_info_t;

typedef struct {
    segment_t  seg;         /* segment sonundaki mutlak konum */
    seg_info_t info;
} q_entry_t;

static q_entry_t q_buf[SEG_QUEUE_LEN];
static volatile uint32_t q_head;   /* üretici yazar   */
static volatile uint32_t q_tail;   /* ISR yazar       */

#define Q_MASK (SEG_QUEUE_LEN - 1u)
_Static_assert((SEG_QUEUE_LEN & Q_MASK) == 0, "SEG_QUEUE_LEN 2'nin kuvveti olmali");

/* Üretici tarafının son eklediği hedef ve o segmentin hızı
 * (sadece ana döngü kullanır) */
static int32_t prod_last[NAXES];
static int32_t prod_vel[NAXES];

/* ------------------------------------------------------------------ */
/* ISR durumu                                                          */
/* ------------------------------------------------------------------ */
static int32_t  pos[NAXES];        /* atılmış adımlar (gerçek konum)        */
static segment_t cmd;              /* yüklenen son segmentin hedefi         */
static int32_t  pending[NAXES];    /* üretilmiş ama henüz atılmamış adım    */
static seg_info_t cur;             /* aktif segmentin özeti (mask = 0: yok) */
static uint32_t acc[NAXES];        /* DDA akümülatörü                       */
static uint32_t dir_neg;           /* DIR pininin yönü: bit i = 1, i. eksen negatif */
static uint32_t pend_mask;         /* pending[] sıfırdan farklı olan eksenler */
static uint32_t tick_in_seg;
static uint32_t last_pulse;        /* önceki tick'te pulse verilen eksenler */
static bool     seg_active;
static bool     last_seg_moving;

static volatile sg_stats_t stats;

/* Girişler */
static volatile uint32_t in_stable;      /* filtrelenmiş değer (1 = aktif)    */
static uint8_t  in_cnt[IN_COUNT];        /* farklı kalan tick sayısı          */
static bool     in_counting;             /* sayan bir giriş var mı            */

/* Prob */
static volatile uint8_t probe_state;     /* probe_state_t                     */
static uint32_t probe_mask;
static bool     probe_release;
static int32_t  probe_pos[NAXES];
static volatile bool probe_event;

/* ------------------------------------------------------------------ */
/* Çekirdek (donanımdan bağımsız)                                      */
/* ------------------------------------------------------------------ */
/* Hız sınırı aşan segment geldi: güvenli tarafta kal, dur. Sessizce kırpılmaz. */
__attribute__((noinline)) RAMFUNC static void segment_fault(const q_entry_t *e)
{
    uint32_t axis = e->info.bad - 1u;
    stats.fault = true;
    stats.fault_axis = (uint8_t)axis;
    stats.fault_steps = e->seg.target[axis] - cmd.target[axis];
    seg_active = false;
    last_seg_moving = false;
    cur.mask = 0;
    pend_mask = 0;
    for (int k = 0; k < NAXES; k++) pending[k] = 0;
}

RAMFUNC static void load_segment(void)
{
    if (stats.fault || q_tail == q_head) {
        if (seg_active && last_seg_moving)
            stats.underruns++;          /* hareket ortasında veri bitti */
        seg_active = false;
        last_seg_moving = false;
        cur.mask = 0;
        return;
    }

    const q_entry_t *e = &q_buf[q_tail & Q_MASK];
    if (e->info.bad) {
        segment_fault(e);
        return;
    }

    cur = e->info;
    cmd = e->seg;
    for (int i = 0; i < NAXES; i++)
        acc[i] = SEG_TICKS / 2u;        /* adımları segment içinde ortala */

    q_tail = q_tail + 1u;
    stats.segments_done++;
    seg_active = true;
    last_seg_moving = (cur.mask != 0);
    tick_in_seg = 0;
}

/* Ham girişi filtrele: bir bit INPUT_FILTER_TICKS tick boyunca kararlı
 * değerden farklı kalırsa yeni değer kabul edilir. */
__attribute__((noinline)) RAMFUNC static void filter_inputs(uint32_t raw)
{
    uint32_t diff = raw ^ in_stable;
    in_counting = false;
    for (uint32_t b = 0; b < IN_COUNT; b++) {
        uint32_t m = 1u << b;
        if (diff & m) {
            if (++in_cnt[b] >= INPUT_FILTER_TICKS) {
                in_stable ^= m;
                in_cnt[b] = 0;
            } else {
                in_counting = true;
            }
        } else {
            in_cnt[b] = 0;
        }
    }
}

/* Prob kuruluyken: koşul sağlandıysa konumu yakala */
__attribute__((noinline)) RAMFUNC static void check_probe(void)
{
    bool active = (in_stable & probe_mask) != 0;
    if (active != probe_release) {
        for (int i = 0; i < NAXES; i++) probe_pos[i] = pos[i];
        probe_state = PROBE_HIT;
        probe_event = true;
    }
}

/* Her tick: girişlerde değişiklik yoksa ve prob kurulu değilse çağrı yok */
__attribute__((always_inline)) static inline void inputs_tick(uint32_t raw)
{
    if ((raw ^ in_stable) != 0 || in_counting)
        filter_inputs(raw);
    if (probe_state == PROBE_ARMED)
        check_probe();
}

/* Yapılacak iş var mı? Segment yok, kuyruk boş, bekleyen adım yok ve önceki
 * tick'te pulse verilmediyse hiçbir pin değişmeyecek demektir. */
__attribute__((always_inline)) static inline bool core_idle(void)
{
    return !seg_active && q_tail == q_head && last_pulse == 0 && pend_mask == 0;
}

/* Bir tick'in hareket kısmı. Sadece adımı veya bekleyen adımı olan eksenler
 * işlenir (bit maskesi). Dönüş: bu tick'te pulse verilen eksenler. */
__attribute__((always_inline)) static inline uint32_t core_step(uint32_t in_raw)
{
    if (!seg_active)
        load_segment();

    uint32_t prev = last_pulse;
    uint32_t neg = dir_neg;
    uint32_t pend = pend_mask;
    uint32_t step_mask = 0;
    /* Yerel kopya: cur baytlardan oluşuyor, derleyici her yazımdan sonra
     * değişmiş olabileceğini varsayıp döngüde yeniden okurdu. */
    const uint32_t seg_m = cur.mask;
    const uint32_t seg_neg = cur.neg;

    for (uint32_t m = seg_m | pend; m != 0; m &= m - 1u) {
        uint32_t i = (uint32_t)__builtin_ctz(m);
        uint32_t bit = m & (0u - m);
        int32_t p = pending[i];

        /* DDA: adımı segmente eşit yay */
        if (seg_m & bit) {
            uint32_t a = acc[i] + cur.steps[i];
            if (a >= SEG_TICKS) {
                a -= SEG_TICKS;
                p += (seg_neg & bit) ? -1 : 1;
            }
            acc[i] = a;
        }

        if (p != 0) {
            uint32_t want_neg = (p < 0) ? bit : 0u;
            if ((neg & bit) != want_neg) {
                neg ^= bit;             /* DIR değişti: bu tick adım yok */
            } else if (!(prev & bit)) { /* pin HIGH süresini beklemiyorsa */
                step_mask |= bit;
                if (p < 0) { p++; pos[i]--; }
                else       { p--; pos[i]++; }
            }
        }
        pending[i] = p;
        pend = (p != 0) ? (pend | bit) : (pend & ~bit);
    }
    dir_neg = neg;
    last_pulse = step_mask;
    /* segment_fault pend_mask'i sıfırlar: load_segment'ten önce yaz */
    pend_mask = pend;

    if (seg_active && ++tick_in_seg >= SEG_TICKS)
        load_segment();                 /* bir sonraki tick için hazırla */

    inputs_tick(in_raw);
    return step_mask;
}

#ifdef HOST_TEST
uint32_t sg_core_tick(uint32_t in_raw, int8_t dir_out[NAXES])
{
    uint32_t step_mask = 0;
    if (core_idle())
        inputs_tick(in_raw);
    else
        step_mask = core_step(in_raw);
    for (int i = 0; i < NAXES; i++)
        dir_out[i] = (dir_neg & (1u << i)) ? -1 : 1;
    return step_mask;
}
#endif

/* ------------------------------------------------------------------ */
/* Kuyruk API                                                          */
/* ------------------------------------------------------------------ */
bool sg_push(const segment_t *seg)
{
    uint32_t h = q_head;
    if (h - q_tail >= SEG_QUEUE_LEN)
        return false;
    q_entry_t *e = &q_buf[h & Q_MASK];
    seg_info_t info = { .mask = 0, .neg = 0, .bad = 0 };
    for (int i = 0; i < NAXES; i++) {
        int32_t d = seg->target[i] - prod_last[i];
        uint32_t a = (uint32_t)(d < 0 ? -d : d);
        if (a > MAX_STEPS_PER_SEG && !info.bad)
            info.bad = (uint8_t)(i + 1);
        info.steps[i] = (uint8_t)a;
        if (a != 0) info.mask |= (uint8_t)(1u << i);
        if (d < 0)  info.neg  |= (uint8_t)(1u << i);
        prod_vel[i] = d;
        prod_last[i] = seg->target[i];
    }
    e->seg = *seg;
    e->info = info;
    MEM_BARRIER();                      /* veri yazılmadan head ilerlemesin */
    q_head = h + 1u;
    return true;
}

uint32_t sg_queue_level(void) { return q_head - q_tail; }
uint32_t sg_queue_free(void)  { return SEG_QUEUE_LEN - (q_head - q_tail); }

void sg_get_commanded(int32_t out[NAXES])
{
    for (int i = 0; i < NAXES; i++)
        out[i] = prod_last[i];
}

void sg_get_queued_velocity(int32_t out[NAXES])
{
    for (int i = 0; i < NAXES; i++)
        out[i] = prod_vel[i];
}

/* Aktif segmentin i. eksen hızı. Sadece kritik bölgede çağır. */
static int32_t cur_velocity(int i)
{
    if (!seg_active)
        return 0;
    int32_t v = cur.steps[i];
    return (cur.neg & (1u << i)) ? -v : v;
}

void sg_get_velocity(int32_t out[NAXES])
{
    CRIT_ENTER();
    for (int i = 0; i < NAXES; i++)
        out[i] = cur_velocity(i);
    CRIT_EXIT();
}

void sg_flush(void)
{
    CRIT_ENTER();
    q_head = q_tail;                    /* bekleyenleri at (ISR şu an kullanmıyor) */
    for (int i = 0; i < NAXES; i++) {
        prod_last[i] = cmd.target[i];   /* çalışan segmentin hedefi */
        prod_vel[i] = cur_velocity(i);
    }
    CRIT_EXIT();
}

bool sg_set_position(const int32_t p[NAXES])
{
    bool ok = false;
    CRIT_ENTER();
    bool busy = seg_active || (q_head != q_tail);
    for (int i = 0; i < NAXES; i++) busy |= (pending[i] != 0);
    if (!busy) {
        for (int i = 0; i < NAXES; i++) {
            pos[i] = cmd.target[i] = prod_last[i] = p[i];
            prod_vel[i] = 0;
        }
        ok = true;
    }
    CRIT_EXIT();
    return ok;
}

bool sg_is_busy(void)
{
    CRIT_ENTER();
    bool busy = seg_active || (q_head != q_tail);
    for (int i = 0; i < NAXES; i++) busy |= (pending[i] != 0);
    CRIT_EXIT();
    return busy;
}

void sg_get_position(int32_t out[NAXES])
{
    CRIT_ENTER();                       /* 5 değer tutarlı okunsun */
    for (int i = 0; i < NAXES; i++) out[i] = pos[i];
    CRIT_EXIT();
}

void sg_get_stats(sg_stats_t *out)
{
    CRIT_ENTER();
    *out = *(const sg_stats_t *)&stats;
    CRIT_EXIT();
}

void sg_clear_fault(void)
{
    CRIT_ENTER();
    q_tail = q_head;                    /* kuyruğu boşalt */
    for (int i = 0; i < NAXES; i++) {
        pending[i] = 0;
        cmd.target[i] = pos[i];         /* bundan sonrası gerçek konumdan devam */
        prod_last[i] = pos[i];
        prod_vel[i] = 0;
    }
    seg_active = false;
    last_seg_moving = false;
    cur.mask = 0;
    pend_mask = 0;
    stats.fault = false;
    stats.underruns = 0;
    stats.isr_max_cycles = 0;
    CRIT_EXIT();
}

void sg_reset_isr_max(void)
{
    CRIT_ENTER();
    stats.isr_max_cycles = 0;
    CRIT_EXIT();
}

#ifdef HOST_TEST
void sg_test_set_isr_max(uint32_t cycles) { stats.isr_max_cycles = cycles; }
#endif

/* ------------------------------------------------------------------ */
/* Girişler ve prob API                                                */
/* ------------------------------------------------------------------ */
uint32_t sg_inputs(void) { return in_stable; }

bool sg_probe_arm(uint32_t in_mask, bool on_release)
{
    bool ok;
    CRIT_ENTER();
    bool active = (in_stable & in_mask) != 0;
    probe_event = false;
    if (in_mask == 0 || active != on_release) {
        probe_state = PROBE_REJECTED;   /* zaten değiyor (veya geçersiz giriş) */
        ok = false;
    } else {
        probe_mask = in_mask;
        probe_release = on_release;
        probe_state = PROBE_ARMED;
        ok = true;
    }
    CRIT_EXIT();
    return ok;
}

void sg_probe_disarm(void)
{
    CRIT_ENTER();
    if (probe_state == PROBE_ARMED)
        probe_state = PROBE_OFF;
    CRIT_EXIT();
}

probe_state_t sg_probe_get(int32_t pos_out[NAXES])
{
    CRIT_ENTER();
    probe_state_t st = (probe_state_t)probe_state;
    for (int i = 0; i < NAXES; i++) pos_out[i] = probe_pos[i];
    CRIT_EXIT();
    return st;
}

bool sg_probe_take_event(void)
{
    CRIT_ENTER();
    bool e = probe_event;
    probe_event = false;
    CRIT_EXIT();
    return e;
}

/* ------------------------------------------------------------------ */
/* Donanım kısmı                                                       */
/* ------------------------------------------------------------------ */
#ifndef HOST_TEST

static uint32_t dir_active_mask;   /* DIR pini "aktif" olan eksenler */

/* GPIOB'yi tek seferde oku, mantıksal bitlere çevir (1 = aktif) */
RAMFUNC static inline uint32_t read_inputs(void)
{
    uint32_t low = ~IN_PORT->IDR;       /* LOW = aktif */
    return IN_FROM_LOW(low) ^ (INPUT_INVERT_MASK & ~IN_BUTTON);
}

#if OUTPUT_COMMON_ANODE
/* aktif = LOW: BSRR üst yarısı (reset) */
#define PINS_ACTIVE(m)   ((uint32_t)(m) << 16)
#define PINS_INACTIVE(m) ((uint32_t)(m))
#else
#define PINS_ACTIVE(m)   ((uint32_t)(m))
#define PINS_INACTIVE(m) ((uint32_t)(m) << 16)
#endif

RAMFUNC void TIM2_IRQHandler(void)
{
    uint32_t t0 = DWT->CYCCNT;
    TIM2->SR = ~TIM_SR_UIF;
    GPIOA->BSRR = (1u << DEBUG_PIN);

    uint32_t in_raw = read_inputs();
    if (core_idle()) {
        /* Boşta: pin yazmaya gerek yok, sadece girişler izlenir */
        inputs_tick(in_raw);
        goto done;
    }

    uint32_t prev_pulse = last_pulse;
    uint32_t step_mask = core_step(in_raw);

    /* Yeni DIR seviyeleri. Negatif yön = aktif (invert maskesiyle çevrilir). */
    uint32_t new_dir_active = dir_neg ^ DIR_INVERT_MASK;
    uint32_t dir_changed = new_dir_active ^ dir_active_mask;
    dir_active_mask = new_dir_active;

    uint32_t bsrr = PINS_INACTIVE(prev_pulse << STEP_SHIFT)          /* pulse bitir */
                  | PINS_ACTIVE(step_mask << STEP_SHIFT)             /* yeni pulse */
                  | PINS_ACTIVE((dir_changed & new_dir_active) << DIR_SHIFT)
                  | PINS_INACTIVE((dir_changed & ~new_dir_active) << DIR_SHIFT);
    STEP_PORT->BSRR = bsrr;             /* tüm pinler tek yazımda */
done:
    GPIOA->BSRR = (1u << DEBUG_PIN) << 16;
    uint32_t dt = DWT->CYCCNT - t0;
    if (dt > stats.isr_max_cycles)
        stats.isr_max_cycles = dt;
}

void sg_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    (void)RCC->AHB1ENR;

    /* Girişler: GPIOB, giriş modu + dahili pull-up */
    for (uint32_t pin = 0; pin < 16; pin++) {
        if (!(IN_GPIO_MASK & (1u << pin))) continue;
        IN_PORT->MODER &= ~(3u << (pin * 2));
        IN_PORT->PUPDR = (IN_PORT->PUPDR & ~(3u << (pin * 2))) | (1u << (pin * 2));
    }

    /* Önce pasif seviyeyi yaz, sonra çıkış yap: açılışta yanlış pulse olmasın */
    const uint32_t pins = STEP_MASK_ALL | DIR_MASK_ALL;
    STEP_PORT->BSRR = PINS_INACTIVE(pins);
    dir_active_mask = DIR_INVERT_MASK;  /* dir_neg = 0 -> "pozitif" kabul */
    STEP_PORT->BSRR = PINS_ACTIVE((DIR_INVERT_MASK & 0x1Fu) << DIR_SHIFT);

    for (uint32_t pin = 0; pin < 16; pin++) {
        if (!(pins & (1u << pin))) continue;
        STEP_PORT->MODER   = (STEP_PORT->MODER & ~(3u << (pin * 2))) | (1u << (pin * 2));
        STEP_PORT->OSPEEDR |= (3u << (pin * 2));
        STEP_PORT->PUPDR  &= ~(3u << (pin * 2));
#if OUTPUT_COMMON_ANODE
        STEP_PORT->OTYPER |= (1u << pin);   /* open-drain */
#else
        STEP_PORT->OTYPER &= ~(1u << pin);  /* push-pull  */
#endif
    }

    /* PA7 debug pini: push-pull çıkış */
    GPIOA->BSRR = (1u << DEBUG_PIN) << 16;
    GPIOA->MODER = (GPIOA->MODER & ~(3u << (DEBUG_PIN * 2))) | (1u << (DEBUG_PIN * 2));
    GPIOA->OSPEEDR |= (3u << (DEBUG_PIN * 2));

    /* DWT döngü sayacı: kesme süresini ölçmek için */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* TIM2 saati: APB1 bölücüsü 1 değilse timer saati APB1 x 2 olur.
     * Nucleo-F401RE'de: 84 MHz / 2 = 42 MHz APB1 -> timer 84 MHz. */
    uint32_t hclk = SystemCoreClock;
    uint32_t ppre1 = (RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos;
    uint32_t apb1_div = (ppre1 < 4u) ? 1u : (1u << (ppre1 - 3u));
    uint32_t tim_clk = (apb1_div == 1u) ? hclk : (hclk / apb1_div) * 2u;

    /* TIM2: 84 MHz / 840 = 100 kHz */
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;
    TIM2->CR1 = 0;
    TIM2->PSC = 0;
    TIM2->ARR = tim_clk / TICK_HZ - 1u;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->SR = 0;
    TIM2->DIER = TIM_DIER_UIE;
    NVIC_SetPriority(TIM2_IRQn, 0);     /* en yüksek öncelik */
    NVIC_EnableIRQ(TIM2_IRQn);
    TIM2->CR1 = TIM_CR1_CEN;
}

#else /* HOST_TEST */

void sg_init(void) { }

#endif
