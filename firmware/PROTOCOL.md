# PC ↔ STM32 haberleşme protokolü (sürüm 4)

Bilgisayar (PC) hareketi planlar ve STM32'ye **1 ms'lik segmentler** halinde
gönderir. STM32 segmentleri kuyruğa alır, step pulse'larına çevirir ve
düzenli olarak durumunu bildirir.

## 1. Fiziksel bağlantı

- Nucleo'nun USB kablosu (ST-LINK sanal seri portu, Linux'ta genelde `/dev/ttyACM0`)
- **230400 baud**, 8 bit, parite yok, 1 stop bit
- İleride ayrı bir UART'a (USART1, PA9/PA10) geçilebilir; protokol aynı kalır.

## 2. Çerçeve (frame)

Her mesaj şu şekilde gönderilir:

```
COBS( tip[1] | veri[n] | CRC16[2] )  0x00
```

- **tip**: mesaj tipi (1 bayt, tablolar aşağıda)
- **veri**: mesaja göre değişir, tüm çok baytlı sayılar **little-endian**
- **CRC16**: CRC-16/CCITT-FALSE (polinom 0x1021, başlangıç 0xFFFF), `tip + veri`
  üzerinden hesaplanır, little-endian yazılır
- **COBS**: Consistent Overhead Byte Stuffing. Kodlanmış veride hiç 0x00 baytı
  olmaz; böylece 0x00 her zaman "çerçeve bitti" anlamına gelir. Bir bayt
  kaybolsa bile alıcı bir sonraki 0x00'da senkronu yakalar.
- Kodlanmış çerçeve en fazla 255 bayt.

CRC'si tutmayan veya çözülemeyen çerçeve atılır ve `rx_errors` sayacı artar.

## 3. PC → STM32 mesajları

| Tip | Ad | Veri | Açıklama |
|---|---|---|---|
| 0x01 | `HELLO` | — | STM32 `INFO` ile cevap verir ve `isr_max` ölçümünü sıfırlar |
| 0x10 | `SEGMENTS` | `seq u8`, `n u8`, `n × 5 × i8` | n adet segment (1–40). Her segment 5 eksenin bu 1 ms'deki adım farkı (X, Y, Z, A, C). Değer aralığı −50…+50 |
| 0x20 | `STOP` | — | Kuyruğu boşalt, mevcut hızdan rampayla dur, `HOLD` durumuna geç |
| 0x21 | `RESUME` | `next_seq u8` | `HOLD` veya `FAULT` durumundan çık. Bir sonraki `SEGMENTS` paketinin `seq` değeri `next_seq` olmalı |
| 0x22 | `SET_POSITION` | `5 × i32` | Konum sayaçlarını verilen değerlere ayarla (adım). Sadece makine dururken kabul edilir |
| 0x23 | `PROBE_ARM` | `input u8`, `flags u8` | Girişi izlemeye al (bkz. bölüm 8). `input`: `inputs` bit numarası, 1–3 Prob 1–3, 4–7 Home X/Y/Z/C. `flags` bit 0: 0 = değince tetiklen, 1 = temas kesilince tetiklen. Sadece `IDLE` ve kuyruk boşken kabul edilir |
| 0x24 | `PROBE_DISARM` | — | Kurulu probu kapat (tetiklenmiş sonucu silmez) |
| 0x25 | `SET_OUTPUTS` | `bits u8` | Taş ve su. bit 0 taş, bit 1 su, 1 = açık. Kapatma her zaman geçerli. Açma; acil stop basılıyken veya `IDLE` / `RUN` dışında reddedilir. Sonuç `STATUS.outputs`'tan okunur |
| 0x26 | `HEARTBEAT` | — | "Hayattayım". PC 100 ms'de bir gönderir (bölüm 10) |

**`SEGMENTS` ayrıntıları**

- `seq` her pakette 1 artar (255'ten sonra 0). STM32 eksik veya sırası
  bozuk paket görürse `FAULT (SEQ)` durumuna geçer ve rampayla durur.
- Adım farkları, PC'nin tuttuğu **mutlak** hedef konumlardan hesaplanır
  (önce mutlak konum tam sayıya yuvarlanır, sonra bir öncekinden çıkarılır).
  Böylece yuvarlama hatası birikmez.
- Bir eksende segment başına 50 adımdan fazlası istenirse `FAULT (OVERSPEED)`.
- Kuyrukta yer yoksa `FAULT (OVERFLOW)`. PC akış kontrolüyle (bölüm 5) bunu önler.
- `RUN` veya `IDLE` dışındaki durumlarda gelen `SEGMENTS` yok sayılır ve
  `dropped` sayacı artar.

## 4. STM32 → PC mesajları

| Tip | Ad | Ne zaman |
|---|---|---|
| 0x81 | `INFO` | `HELLO` cevabı |
| 0x82 | `STATUS` | Her 10 ms'de bir |

**`INFO` (0x81)**

| Alan | Tip | Açıklama |
|---|---|---|
| proto | u8 | Protokol sürümü (4). PC farklı bir sürüm görürse bağlanmaz ve uyarı verir |
| fw | u8 | Firmware sürümü |
| naxes | u8 | Eksen sayısı (5) |
| max_steps | u8 | Segment başına en fazla adım (50) |
| queue_len | u16 | Kuyruk uzunluğu (segment) |
| seg_us | u16 | Segment süresi (µs, 1000) |

**`STATUS` (0x82)**

| Alan | Tip | Açıklama |
|---|---|---|
| state | u8 | 0 `IDLE`, 1 `RUN`, 2 `STOPPING`, 3 `HOLD`, 4 `FAULT` |
| fault | u8 | 0 yok, 1 `OVERSPEED`, 2 `SEQ`, 3 `OVERFLOW`, 4 `LINK_LOST`, 5 `ESTOP` |
| queue | u16 | Kuyruktaki segment sayısı |
| rx_total | u32 | Bugüne kadar kabul edilen toplam segment |
| next_seq | u8 | Beklenen bir sonraki `seq` |
| inputs | u16 | Girişler, filtrelenmiş, 1 = aktif (tablo aşağıda) |
| probe | u8 | 0 `OFF`, 1 `ARMED` (kurulu), 2 `HIT` (tetiklendi), 3 `REJECTED` (kurulurken zaten tetik konumundaydı) |
| outputs | u8 | Taş ve su: bit 0 taş, bit 1 su, 1 = açık (kartın gerçek durumu) |
| pos | 5 × i32 | Gerçekten atılmış adımlar (motorun şu anki konumu) |
| end | 5 × i32 | Kuyruktaki son segmentin hedefi (her şey bitince varılacak konum) |
| probe_pos | 5 × i32 | Prob tetiklendiği andaki konum (`probe` = `HIT` iken geçerli) |
| underruns | u16 | Hareket ortasında kuyruk boşalma sayısı |
| rx_errors | u16 | Bozuk çerçeve sayısı |
| dropped | u16 | Yok sayılan segment paketi sayısı |
| isr_max | u16 | Son sıfırlamadan beri en uzun step kesmesi (CPU döngüsü, 84 = 1 µs). `HELLO` ile sıfırlanır, yani yeniden bağlanmak RESET'e basmadan yeni ölçüm başlatır |

Toplam 81 bayt.

**`inputs` bitleri**

| Bit | Giriş | Pin |
|---|---|---|
| 0 | Kart üstü mavi buton | PC13 |
| 1, 2, 3 | Prob 1, 2, 3 | PB0, PB1, PB5 |
| 4, 5, 6, 7 | Home X, Y, Z, C | PB12, PB13, PB14, PB15 |
| 8 | Acil stop | PB10 |

Girişlerde dahili pull-up açık: boştaki pin "aktif değil", GND'ye bağlanan
pin "aktif" okunur. NC (normalde kapalı) switch için `config.h`
`INPUT_INVERT_MASK`. Girişler her 10 µs okunur, 3 tick (30 µs) kararlı
kalmayan değişiklik yok sayılır.

## 5. Akış kontrolü

PC kuyruğu taşırmamak için gönderdiği ile STM32'nin kabul ettiğini karşılaştırır:

```
yoldaki   = gönderilen_toplam − STATUS.rx_total
doluluk   = STATUS.queue + yoldaki
gönderilebilir = hedef_doluluk − doluluk
```

PC kuyruğu yaklaşık **100 segmentte (100 ms)** tutar. Bu, PC'deki kısa
gecikmeleri karşılamaya yeter, hız değişiklikleri de (+ / −) en geç 100 ms
içinde motora yansır.

**Her hareket dizisi, bütün eksenleri sıfır olan bir segmentle bitmelidir.**
STM32 bundan hareketin bilerek bittiğini anlar (bkz. bağlantı kaybı).

## 6. Durumlar

```
IDLE ──segment──► RUN ──kuyruk bitti──► IDLE
  │                │
  │              STOP / buton / hata
  │                ▼
  └──────────► STOPPING ──duruş bitti──► HOLD veya FAULT ──RESUME──► IDLE
```

- **STOP komutu veya kart üstü mavi buton:** kuyruk boşaltılır, motorlar
  mevcut hızlarından rampayla yavaşlar, sonra `HOLD`.
- **Hata (OVERSPEED, SEQ, OVERFLOW):** aynı şekilde rampayla durur, sonra `FAULT`.
  İstisna: hız sınırını aşan segment paket kontrolünden geçip step kesmesinde
  yakalanırsa (normalde olmaz) `OVERSPEED` **rampasız**, anında durur.
- **Acil stop girişi aktif (ESTOP):** rampayla durur, `FAULT`. Giriş aktif
  olduğu sürece `RESUME` reddedilir.
- **Prob tetiklendi:** daha sert bir rampayla (`PROBE_DECEL`) durur, sonra `HOLD`.
- **Taş ve su:** `STOP`, mavi buton, acil stop ve her `FAULT` (bağlantı kaybı
  dahil) kart tarafından kapatılır. Prob değince (`HOLD`) açık kalır.
- **Bağlantı kaybı (LINK_LOST):** son segment hareketliyken kuyrukta 20'den
  az segment kaldıysa ve 30 ms'dir PC'den hiç paket gelmediyse, STM32 kuyruk
  boşalmadan sonuna bir yavaşlama rampası ekler ve `FAULT` durumuna geçer.
- `HOLD` / `FAULT` durumundan çıkmak için PC önce kendi planını iptal eder,
  `STATUS.end` değerinden konumunu yeniden okur, sonra `RESUME` gönderir.
  `STOP` veya mavi buton sonrası (`HOLD`) PC bunu kendiliğinden yapar; `FAULT`
  sonrası kullanıcı onayı (Reset) bekler.

## 7. Birimler

STM32 sadece **adım** bilir. Milimetre ve derece dönüşümleri tamamen PC
tarafında, makine ayar dosyasında yapılır.

## 8. Prob hareketi

STM32 hareketi bilmez; PC sıradan segmentler gönderir. STM32 sadece değme
anını yakalar ve durur.

1. PC önceki hareketlerin bitmesini bekler (`IDLE`, kuyruk boş).
2. PC `PROBE_ARM` gönderir; `STATUS.probe` = `ARMED` olunca hareketi
   segmentlerle göndermeye başlar. `REJECTED` ise prob zaten tetik
   konumundadır, hareket başlatılmaz.
3. Step kesmesi her tick'te girişe bakar. Tetiklenince **o tick'teki konum**
   `probe_pos`'a yazılır, `probe` = `HIT` olur.
4. Ana döngü kuyruğu boşaltıp `PROBE_DECEL` ile rampa ekler, `HOLD`'a geçer.
5. PC `probe_pos`'u okur ve `RESUME` ile kendiliğinden devam eder
   (kullanıcı onayı gerekmez, Reset'e basılmaz).
6. Hareket bitip `probe` hâlâ `ARMED` ise tetiklenmemiştir: PC
   `PROBE_DISARM` gönderir.

Daha hassas ölçüm için PC bu sırayı iki kez kullanabilir (hızlı yaklaş, geri
çekil, yavaş yaklaş) ve ikinci `probe_pos`'u sonuç alır.
Kart için her biri ayrı bir prob hareketidir; firmware değişmez.

Başka bir sebeple duruşta (STOP, hata, acil stop) kurulu prob kapatılır.
Prob tüm eksenlerde çalışır (ör. A dönerken ağız proba çarpar).

## 9. Homing

Ayrı bir STM32 komutu yoktur, hareketin tamamını PC planlar. Home switch'i
prob gibi kurulur (`PROBE_ARM`, `input` 4–7). Yavaş yaklaşmada yakalanan
konum home konumu sayılır; PC yeni konumu `SET_POSITION` ile karta yazar.
Böylece `STATUS.pos` makine koordinatıdır.

## 10. Heartbeat (taş ve su güvenliği)

PC 100 ms'de bir `HEARTBEAT` gönderir (arayüzden bağımsız, arka plan iş
parçacığında). Taş veya su açıkken 500 ms hiç geçerli paket gelmezse
(`HEARTBEAT_TIMEOUT_MS`) kart PC'nin çöktüğünü varsayar: ikisini de kapatır,
hareket varsa rampayla durur, `FAULT (LINK_LOST)` olur. Taş ve su kapalıyken
PC'nin susması hata değildir (ör. program kapatıldı). Bağlantıyı kesen PC önce
`SET_OUTPUTS 0` gönderir.
