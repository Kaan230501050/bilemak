/*
 * config.h — Makine ayarları (STM32 tarafı)
 *
 * Donanım değiştikçe sadece bu dosyayı düzenle.
 * Milimetre / derece gibi birimler STM32'yi ilgilendirmez; onlar
 * PC uygulamasının makine ayar dosyasında.
 */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

#define FW_VERSION       6u
#ifndef PROTO_VERSION                /* test: -DPROTO_VERSION=1 ile eski sürüm taklidi */
#define PROTO_VERSION    4u
#endif

/* ------------------------------------------------------------------ */
/* Saat ve zamanlama                                                   */
/* ------------------------------------------------------------------ */
/* İşlemci saati (84 MHz) Arduino çekirdeği tarafından ayarlanır.
 * Timer saati çalışma anında okunur (stepgen.c), burada ayar gerekmez. */

#define TICK_HZ          100000u     /* DDA tick frekansı: 100 kHz = 10 µs     */
#define SEG_TICKS        100u        /* Bir segment = 100 tick = 1 ms          */

/* Bir eksen en fazla 2 tick'te bir adım atabilir (LOW 1 tick, HIGH 1 tick).
 * Bu yüzden segment başına en fazla SEG_TICKS/2 = 50 adım (50 kHz). */
#define MAX_STEPS_PER_SEG (SEG_TICKS / 2u)

/* Segment kuyruğu (2'nin kuvveti olmalı). 512 segment = 512 ms tampon. */
#define SEG_QUEUE_LEN    512u

/* ------------------------------------------------------------------ */
/* Eksenler                                                            */
/* ------------------------------------------------------------------ */
#define NAXES 5
enum { AX_X = 0, AX_Y, AX_Z, AX_A, AX_C };
#define AXIS_NAMES "XYZAC"

/* Tüm STEP ve DIR pinleri GPIOC üzerinde.
 * STEP: PC0..PC4  (bit numarası = eksen numarası)
 * DIR : PC5..PC9  (bit numarası = eksen numarası + 5) */
#define STEP_PORT        GPIOC
#define STEP_SHIFT       0u
#define DIR_SHIFT        5u
#define STEP_MASK_ALL    (0x1Fu << STEP_SHIFT)
#define DIR_MASK_ALL     (0x1Fu << DIR_SHIFT)

/* Bağlantı şekli:
 *  1 = ortak anot (PUL+/DIR+ -> +5V, PUL-/DIR- -> STM32). Pinler open-drain,
 *      "aktif" = pin LOW (sürücü LED'i yanar).
 *  0 = ortak katot / doğrudan lojik giriş. Pinler push-pull, "aktif" = HIGH. */
#define OUTPUT_COMMON_ANODE  1

/* Yön ters çevirme maskesi: bit i = 1 ise i. eksenin yönü ters çevrilir.
 * Motor beklenenin tersine dönüyorsa kabloyla uğraşma, buradan çevir.
 * Örnek: X ve A ters -> ((1u<<AX_X) | (1u<<AX_A)) */
#define DIR_INVERT_MASK  0x00u

/* ------------------------------------------------------------------ */
/* Diğer pinler                                                        */
/* ------------------------------------------------------------------ */
/* Kesme kodu RAM'den mi çalışsın? 0 = flash (önerilen).
 * Kartta ölçüldü (en uzun kesme): flash 5.2 / 7.9 µs, RAM 6.1 / 10.5 µs
 * (boşta / hareket). F4'te RAM'den komut okuma veriyle aynı yolu paylaşır,
 * flash ise önbellekli (ART) olduğu için daha hızlı. */
#define ISR_IN_RAM       0


/* PA7: ISR süre ölçümü (osiloskop / lojik analizör ile bakılabilir) */
#define DEBUG_PIN        7u          /* GPIOA */
/* Kart üstü yeşil LED (PA5) ve mavi buton (PC13) Arduino isimleriyle
 * kullanılıyor: LED_BUILTIN ve USER_BTN (main.cpp).
 * Mavi buton = DUR (rampalı duruş, HOLD durumuna geçer). */

/* ------------------------------------------------------------------ */
/* Girişler: prob, home switch, acil stop                              */
/* ------------------------------------------------------------------ */
/* Hepsi GPIOB'de, dahili pull-up açık. Pin boştayken HIGH okur; switch
 * (veya jumper) pini GND'ye bağlayınca LOW olur. LOW = "aktif" (değdi).
 * Hiçbir şey takılı değilken bütün girişler "aktif değil" okunur.
 *
 * Girişler step kesmesinde (her 10 µs) okunur. Bir değişiklik
 * INPUT_FILTER_TICKS tick boyunca aynı kalmazsa kabul edilmez (parazit). */
#define IN_PORT          GPIOB
#define INPUT_FILTER_TICKS 3u        /* 3 tick = 30 µs                        */

/* Mantıksal giriş bitleri (STATUS.inputs alanı, PROTOCOL.md) */
#define IN_BUTTON        (1u << 0)   /* kart üstü mavi buton (main.cpp okur)  */
#define IN_PROBE1        (1u << 1)   /* PB0  CN7-34                           */
#define IN_PROBE2        (1u << 2)   /* PB1  CN10-24                          */
#define IN_PROBE3        (1u << 3)   /* PB5  CN10-29                          */
#define IN_HOME_X        (1u << 4)   /* PB12 CN10-16                          */
#define IN_HOME_Y        (1u << 5)   /* PB13 CN10-30                          */
#define IN_HOME_Z        (1u << 6)   /* PB14 CN10-28                          */
#define IN_HOME_C        (1u << 7)   /* PB15 CN10-26                          */
#define IN_ESTOP         (1u << 8)   /* PB10 CN10-25                          */
#define IN_COUNT         9u

/* Kullanılan GPIOB pinleri (kurulum için) */
#define IN_GPIO_MASK     ((1u << 0) | (1u << 1) | (1u << 5) | (1u << 10) | (0xFu << 12))

/* GPIOB okumasını mantıksal bitlere çevirir (kesme bunu her tick çalıştırır,
 * bu yüzden döngü yok, sabit kaydırmalar var). low: ~IDR, 1 = pin LOW.
 *   PB0,PB1   -> bit 1,2   (1 sola)
 *   PB5,PB10  -> bit 3,8   (2 sağa)
 *   PB12..15  -> bit 4..7  (8 sağa)
 * Pin değişirse bu makroyu da değiştir; test_stepgen.c doğruluğunu kontrol eder. */
#define IN_FROM_LOW(low) ((((low) << 1) & (IN_PROBE1 | IN_PROBE2)) | \
                          (((low) >> 2) & (IN_PROBE3 | IN_ESTOP))  | \
                          (((low) >> 8) & (IN_HOME_X | IN_HOME_Y | IN_HOME_Z | IN_HOME_C)))

/* Ters çevirme maskesi (yukarıdaki IN_* bitleriyle). Normalde kapalı (NC)
 * switch takılırsa, yani "aktif" iken devre AÇILIYORSA, o biti buraya ekle.
 * Örnek: acil stop NC ise -> (IN_ESTOP). Dikkat: ters çevrilen giriş,
 * kablo takılı değilken "aktif" okunur (acil stop için istenen budur). */
#define INPUT_INVERT_MASK 0x000u

/* Prob değince STM32 rampayla durur. Prob hareketleri yavaş olduğu için
 * rampa sert tutulur: her ms'de hız kaç adım/ms azalır. */
#define PROBE_DECEL        2.0f

/* ------------------------------------------------------------------ */
/* Çıkışlar: taş motoru ve su pompası (aç / kapat, PWM yok)            */
/* ------------------------------------------------------------------ */
/* Düz dijital çıkış, GPIOA. Bit değerleri STATUS.outputs ile aynı. */
#define OUT_SPINDLE        (1u << 0)
#define OUT_COOLANT        (1u << 1)
#define OUT_SPINDLE_PIN    6u        /* PA6 CN10-13 */
#define OUT_COOLANT_PIN    8u        /* PA8 CN10-23 */
/* Aktif seviye: 1 = açıkken pin HIGH, 0 = açıkken pin LOW (LOW tetiklemeli
 * röle modülleri için). */
#define OUT_SPINDLE_ACTIVE_HIGH 1
#define OUT_COOLANT_ACTIVE_HIGH 1

/* Taş veya su açıkken bu süre bilgisayardan hiç paket gelmezse (PC çökmüş)
 * kart ikisini de kapatır ve FAULT (LINK_LOST) olur. PC bu yüzden hareket
 * yokken de düzenli olarak HEARTBEAT gönderir (100 ms'de bir). */
#define HEARTBEAT_TIMEOUT_MS 500u

/* ------------------------------------------------------------------ */
/* Haberleşme (bkz. PROTOCOL.md)                                       */
/* ------------------------------------------------------------------ */
#define COMM_BAUD          230400u   /* PC tarafındaki ayarla aynı olmalı     */
#define STATUS_PERIOD_MS   10u       /* STATUS mesajı aralığı                 */
/* Bağlantı kaybı: hareket sürerken kuyrukta LINK_LOW_WATER segmentten az
 * kaldıysa ve LINK_TIMEOUT_MS boyunca hiç paket gelmediyse bilgisayar
 * susmuş demektir; STM32 kuyruğun sonuna rampa ekleyip kendisi durur.
 * (Bilgisayar normalde kuyruğu ~100 segment dolu tutar.) */
#define LINK_LOW_WATER     20u
#define LINK_TIMEOUT_MS    30u

/* ------------------------------------------------------------------ */
/* Güvenli duruş                                                       */
/* ------------------------------------------------------------------ */
/* STM32'nin kendi başına durduğu durumlarda (STOP komutu, buton, hata,
 * bağlantı kaybı) kullanılan yavaşlama: her ms'de hız kaç adım/ms azalır.
 * 0.5 -> en yüksek hızdan (50 adım/ms) 100 ms'de durur. */
#define STOP_DECEL         0.5f

#endif /* CONFIG_H */
