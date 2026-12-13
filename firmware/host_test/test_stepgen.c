/*
 * test_stepgen.c — DDA çekirdeğini bilgisayarda test eder (donanım gerekmez)
 *
 *   cc -O2 -DHOST_TEST -Iinclude host_test/test_stepgen.c src/stepgen.c -o test_stepgen && ./test_stepgen
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "stepgen.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("HATA: " __VA_ARGS__); printf("\n"); } } while (0)

static int32_t pos[NAXES];
static int8_t  last_dir[NAXES];
static uint32_t last_mask;
static uint64_t tick;
static int win_steps[NAXES];   /* son 1 ms'deki adım */
static int max_win[NAXES];
static uint32_t in_raw;        /* testin verdiği ham giriş bitleri */
static int probe_axis = -1;    /* >=0 ise: bu eksen probe_at'e varınca Prob1 aktif */
static int32_t probe_at;

static void run_tick(void)
{
    int8_t dir[NAXES];
    uint32_t raw = in_raw;
    if (probe_axis >= 0 && pos[probe_axis] >= probe_at)
        raw |= IN_PROBE1;
    uint32_t m = sg_core_tick(raw, dir);
    for (int i = 0; i < NAXES; i++) {
        bool stepped = m & (1u << i);
        if (stepped) {
            CHECK(!(last_mask & (1u << i)), "eksen %d art arda iki tick pulse (tick %llu)", i, (unsigned long long)tick);
            CHECK(dir[i] == last_dir[i], "eksen %d DIR degistigi tick'te pulse (tick %llu)", i, (unsigned long long)tick);
            pos[i] += dir[i];
            win_steps[i]++;
        }
        last_dir[i] = dir[i];
    }
    last_mask = m;
    tick++;
    if (tick % SEG_TICKS == 0)
        for (int i = 0; i < NAXES; i++) {
            if (win_steps[i] > max_win[i]) max_win[i] = win_steps[i];
            win_steps[i] = 0;
        }
}

int main(void)
{
    sg_init();
    sg_stats_t st;
    for (int i = 0; i < NAXES; i++) last_dir[i] = 1;

    /* ---- Test 1: ileri-geri trapez hareket, 6 kez ---- */
    {
        /* X: 3200 adım, A: 6400 adım; hız 0'dan 8 adım/ms'ye çıkıp iner */
        const int32_t dist[NAXES] = {3200, 3200, 1600, 6400, 800};
        int32_t base[NAXES];
        sg_get_commanded(base);
        for (int rep = 0; rep < 6; rep++) {
            int sign = (rep % 2 == 0) ? 1 : -1;
            /* trapez: s(k) = toplam yolun oranı */
            const int N = 1200;
            for (int k = 1; k <= N; k++) {
                double t = (double)k / N, f;
                f = 0.5 * (1.0 - cos(3.14159265358979 * t));   /* yumuşak profil */
                segment_t sg;
                for (int i = 0; i < NAXES; i++) {
                    double from = base[i] + (sign > 0 ? 0 : dist[i]);
                    sg.target[i] = (int32_t)llround(from + sign * f * dist[i]);
                }
                while (!sg_push(&sg))
                    for (unsigned t2 = 0; t2 < SEG_TICKS; t2++) run_tick();
            }
        }
        while (sg_is_busy()) run_tick();
        int32_t hw[NAXES], cmd[NAXES];
        sg_get_position(hw);
        sg_get_commanded(cmd);
        sg_get_stats(&st);
        printf("Test 1: 6 ileri-geri hareket, %.1f s simulasyon\n", tick / (double)TICK_HZ);
        for (int i = 0; i < NAXES; i++) {
            printf("  %c: sayilan=%d isr=%d hedef=%d  max %d adim/ms\n", AXIS_NAMES[i], pos[i], hw[i], cmd[i], max_win[i]);
            CHECK(pos[i] == base[i] && hw[i] == base[i], "eksen %c baslangica donmedi", AXIS_NAMES[i]);
            CHECK(max_win[i] <= (int)MAX_STEPS_PER_SEG, "eksen %c hiz siniri asildi", AXIS_NAMES[i]);
        }
        CHECK(st.underruns == 0, "underrun=%u", st.underruns);
        CHECK(!st.fault, "beklenmeyen hata");
    }

    /* ---- Test 2: senkronizasyon — her segment sonunda hata <= 1 adım ---- */
    {
        enum { N = 2000 };
        static segment_t segs[N];
        int32_t start[NAXES];
        sg_get_commanded(start);
        for (int k = 0; k < N; k++) {
            /* X: 20 adım/ms, A: 37 adım/ms (oran sabit, helis gibi) */
            for (int i = 0; i < NAXES; i++) segs[k].target[i] = start[i];
            segs[k].target[AX_X] = start[AX_X] + 20 * (k + 1);
            segs[k].target[AX_A] = start[AX_A] + 37 * (k + 1);
        }
        int pushed = 0, worst = 0;
        for (int k = 0; k < N; k++) {
            while (pushed < N && sg_queue_level() < 4) sg_push(&segs[pushed++]);
            for (unsigned t = 0; t < SEG_TICKS; t++) run_tick();
            for (int i = 0; i < NAXES; i++) {
                int e = abs(pos[i] - segs[k].target[i]);
                if (e > worst) worst = e;
            }
        }
        while (sg_is_busy()) run_tick();

        sg_get_stats(&st);
        printf("Test 2: X+A senkron (20 ve 37 adim/ms), segment sonunda en buyuk sapma = %d adim, underrun=%u\n",
               worst, st.underruns);
        CHECK(worst <= 1, "senkron sapma %d", worst);
        CHECK(st.underruns == 1, "beklenmeyen underrun %u (sadece sondaki ani durus olmali)", st.underruns);
        sg_clear_fault();   /* istatistikleri sifirla */
    }

    /* ---- Test 3: tam hızda (50 adım/ms) yön değişimi ---- */
    {
        segment_t s;
        int32_t base[NAXES];
        sg_get_commanded(base);
        for (int k = 0; k < 10; k++) {
            for (int i = 0; i < NAXES; i++) s.target[i] = base[i];
            s.target[AX_Z] = base[AX_Z] + ((k % 2) ? 0 : 50);
            sg_push(&s);
        }
        while (sg_is_busy()) run_tick();
        sg_get_stats(&st);
        printf("Test 3: 50 adim/ms ile 10 kez yon degisimi, Z=%d (hedef %d), hata=%d\n",
               pos[AX_Z], base[AX_Z], st.fault);
        CHECK(pos[AX_Z] == base[AX_Z], "yon degisiminde adim kaybi");
    }

    /* ---- Test 4: hız sınırı aşılınca güvenli hata ---- */
    {
        segment_t s;
        int32_t base[NAXES];
        sg_get_commanded(base);
        for (int i = 0; i < NAXES; i++) s.target[i] = base[i];
        s.target[AX_C] += 60;
        sg_push(&s);
        for (unsigned t = 0; t < 3 * SEG_TICKS; t++) run_tick();
        sg_get_stats(&st);
        printf("Test 4: 60 adim/ms istendi -> fault=%d eksen=%c\n", st.fault, AXIS_NAMES[st.fault_axis]);
        CHECK(st.fault && st.fault_axis == AX_C, "hiz siniri hatasi tetiklenmedi");
        sg_clear_fault();
        sg_get_stats(&st);
        CHECK(!st.fault, "hata silinemedi");
    }

    /* ---- Test 5: hareket ortasında kuyruk boşalırsa underrun sayılır ---- */
    {
        segment_t s;
        int32_t base[NAXES];
        sg_get_commanded(base);
        for (int i = 0; i < NAXES; i++) s.target[i] = base[i];
        s.target[AX_Y] += 10;
        sg_push(&s);
        for (unsigned t = 0; t < 3 * SEG_TICKS; t++) run_tick();
        sg_get_stats(&st);
        printf("Test 5: hareketli segmentten sonra veri yok -> underrun=%u\n", st.underruns);
        CHECK(st.underruns == 1, "underrun sayilmadi");
    }

    /* ---- Test 6: sg_flush ve sg_set_position ---- */
    {
        sg_clear_fault();
        segment_t s;
        int32_t base[NAXES];
        sg_get_commanded(base);
        for (int k = 1; k <= 50; k++) {
            for (int i = 0; i < NAXES; i++) s.target[i] = base[i];
            s.target[AX_X] = base[AX_X] + 10 * k;
            sg_push(&s);
        }
        for (unsigned t = 0; t < 5 * SEG_TICKS + 3; t++) run_tick();
        int32_t v[NAXES], c[NAXES];
        sg_get_velocity(v);
        sg_flush();
        sg_get_commanded(c);
        CHECK(v[AX_X] == 10, "hiz okunamadi: %d", v[AX_X]);
        CHECK(sg_queue_level() == 0, "flush kuyrugu bosaltmadi");
        CHECK(c[AX_X] == base[AX_X] + 60 || c[AX_X] == base[AX_X] + 70, "flush sonrasi hedef yanlis: %d", c[AX_X] - base[AX_X]);
        CHECK(!sg_set_position(base), "hareket varken konum ayarlandi");
        while (sg_is_busy()) run_tick();
        CHECK(pos[AX_X] == c[AX_X], "calisan segment tamamlanmadi");
        int32_t z[NAXES] = {100, 200, 300, 400, 500};
        CHECK(sg_set_position(z), "dururken konum ayarlanamadi");
        int32_t hw[NAXES];
        sg_get_position(hw);
        CHECK(hw[0] == 100 && hw[4] == 500, "konum ayari yanlis");
        printf("Test 6: flush ve konum ayari\n");
    }

    /* ---- Test 6b: rastgele hareket, duruşlar ve yön değişimleri ---- */
    {
        srand(12345);
        sg_get_position(pos);
        for (int rep2 = 0; rep2 < 40; rep2++) {
            segment_t s;
            sg_get_commanded(s.target);
            int n = rand() % 200 + 1;
            for (int k = 0; k < n; k++) {
                for (int i = 0; i < NAXES; i++)
                    if (rand() % 3) s.target[i] += rand() % 101 - 50;
                while (!sg_push(&s))
                    for (unsigned t = 0; t < SEG_TICKS; t++) run_tick();
            }
            /* Bazen sona kadar bekle (bekleyen adımlar segment bitince de atılmalı) */
            if (rep2 % 2) while (sg_is_busy()) run_tick();
        }
        while (sg_is_busy()) run_tick();
        for (int k = 0; k < 3; k++) run_tick();
        int32_t hw[NAXES], c[NAXES];
        sg_get_position(hw);
        sg_get_commanded(c);
        for (int i = 0; i < NAXES; i++) {
            CHECK(pos[i] == c[i] && hw[i] == c[i], "eksen %c hedefe varmadi: %d / %d", AXIS_NAMES[i], pos[i], c[i]);
        }
        printf("Test 6b: rastgele hareket, tum adimlar atildi\n");
    }

    /* ---- Test 7: giriş filtresi (kısa parazit yok sayılır) ---- */
    {
        in_raw = IN_PROBE2;
        for (unsigned t = 0; t < INPUT_FILTER_TICKS - 1; t++) run_tick();
        in_raw = 0;
        run_tick();
        CHECK(!(sg_inputs() & IN_PROBE2), "%u tick'lik parazit kabul edildi", INPUT_FILTER_TICKS - 1);
        in_raw = IN_PROBE2 | IN_ESTOP;
        for (unsigned t = 0; t < INPUT_FILTER_TICKS; t++) run_tick();
        CHECK(sg_inputs() == (IN_PROBE2 | IN_ESTOP), "kararli giris kabul edilmedi: 0x%x", sg_inputs());
        in_raw = 0;
        for (unsigned t = 0; t < INPUT_FILTER_TICKS; t++) run_tick();
        CHECK(sg_inputs() == 0, "giris birakilinca sifirlanmadi");
        printf("Test 7: giris filtresi (%u tick)\n", INPUT_FILTER_TICKS);
    }

    /* ---- Test 7b: pin -> mantıksal bit eşlemesi (kesmedeki sabit kaydırmalar) ---- */
    {
        static const struct { int pin; uint32_t bit; } map[] = {
            {0, IN_PROBE1}, {1, IN_PROBE2}, {5, IN_PROBE3},
            {12, IN_HOME_X}, {13, IN_HOME_Y}, {14, IN_HOME_Z}, {15, IN_HOME_C},
            {10, IN_ESTOP},
        };
        for (uint32_t low = 0; low < 65536u; low++) {
            uint32_t want = 0;
            for (unsigned k = 0; k < sizeof(map) / sizeof(map[0]); k++)
                if (low & (1u << map[k].pin)) want |= map[k].bit;
            /* Gerçekte low = ~IDR, üst 16 bit hep 1: sonucu etkilememeli */
            uint32_t got = IN_FROM_LOW(low | 0xFFFF0000u);
            CHECK(got == want, "esleme yanlis: low=0x%04x got=0x%x want=0x%x", low, got, want);
        }
        uint32_t gm = 0;
        for (unsigned k = 0; k < sizeof(map) / sizeof(map[0]); k++) gm |= 1u << map[k].pin;
        CHECK(gm == IN_GPIO_MASK, "IN_GPIO_MASK pinlerle uyusmuyor");
        printf("Test 7b: pin esleme, 65536 durum\n");
    }

    /* ---- Test 7c: boşta hızlı çıkış girişleri kaçırmaz, hareket başlar ---- */
    {
        int32_t pp[NAXES], p0[NAXES], p1[NAXES];
        in_raw = 0;
        CHECK(!sg_is_busy(), "makine bosta degil");
        CHECK(sg_probe_arm(IN_PROBE3, false), "prob kurulamadi");
        in_raw = IN_PROBE3;
        for (unsigned t = 0; t < INPUT_FILTER_TICKS; t++) run_tick();
        CHECK(sg_probe_take_event() && sg_probe_get(pp) == PROBE_HIT, "bostayken prob kacti");
        in_raw = 0;
        for (unsigned t = 0; t < INPUT_FILTER_TICKS; t++) run_tick();
        CHECK(sg_inputs() == 0, "bostayken giris birakilmadi");

        /* Bekledikten sonra hareket: bütün adımlar atılır, boşa dönülür */
        for (unsigned t = 0; t < 5 * SEG_TICKS; t++) run_tick();
        sg_get_position(p0);
        segment_t s;
        sg_get_commanded(s.target);
        s.target[AX_Y] += 10;
        CHECK(sg_push(&s), "segment eklenemedi");
        while (sg_is_busy()) run_tick();
        run_tick();
        sg_get_position(p1);
        CHECK(p1[AX_Y] == p0[AX_Y] + 10, "bostan sonra adim kaybi: %d", p1[AX_Y] - p0[AX_Y]);
        printf("Test 7c: bosta giris izleme ve bostan harekete gecis\n");
    }

    /* ---- Test 8: prob konumu değdiği anda yakalanır ---- */
    {
        int32_t base[NAXES], pp[NAXES];
        sg_get_commanded(base);
        sg_get_position(pos);       /* Test 6 konumu değiştirdi: sayacı eşitle */
        probe_axis = AX_A;
        probe_at = base[AX_A] + 777;
        CHECK(sg_probe_arm(IN_PROBE1, false), "prob kurulamadi");
        CHECK(sg_probe_get(pp) == PROBE_ARMED, "prob ARMED degil");
        segment_t s;
        for (int i = 0; i < NAXES; i++) s.target[i] = base[i];
        for (int k = 1; k <= 200; k++) {            /* A: 7 adım/ms */
            s.target[AX_A] = base[AX_A] + 7 * k;
            sg_push(&s);
        }
        bool ev = false;
        while (sg_is_busy() && !ev) { run_tick(); ev = sg_probe_take_event(); }
        probe_state_t ps = sg_probe_get(pp);
        printf("Test 8: A ekseninde prob, hedef %d, yakalanan %d\n", probe_at - base[AX_A], pp[AX_A] - base[AX_A]);
        CHECK(ev && ps == PROBE_HIT, "prob tetiklenmedi");
        CHECK(pp[AX_A] >= probe_at && pp[AX_A] <= probe_at + 1, "yakalanan konum yanlis: %d", pp[AX_A]);
        CHECK(!sg_probe_take_event(), "olay iki kez dondu");
        sg_flush();
        while (sg_is_busy()) run_tick();

        /* Prob zaten değiyorken kurulmaz */
        CHECK(!sg_probe_arm(IN_PROBE1, false), "degen prob kuruldu");
        CHECK(sg_probe_get(pp) == PROBE_REJECTED, "REJECTED olmadi");
        /* Temas kesilince tetiklenme modu */
        CHECK(sg_probe_arm(IN_PROBE1, true), "birakma modu kurulamadi");
        probe_axis = -1;
        for (unsigned t = 0; t < INPUT_FILTER_TICKS; t++) run_tick();
        CHECK(sg_probe_take_event() && sg_probe_get(pp) == PROBE_HIT, "birakma modu tetiklenmedi");
        /* Disarm sadece ARMED'i kapatır */
        sg_probe_disarm();
        CHECK(sg_probe_get(pp) == PROBE_HIT, "disarm HIT sonucunu sildi");
        CHECK(sg_probe_arm(IN_PROBE1, false), "prob tekrar kurulamadi");
        sg_probe_disarm();
        CHECK(sg_probe_get(pp) == PROBE_OFF, "disarm calismadi");
    }

    /* ---- Test 9: önceden hesaplanan değerler sıfırlamalardan sonra tutarlı ---- */
    {
        probe_axis = -1;
        in_raw = 0;
        sg_clear_fault();
        while (sg_is_busy()) run_tick();
        segment_t s;
        int32_t b[NAXES], hw[NAXES];

        /* sg_flush: bir sonraki fark, silinen son hedeften değil çalışan segmentten */
        sg_get_commanded(b);
        for (int k = 1; k <= 50; k++) {
            for (int i = 0; i < NAXES; i++) s.target[i] = b[i];
            s.target[AX_X] = b[AX_X] + 10 * k;
            sg_push(&s);
        }
        for (unsigned t = 0; t < 5 * SEG_TICKS + 3; t++) run_tick();
        sg_flush();
        sg_get_commanded(s.target);
        s.target[AX_X] += 7;
        s.target[AX_A] -= 3;
        int32_t want = s.target[AX_X], want_a = s.target[AX_A];
        CHECK(sg_push(&s), "flush sonrasi eklenemedi");
        while (sg_is_busy()) run_tick();
        sg_get_stats(&st);
        sg_get_position(hw);
        CHECK(!st.fault, "flush sonrasi yanlis hiz hatasi (bayat hedef)");
        CHECK(hw[AX_X] == want && hw[AX_A] == want_a, "flush sonrasi konum yanlis: %d %d", hw[AX_X], hw[AX_A]);

        /* Hız sınırı: kırpılmaz, FAULT olur, eksen ve adım doğru bildirilir */
        sg_get_commanded(s.target);
        int32_t before_y = s.target[AX_Y];
        s.target[AX_Y] -= 51;
        CHECK(sg_push(&s), "asiri hizli segment kuyruga girmeli");
        for (unsigned t = 0; t < 3 * SEG_TICKS; t++) run_tick();
        sg_get_stats(&st);
        sg_get_position(hw);
        CHECK(st.fault && st.fault_axis == AX_Y && st.fault_steps == -51, "fault bilgisi yanlis: eksen %d adim %d", st.fault_axis, st.fault_steps);
        CHECK(hw[AX_Y] == before_y, "hatali segmentten adim atildi: %d", hw[AX_Y] - before_y);

        /* sg_clear_fault: kuyruk silinir, fark gerçek konumdan hesaplanır */
        sg_clear_fault();
        CHECK(sg_queue_level() == 0, "clear_fault kuyrugu bosaltmadi");
        sg_get_commanded(s.target);
        CHECK(s.target[AX_Y] == before_y, "clear_fault hedefi yanlis");
        s.target[AX_Y] -= 5;
        sg_push(&s);
        while (sg_is_busy()) run_tick();
        sg_get_stats(&st);
        sg_get_position(hw);
        CHECK(!st.fault && hw[AX_Y] == before_y - 5, "clear_fault sonrasi konum yanlis");

        /* sg_set_position: sonraki fark yeni konumdan, yönler doğru */
        int32_t z[NAXES] = {1000, -1000, 0, 5000, -5000};
        CHECK(sg_set_position(z), "konum ayarlanamadi");
        for (int i = 0; i < NAXES; i++) { pos[i] = z[i]; s.target[i] = z[i] + (i % 2 ? 20 : -20); }
        sg_push(&s);
        while (sg_is_busy()) run_tick();
        run_tick();
        sg_get_stats(&st);
        sg_get_position(hw);
        CHECK(!st.fault, "set_position sonrasi yanlis hiz hatasi");
        for (int i = 0; i < NAXES; i++)
            CHECK(hw[i] == s.target[i] && pos[i] == s.target[i], "set_position sonrasi eksen %c yanlis: %d", AXIS_NAMES[i], hw[i]);
        printf("Test 9: flush / clear_fault / set_position sonrasi tutarlilik\n");
    }

    printf(fails ? "\n%d TEST BASARISIZ\n" : "\nTUM TESTLER GECTI\n", fails);
    return fails != 0;
}
