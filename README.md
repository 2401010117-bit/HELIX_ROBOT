# GARUDA Robot — Firmware ESP32 (IoT: MQTT + Firebase + WiFiManager)

Firmware robot **GARUDA** berbasis **ESP32 DevKit**. Robot dikendalikan dari dashboard web lewat **broker MQTT (EMQX Cloud, TLS)**, membaca suhu dengan **MLX90614**, mencatat data ke **microSD**, dan mengirim penanda **hotspot** ke **Firebase Realtime Database** saat suhu objek mencapai ambang tertentu.

> Dashboard tidak dijalankan dari dalam ESP32. Dashboard mengirim perintah ke server (broker MQTT), lalu ESP32 menerima perintah dari server tersebut.

---

## Fitur

- **Kontrol lewat internet (MQTT TLS)**: subscribe topik perintah, publish status berkala ke dashboard.
- **WiFiManager**: ganti jaringan WiFi tanpa mengubah kode (portal `GARUDA-Setup`).
- **Penggerak motor DC** (driver H-bridge) dengan 8 arah gerak: maju, mundur, kiri, kanan, dan 4 diagonal.
- **4 mode kecepatan (F1–F4)**, dengan kecepatan belok di tempat yang terpisah.
- **Lengan & capit servo** dikontrol lewat slider (sudut langsung).
- **Sensor suhu MLX90614** (objek & ambient).
- **Deteksi hotspot**: kirim `{"hotspot": true}` ke Firebase jika suhu objek >= 45 °C (berjalan di core 0 agar `loop()` tidak tertahan).
- **Data logger microSD** (`/data.csv`) dengan timestamp dari **RTC DS3231**.
- **Sinkronisasi RTC otomatis via NTP** (zona WIB, GMT+7).
- **Failsafe**: motor otomatis berhenti jika tidak ada perintah > 1 detik atau MQTT terputus.
- **Kontrol via Serial Monitor** untuk pengujian.

---

## Komponen

| Komponen | Keterangan |
|---|---|
| ESP32 DevKit | Mikrokontroler utama |
| Driver motor H-bridge (mis. L298N) | ENA, ENB, IN1–IN4 |
| 2× motor DC | Penggerak robot |
| 2× servo | Lengan & capit |
| MLX90614 | Sensor suhu infrared (I2C) |
| RTC DS3231 | Waktu real-time (I2C) |
| Modul microSD | Penyimpanan log (SPI) |

---

## Pin

| Fungsi | Pin ESP32 |
|---|---|
| Motor ENA (PWM kiri) | 32 |
| Motor IN1 / IN2 | 33 / 25 |
| Motor IN3 / IN4 | 26 / 27 |
| Motor ENB (PWM kanan) | 14 |
| Servo lengan | 16 |
| Servo capit | 13 |
| microSD CS | 5 |
| I2C SDA / SCL (RTC & MLX90614) | 21 / 22 |
| Tombol portal WiFi (BOOT) | 0 |

---

## Library

Install lewat Library Manager Arduino IDE / PlatformIO:

- `WiFiManager` (tzapu)
- `PubSubClient`
- `RTClib` (Adafruit)
- `Adafruit MLX90614 Library`
- `ESP32Servo`
- Bawaan core ESP32: `WiFi`, `WiFiClientSecure`, `HTTPClient`, `SPI`, `SD`, `Wire`

Kode kompatibel dengan **ESP32 Arduino core 2.x dan 3.x** (PWM diatur otomatis lewat makro).

---

## Konfigurasi

Edit bagian berikut di awal file `.ino`:

```cpp
#define MQTT_TLS 1                          // 1 = TLS (port 8883), 0 = tanpa TLS (port 1883)

const char* MQTT_HOST = "xxxx.emqxsl.com";  // alamat broker
const char* MQTT_USER = "USERNAME";
const char* MQTT_PASS = "PASSWORD";
const char* TOPIK_CMD    = "garudaiot/<tim>/cmd";     // topik perintah (robot subscribe)
const char* TOPIK_STATUS = "garudaiot/<tim>/status";  // topik status (robot publish)

const char* firebaseURL = "https://<project>.firebasedatabase.app/missions/<tim>.json";
const float SUHU_KIRIM_HOTSPOT = 45.0;      // ambang suhu hotspot (°C)
```

> **Peringatan:** jangan commit kredensial asli (username/password MQTT, URL Firebase) ke repo publik. Simpan di file terpisah (mis. `secrets.h` yang masuk `.gitignore`) atau gunakan placeholder di repo.

Pengaturan lain yang bisa disesuaikan:

| Konstanta | Fungsi | Default |
|---|---|---|
| `SPEED_MODE[4]` | PWM maju/mundur untuk F1–F4 | `100, 150, 200, 255` |
| `SPEED_PUTAR[4]` | PWM belok di tempat untuk F1–F4 | `100, 150, 180, 220` |
| `MODE_AWAL` | Mode kecepatan saat menyala | `2` (F2) |
| `MOTOR_TIMEOUT_MS` | Batas waktu failsafe motor | `1000` ms |
| `START_LENGAN` / `START_CAPIT` | Sudut awal servo | `140` / `20` |
| `CAPIT_MIN` / `CAPIT_MAX` | Batas sudut capit | `20` / `90` |
| `LOG_INTERVAL_MS` | Interval log microSD | `5000` ms |
| `HOTSPOT_JEDA_MS` | Jeda pengecekan hotspot | `1000` ms |

---

## Cara Pakai

1. Rakit hardware sesuai tabel pin di atas.
2. Install library dan board **ESP32** di Arduino IDE.
3. Isi konfigurasi broker MQTT dan Firebase.
4. Upload kode ke ESP32 (baud serial **115200**).
5. **Sambungkan WiFi**:
   - Saat pertama kali menyala (atau WiFi tersimpan tidak ditemukan), robot membuka WiFi **`GARUDA-Setup`** (password `garuda123`).
   - Sambungkan HP/laptop ke WiFi tersebut, buka **`192.168.4.1`**, pilih WiFi, dan simpan.
   - Untuk mengganti WiFi kapan saja: **tahan tombol BOOT selama 3 detik**.
6. Buka dashboard dan kendalikan robot.

---

## Protokol Perintah MQTT

Robot subscribe ke `TOPIK_CMD`. Payload berupa teks 1–4 karakter (huruf/angka/`?`).

| Perintah | Aksi |
|---|---|
| `F` / `B` | Maju / Mundur |
| `L` / `R` | Belok kiri / kanan di tempat |
| `FL` (`LF`, `H`) | Maju sambil belok kiri |
| `FR` (`RF`, `G`) | Maju sambil belok kanan |
| `BL` (`LB`, `J`) | Mundur sambil belok kiri |
| `BR` (`RB`, `I`) | Mundur sambil belok kanan |
| `S` | Berhenti |
| `1` – `4` | Mode kecepatan F1–F4 |
| `A<sudut>` | Sudut lengan, mis. `A120` |
| `C<sudut>` | Sudut capit, mis. `C45` |
| `?` | Cetak status di Serial Monitor |

> Perintah gerak harus dikirim terus-menerus selama tombol ditahan; jika berhenti > 1 detik, motor berhenti otomatis (failsafe).

### Status yang dipublikasikan (`TOPIK_STATUS`)

JSON dikirim tiap 200 ms saat bergerak, dan tiap 1 detik saat diam:

```json
{
  "waktu": "2026-12-08 10:30:00",
  "obj": 36.52, "amb": 29.10,
  "sd": 1, "sdn": 42,
  "fmode": 2,
  "lengan": 140, "capit": 20,
  "lmin": 0, "lmax": 180, "cmin": 20, "cmax": 90,
  "hs": 0, "hsn": 0,
  "ip": "10.x.x.x"
}
```

| Field | Arti |
|---|---|
| `waktu` | Timestamp RTC (`RTC-ERROR` jika RTC bermasalah) |
| `obj` / `amb` | Suhu objek / ambient (°C), `null` jika sensor tidak ada |
| `sd` / `sdn` | Status microSD / jumlah baris log |
| `fmode` | Mode kecepatan aktif (1–4) |
| `lengan` / `capit` | Sudut servo terakhir |
| `lmin`, `lmax`, `cmin`, `cmax` | Batas sudut servo |
| `hs` | Status kirim hotspot: `0` belum, `1` terkirim, `2` gagal |
| `hsn` | Jumlah hotspot yang berhasil terkirim |
| `ip` | IP lokal robot |

---

## Hotspot -> Firebase

Task terpisah di **core 0** mengecek suhu objek tiap `HOTSPOT_JEDA_MS`. Jika `suhu >= SUHU_KIRIM_HOTSPOT` (default 45 °C), robot mengirim HTTP `PATCH` ke `firebaseURL`:

```json
{"hotspot": true}
```

---

## Log microSD

File `/data.csv` dibuat otomatis dan diisi tiap 5 detik (ditunda saat slider servo sedang digeser):

```csv
timestamp,object_c,ambient_c,motor,lengan,capit
2026-12-08 10:30:00,36.52,29.10,STOP,140,20
```

---

## Failsafe

- Tidak ada perintah gerak > `MOTOR_TIMEOUT_MS` -> motor berhenti.
- Koneksi MQTT terputus -> motor berhenti seketika, lalu robot mencoba tersambung ulang tiap 3 detik.
- Jika WiFi putus, robot mencoba reconnect tiap 15 detik.

---

## Debug via Serial Monitor

Buka Serial Monitor (**115200 baud**) dan kirim perintah yang sama dengan protokol di atas (mis. `F`, `S`, `A90`, `?`). Perintah `?` menampilkan status RTC, MLX90614, microSD, WiFi, MQTT, motor, dan servo.

---

## Struktur Repo

```
.
├── garuda_robot.ino   # Firmware ESP32 (file ini)
├── dashboard.html     # Dashboard kontrol (dihosting lewat GitHub)
└── README.md
```

> Sesuaikan nama file dengan isi repo kamu.

---

## Catatan

- `netClient.setInsecure()` dipakai agar TLS tidak memvalidasi sertifikat. Untuk keamanan lebih baik, pasang sertifikat CA broker.
- Jika RTC kehilangan daya, waktu diatur dari waktu kompilasi lalu disinkronkan ulang via NTP saat WiFi tersambung.
- Sensor yang belum terpasang (MLX90614, RTC, microSD) tidak membuat robot berhenti; datanya tampil sebagai `--` / `null`.

## Lisensi

Tambahkan lisensi sesuai kebutuhan (mis. MIT).
