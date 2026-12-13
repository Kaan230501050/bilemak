/*
 * main.cpp — Bileme makinesi STM32 firmware'i (Arduino çekirdeği)
 *
 * Bu aşamada STM32 hareketi kendisi üretmiyor; bilgisayardan gelen
 * 1 ms'lik segmentleri çalıştırıyor (bkz. PROTOCOL.md).
 *
 *  - stepgen.c : TIM2 kesmesi (10 µs) ile step pulse üretimi, giriş okuma
 *                (prob, home switch, acil stop), prob konum yakalama
 *  - control.c : bilgisayarla haberleşme, durum yönetimi, güvenli duruş
 *  - main.cpp  : Arduino tarafı (seri port, LED, buton)
 *
 * Seri port artık ikili (binary) protokol konuşuyor; seri monitörde
 * anlamlı yazı görünmez. Makineyi PC uygulaması kontrol eder (pc-app/).
 *
 * LED:   sönük = bekliyor, yanık = hareket, yavaş yanıp sönme = HOLD,
 *        hızlı yanıp sönme = FAULT
 * Mavi buton: Reset (rampalı duruş, taş ve su kapanır)
 */
#include <Arduino.h>
#include "config.h"
#include "hal.h"
#include "stepgen.h"
#include "control.h"

/* ---------------------------------------------------------------- */
/* control.c'nin kullandığı fonksiyonlar (hal.h)                     */
/* ---------------------------------------------------------------- */
extern "C" int hal_serial_read(void)
{
    return Serial.available() ? Serial.read() : -1;
}

extern "C" void hal_serial_write(const uint8_t *data, size_t len)
{
    Serial.write(data, len);
}

extern "C" uint32_t hal_millis(void)
{
    return millis();
}

/* Taş ve su çıkışları: aktif seviye config.h'de */
static inline uint32_t outBsrr(bool on, uint32_t pin, bool activeHigh)
{
    return (on == activeHigh) ? (1u << pin) : ((1u << pin) << 16);
}

extern "C" void hal_set_outputs(uint8_t bits)
{
    GPIOA->BSRR = outBsrr(bits & OUT_SPINDLE, OUT_SPINDLE_PIN, OUT_SPINDLE_ACTIVE_HIGH)
                | outBsrr(bits & OUT_COOLANT, OUT_COOLANT_PIN, OUT_COOLANT_ACTIVE_HIGH);
}

/* Önce kapalı seviyeyi yaz, sonra çıkış yap: açılışta taş dönmesin */
static void outputsInit()
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    (void)RCC->AHB1ENR;
    hal_set_outputs(0);
    for (uint32_t pin : {OUT_SPINDLE_PIN, OUT_COOLANT_PIN})
        GPIOA->MODER = (GPIOA->MODER & ~(3u << (pin * 2))) | (1u << (pin * 2));
}

/* ---------------------------------------------------------------- */
/* Yardımcılar                                                       */
/* ---------------------------------------------------------------- */

/* Mavi buton: sadece "basıldı" anında true döner (titreşim filtresi ile) */
static bool buttonPressedEvent(bool &down)
{
    static uint32_t lastChange = 0;
    static bool stableDown = false, lastRaw = false;

    bool raw = (digitalRead(USER_BTN) == LOW);   // basınca LOW
    uint32_t now = millis();

    if (raw != lastRaw) { lastRaw = raw; lastChange = now; }
    bool event = false;
    if ((now - lastChange) > 30 && raw != stableDown) {
        stableDown = raw;
        event = stableDown;
    }
    down = stableDown;
    return event;
}

static void updateLed()
{
    uint32_t now = millis();
    switch (ctl_state()) {
    case ST_RUN:
    case ST_STOPPING: digitalWrite(LED_BUILTIN, HIGH); break;
    case ST_HOLD:     digitalWrite(LED_BUILTIN, (now / 500) & 1); break;
    case ST_FAULT:    digitalWrite(LED_BUILTIN, (now / 100) & 1); break;
    default:          digitalWrite(LED_BUILTIN, LOW); break;
    }
}

/* ---------------------------------------------------------------- */
/* Arduino                                                           */
/* ---------------------------------------------------------------- */
void setup()
{
    outputsInit();
    pinMode(LED_BUILTIN, OUTPUT);
    pinMode(USER_BTN, INPUT);       // kartta harici pull-up var

    Serial.begin(COMM_BAUD);

    sg_init();                      // motor pinleri + TIM2 (10 µs kesme)
    ctl_init();
}

void loop()
{
    bool down;
    if (buttonPressedEvent(down))
        ctl_request_stop();
    ctl_set_button(down);

    ctl_poll();
    updateLed();
}
