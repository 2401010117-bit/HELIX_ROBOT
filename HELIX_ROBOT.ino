#define MQTT_TLS 1
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <HTTPClient.h>
#include <SPI.h>
#include <SD.h>
#include <RTClib.h>
#include <Adafruit_MLX90614.h>
#include <ESP32Servo.h>
#include <PubSubClient.h>
#if MQTT_TLS
#include <WiFiClientSecure.h>
#endif
// ========= WIFI =========
const char* HOSTNAME = "garuda";
const char* AP_NAMA  = "GARUDA-Setup";
const char* AP_PASS  = "garuda123";
#define PIN_TOMBOL_WIFI 0
const unsigned long TAHAN_WIFI_MS = 3000;

// ========= MQTT=========
const char* MQTT_HOST = "w6412b26.ala.asia-southeast1.emqxsl.com";
#if MQTT_TLS
const int   MQTT_PORT = 8883;
#else
const int   MQTT_PORT = 1883;
#endif
const char* MQTT_USER = "garuda";
const char* MQTT_PASS = "helix24";
const char* TOPIK_CMD    = "garudaiot/team10-k7x2/cmd";
const char* TOPIK_STATUS = "garudaiot/team10-k7x2/status";

// ========= FIREBASE (lomba GARUDA) =========
const char* firebaseURL =
  "https://garudaoperationiot-default-rtdb.asia-southeast1.firebasedatabase.app/missions/team10.json";

const unsigned long HOTSPOT_JEDA_MS = 1000;
const float SUHU_KIRIM_HOTSPOT = 45.0;        // hotspot hanya dikirim kalau suhu objek MLX >= 45 C

const long  GMT_OFFSET_DETIK = 7 * 3600;            
const char* NTP_SERVER1 = "pool.ntp.org";
const char* NTP_SERVER2 = "time.google.com";
const unsigned long NTP_ULANG_MS = 6UL * 3600UL * 1000UL;

#if MQTT_TLS
WiFiClientSecure netClient;
#else
WiFiClient netClient;
#endif
PubSubClient mqtt(netClient);
RTC_DS3231 rtc;
Adafruit_MLX90614 mlx = Adafruit_MLX90614();
Servo servoLengan, servoCapit;

// ========= PIN =========
#define ENA 32
#define IN1 33
#define IN2 25
#define IN3 26
#define IN4 27
#define ENB 14

#define SD_CS 5
#define SERVO_LENGAN_PIN 16
#define SERVO_CAPIT_PIN  13

// ========= KECEPATAN: 4 MODE (F1-F4) =========
const int SPEED_MODE[4] = {100, 150, 200, 255};
// Kecepatan BELOK DI TEMPAT (kiri/kanan) tiap mode F1-F4. Dibuat lebih pelan dari SPEED_MODE.
// Kalau masih laju, kecilkan angkanya. Kalau motor berdengung dan tidak mau berputar, naikkan.
const int SPEED_PUTAR[4] = {100, 150, 180, 220};
const int MODE_AWAL = 2;
int fmode = MODE_AWAL;
int speedFull = 150, speedTurn = 60, speedMundur = 150, speedPutar = 100;

// Motor otomatis berhenti kalau dashboard tidak mengirim perintah selama waktu ini
// (dinaikkan dari 700 ke 1000 ms karena lewat internet jedanya tidak serapi WiFi lokal)
const unsigned long MOTOR_TIMEOUT_MS = 1000;

// ========= SERVO: posisi awal dan batas =========
const int START_LENGAN = 140;
const int LENGAN_MIN = 0;
const int LENGAN_MAX = 180;

const int START_CAPIT = 20;
const int CAPIT_MIN = 20;
const int CAPIT_MAX = 90;

const int SERVO_MIN_US = 500;
const int SERVO_MAX_US = 2400;

const unsigned long LOG_INTERVAL_MS = 5000;
const unsigned long SENSOR_MS       = 1000;
const char* LOG_FILE = "/data.csv";

// ========= PWM MOTOR (core 2.x dan 3.x) =========
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  #define PWM_ATTACH(pin, ch) ledcAttachChannel(pin, 1000, 8, ch)
  #define PWM_WRITE(pin, ch, duty) ledcWrite(pin, duty)
#else
  #define PWM_ATTACH(pin, ch) do { ledcSetup(ch, 1000, 8); ledcAttachPin(pin, ch); } while (0)
  #define PWM_WRITE(pin, ch, duty) ledcWrite(ch, duty)
#endif
#define CH_A 14
#define CH_B 15

void pwmMotor(int a, int b) {
  PWM_WRITE(ENA, CH_A, a);
  PWM_WRITE(ENB, CH_B, b);
}

// ========= STATE =========
bool rtcOK = false, mlxOK = false, sdOK = false;
bool sdTulisGagal = false;
unsigned long sdCount = 0;
bool motorJalan = false;
String lastCmdStr = "-";
bool wifiWasOK = false;
bool mqttWasOK = false;
volatile int hsStatus = 0;            // 0 = belum mengirim, 1 = terkirim, 2 = gagal
volatile unsigned long hsCount = 0;   // jumlah pengiriman hotspot yang berhasil
unsigned long lastMotorCmdMs = 0;

int angLengan = START_LENGAN, angCapit = START_CAPIT;   // sudut terakhir yang diperintahkan
unsigned long lastServoCmdMs = 0;

float lastObj = NAN, lastAmb = NAN;
unsigned long lastLog = 0, lastSensor = 0, lastWifiTry = 0, lastPush = 0, lastMqttTry = 0;

bool ntpSudah = false;
unsigned long lastNtpCek = 0, lastRtcSet = 0;

String rxSer = "";
unsigned long lastRxSer = 0;

// ====== Gerakan ======
void maju() {
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW);
  pwmMotor(speedFull, speedFull);
  motorJalan = true;
}
void mundur() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, HIGH);
  digitalWrite(IN3, LOW); digitalWrite(IN4, HIGH);
  pwmMotor(speedMundur, speedMundur);
  motorJalan = true;
}
void kiri() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, HIGH);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW);
  pwmMotor(speedPutar, speedPutar);
  motorJalan = true;
}
void kanan() {
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW); digitalWrite(IN4, HIGH);
  pwmMotor(speedPutar, speedPutar);
  motorJalan = true;
}
void berhenti() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW); digitalWrite(IN4, LOW);
  pwmMotor(0, 0);
  motorJalan = false;
}
void majuKanan() {
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW);
  pwmMotor(speedFull, speedTurn);
  motorJalan = true;
}
void majuKiri() {
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW);
  pwmMotor(speedTurn, speedFull);
  motorJalan = true;
}
void mundurKanan() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, HIGH);
  digitalWrite(IN3, LOW); digitalWrite(IN4, HIGH);
  pwmMotor(speedMundur, speedTurn);
  motorJalan = true;
}
void mundurKiri() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, HIGH);
  digitalWrite(IN3, LOW); digitalWrite(IN4, HIGH);
  
  pwmMotor(speedTurn, speedMundur);
  motorJalan = true;
}

void setSpeedMode(int m) {
  fmode = constrain(m, 1, 4);
  speedFull = speedMundur = SPEED_MODE[fmode - 1];
  speedTurn = speedFull * 40 / 100;
  speedPutar = SPEED_PUTAR[fmode - 1];
  Serial.printf("Mode F%d | full %d | turn %d | putar %d\n", fmode, speedFull, speedTurn, speedPutar);
}

// ====== Servo: langsung ke sudut dari slider ======
void setLengan(int a) {
  angLengan = constrain(a, LENGAN_MIN, LENGAN_MAX);
  servoLengan.write(angLengan);
  lastServoCmdMs = millis();
}

void setCapit(int a) {
  angCapit = constrain(a, CAPIT_MIN, CAPIT_MAX);
  servoCapit.write(angCapit);
  lastServoCmdMs = millis();
}

// Servo dianggap sedang bergerak sebentar setelah perintah terakhir
bool servoBergerak() {
  return millis() - lastServoCmdMs < 300;
}

// ====== HOTSPOT -> FIREBASE ======
// Fungsi mengirim data hotspot ke Firebase (sama dengan kode yang sudah dites)
void kirimDataHotspot() {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.begin(firebaseURL);
    http.addHeader("Content-Type", "application/json");
    String data = "{\"hotspot\":true}";

    int httpResponseCode = http.PATCH(data);
    hsStatus = (httpResponseCode >= 200 && httpResponseCode < 300) ? 1 : 2;   // catat hasil untuk dashboard
    if (hsStatus == 1) hsCount++;

    if (httpResponseCode > 0) {
      Serial.print("HTTP Response: ");
      Serial.println(httpResponseCode);

      Serial.println("Hotspot berhasil dikirim!");
      Serial.println(http.getString());
    }
    else {
      Serial.print("Gagal mengirim data: ");
      Serial.println(httpResponseCode);
    }

    http.end();

  } else {
    Serial.println("WiFi tidak terhubung!");
  }
}

// Task hotspot: jalan di core 0 supaya loop() robot tidak tertahan
// Data hanya dikirim kalau suhu objek MLX90614 sudah mencapai SUHU_KIRIM_HOTSPOT
void taskHotspot(void* param) {
  for (;;) {
    float suhu = lastObj;   // dibaca sekali supaya konsisten
    if (mlxOK && !isnan(suhu) && suhu >= SUHU_KIRIM_HOTSPOT) {
      kirimDataHotspot();
    }
    vTaskDelay(HOTSPOT_JEDA_MS / portTICK_PERIOD_MS);
  }
}

// ====== Status JSON (hanya yang dipakai dashboard) ======
String getTimestamp();   // didefinisikan di bawah

String buildStatus() {
  String j;
  j.reserve(400);
  j += "{\"waktu\":\""; j += getTimestamp(); j += "\"";
  j += ",\"obj\":";   j += (isnan(lastObj) ? String("null") : String(lastObj, 2));
  j += ",\"amb\":";   j += (isnan(lastAmb) ? String("null") : String(lastAmb, 2));
  j += ",\"sd\":";    j += ((sdOK && !sdTulisGagal) ? "1" : "0");
  j += ",\"sdn\":";   j += String(sdCount);
  j += ",\"fmode\":"; j += String(fmode);
  j += ",\"lengan\":"; j += String(angLengan);
  j += ",\"capit\":";  j += String(angCapit);
  j += ",\"lmin\":";  j += String(LENGAN_MIN);
  j += ",\"lmax\":";  j += String(LENGAN_MAX);
  j += ",\"cmin\":";  j += String(CAPIT_MIN);
  j += ",\"cmax\":";  j += String(CAPIT_MAX);
  j += ",\"hs\":";    j += String((int)hsStatus);
  j += ",\"hsn\":";   j += String((unsigned long)hsCount);
  j += ",\"ip\":\"";  j += WiFi.localIP().toString(); j += "\"}";
  return j;
}

void failsafeStop() {
  if (motorJalan) { berhenti(); Serial.println("Failsafe: koneksi kontrol terputus, motor stop"); }
}

void cekFailsafeMotor() {
  if (motorJalan && millis() - lastMotorCmdMs > MOTOR_TIMEOUT_MS) {
    berhenti();
    Serial.println("Failsafe: tidak ada perintah dari dashboard, motor stop");
  }
}

// Kirim status ke dashboard lewat MQTT: lebih sering saat robot sedang bergerak
void pushStatusMQTT() {
  if (!mqtt.connected()) return;
  unsigned long pushEvery = (motorJalan || servoBergerak()) ? 200 : 1000;
  if (millis() - lastPush >= pushEvery) {
    lastPush = millis();
    String j = buildStatus();
    mqtt.publish(TOPIK_STATUS, j.c_str());
  }
}

// ====== RTC / SD ======
// Kalau RTC tidak ada, mengembalikan "RTC-ERROR" (dashboard menampilkan "--")
String getTimestamp() {
  if (!rtcOK) return "RTC-ERROR";
  DateTime n = rtc.now();
  if (n.year() < 2020) return "RTC-ERROR";
  char buf[24];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
           n.year(), n.month(), n.day(), n.hour(), n.minute(), n.second());
  return String(buf);
}

void initSD() {
  if (!SD.begin(SD_CS, SPI, 4000000)) { Serial.println("SD tidak ada"); return; }
  if (!SD.exists(LOG_FILE)) {
    File f = SD.open(LOG_FILE, FILE_WRITE);
    if (!f) { Serial.println("SD tidak bisa menulis"); return; }
    f.println("timestamp,object_c,ambient_c,motor,lengan,capit");
    f.close();
  }
  sdOK = true;
  Serial.println("SD OK");
}

bool logToSD(const String &line) {
  File f = SD.open(LOG_FILE, FILE_APPEND);
  if (!f) return false;
  size_t n = f.println(line);
  f.close();
  return n > 0;
}

void printStatus() {
  Serial.println("===== STATUS =====");
  Serial.printf("RTC   : %s | %s\n", rtcOK ? "OK" : "--", getTimestamp().c_str());
  Serial.printf("MLX   : %s | obj %.2f C, amb %.2f C\n", mlxOK ? "OK" : "--", lastObj, lastAmb);
  Serial.printf("SD    : %s\n", (sdOK && !sdTulisGagal) ? "OK" : "--");
  Serial.printf("WiFi  : %s | %s | IP %s\n", WiFi.status() == WL_CONNECTED ? "tersambung" : "belum", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
  Serial.printf("MQTT  : %s | %s:%d\n", mqtt.connected() ? "tersambung" : "belum", MQTT_HOST, MQTT_PORT);
  Serial.printf("Motor : %s | mode F%d | full %d\n", motorJalan ? "JALAN" : "STOP", fmode, speedFull);
  Serial.printf("Servo : lengan %d | capit %d\n", angLengan, angCapit);
  Serial.println("==================");
}

// ====== Proses perintah ======
void catatGerak() {
  lastMotorCmdMs = millis();
}

void prosesPerintah(String d) {
  d.trim();
  if (d.length() == 0) return;

  // 1. Diagonal dulu
  if (d == "FL" || d == "LF" || d == "H")      { catatGerak(); majuKiri(); }
  else if (d == "FR" || d == "RF" || d == "G") { catatGerak(); majuKanan(); }
  else if (d == "BL" || d == "LB" || d == "J") { catatGerak(); mundurKiri(); }
  else if (d == "BR" || d == "RB" || d == "I") { catatGerak(); mundurKanan(); }

  // 2. Tunggal
  else if (d == "F") { catatGerak(); maju(); }
  else if (d == "B") { catatGerak(); mundur(); }
  else if (d == "L") { catatGerak(); kiri(); }
  else if (d == "R") { catatGerak(); kanan(); }

  // 3. Berhenti
  else if (d == "S") { berhenti(); }

  // 4. Mode kecepatan F1-F4
  else if (d.length() == 1 && d[0] >= '1' && d[0] <= '4') setSpeedMode(d[0] - '0');

  // 5. Servo dari slider: A<sudut> = lengan, C<sudut> = capit (mis. A120, C45)
  else if (d.length() >= 2 && (d[0] == 'A' || d[0] == 'C') && isDigit(d[1])) {
    int a = d.substring(1).toInt();
    if (d[0] == 'A') setLengan(a);
    else             setCapit(a);
  }

  // 6. Status
  else if (d == "?") printStatus();

  // 7. Beberapa karakter sekaligus: pakai yang terakhir
  else if (d.length() > 1) prosesPerintah(String(d[d.length() - 1]));
}

// Hanya terima 1-4 karakter huruf/angka/'?'
bool cmdValid(const String &c) {
  if (c.length() < 1 || c.length() > 4) return false;
  for (unsigned int i = 0; i < c.length(); i++) {
    char ch = c[i];
    if (!isAlphaNumeric(ch) && ch != '?') return false;
  }
  return true;
}

void terimaPerintah(const String &c, const char* sumber) {
  if (c != lastCmdStr) {                 // cetak hanya kalau berubah
    lastCmdStr = c;
    if (c[0] != 'A' && c[0] != 'C') Serial.printf("%s: '%s'\n", sumber, c.c_str());   // perintah slider terlalu sering
  }
  prosesPerintah(c);
}

void bacaSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    lastRxSer = millis();
    if (c == '\n' || c == '\r') {
      if (rxSer.length()) { terimaPerintah(rxSer, "SERIAL"); rxSer = ""; }
    } else if (rxSer.length() < 8) {
      rxSer += c;
    }
  }
  if (rxSer.length() && millis() - lastRxSer > 20) {
    terimaPerintah(rxSer, "SERIAL");
    rxSer = "";
  }
}

// ====== MQTT ======
// Dipanggil tiap pesan masuk di topik perintah
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  if (length < 1 || length > 4) return;
  String c;
  for (unsigned int i = 0; i < length; i++) c += (char)payload[i];
  if (cmdValid(c)) terimaPerintah(c, "MQTT");
}

// Tanpa memblokir lama: kalau putus, motor distop dulu, baru mencoba sambung ulang tiap 3 detik
void mqttMaintain() {
  if (mqtt.connected()) {
    mqttWasOK = true;
    mqtt.loop();
    return;
  }
  if (mqttWasOK) {
    mqttWasOK = false;
    failsafeStop();                         // koneksi kontrol putus -> motor berhenti seketika
    Serial.println("MQTT terputus");
  }
  if (WiFi.status() != WL_CONNECTED) return;
  if (millis() - lastMqttTry < 3000) return;
  lastMqttTry = millis();

  String cid = "garuda-robot-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  bool ok = (strlen(MQTT_USER) > 0) ? mqtt.connect(cid.c_str(), MQTT_USER, MQTT_PASS)
                                    : mqtt.connect(cid.c_str());
  if (ok) {
    mqtt.subscribe(TOPIK_CMD, 0);
    mqttWasOK = true;
    Serial.println("MQTT tersambung");
  } else {
    Serial.printf("MQTT gagal, kode %d\n", mqtt.state());
  }
}

// ====== WiFi lewat WiFiManager ======
// Dipanggil saat portal pengaturan WiFi terbuka
void infoPortal(WiFiManager* w) {
  Serial.println("Portal WiFi terbuka: sambung ke WiFi 'GARUDA-Setup', lalu buka 192.168.4.1");
}

void setupWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);

  WiFiManager wm;
  wm.setAPCallback(infoPortal);
  wm.setConnectTimeout(15);           // coba WiFi tersimpan selama 15 detik
  wm.setConfigPortalTimeout(180);     // portal terbuka 3 menit, lalu robot lanjut tanpa WiFi
  Serial.println("WiFi menyambung (WiFi tersimpan, atau buka portal kalau belum ada)...");
  bool ok = wm.autoConnect(AP_NAMA, AP_PASS);

  if (ok && WiFi.status() == WL_CONNECTED) {
    wifiWasOK = true;
    Serial.print("WiFi OK: ");
    Serial.print(WiFi.SSID());
    Serial.print(" | IP robot: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi belum tersambung. Tahan tombol BOOT 3 detik untuk membuka portal pengaturan.");
  }
  WiFi.setSleep(false);   // matikan hemat daya WiFi supaya respons perintah cepat
}

// Tahan tombol BOOT 3 detik (setelah robot menyala) untuk mengganti WiFi tanpa mengubah kode
void bukaPortalWiFi() {
  berhenti();
  if (mqtt.connected()) mqtt.disconnect();
  mqttWasOK = false;
  Serial.println("Membuka portal WiFi...");

  WiFiManager wm;
  wm.setAPCallback(infoPortal);
  wm.setConfigPortalTimeout(180);
  bool ok = wm.startConfigPortal(AP_NAMA, AP_PASS);

  if (!ok) {                          // portal ditutup tanpa memilih: kembali ke WiFi lama
    WiFi.mode(WIFI_STA);
    WiFi.begin();
    Serial.println("Portal ditutup, kembali ke WiFi lama");
  } else {
    Serial.print("WiFi baru tersimpan: ");
    Serial.println(WiFi.SSID());
  }
  wifiWasOK = false;                  // supaya NTP disinkron ulang
  WiFi.setSleep(false);
}

void cekTombolWiFi() {
  static unsigned long mulai = 0;
  if (digitalRead(PIN_TOMBOL_WIFI) == LOW) {
    if (mulai == 0) mulai = millis();
    else if (millis() - mulai >= TAHAN_WIFI_MS) {
      mulai = 0;
      bukaPortalWiFi();
    }
  } else {
    mulai = 0;
  }
}

void wifiMaintain() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiWasOK) {
      wifiWasOK = true;
      Serial.print("WiFi tersambung. IP robot: ");
      Serial.println(WiFi.localIP());
      configTime(GMT_OFFSET_DETIK, 0, NTP_SERVER1, NTP_SERVER2);   // sinkron ulang NTP (diam-diam)
    }
    return;
  }
  wifiWasOK = false;
  if (millis() - lastWifiTry < 15000) return;
  lastWifiTry = millis();
  Serial.println("WiFi belum tersambung, mencoba lagi...");
  WiFi.reconnect();
}

// ====== Waktu RTC mengikuti NTP (diam, tanpa tulisan di Serial Monitor) ======
// NTP berjalan di latar belakang. Begitu jam internet sudah ada, RTC disetel sama dengan
// jam sekarang (WIB), lalu disetel ulang tiap NTP_ULANG_MS.
void cekNTP() {
  if (millis() - lastNtpCek < 2000) return;
  lastNtpCek = millis();
  if (!rtcOK) return;

  time_t now = time(nullptr);
  if (now < 1700000000L) return;                       // jam internet belum didapat

  if (ntpSudah && millis() - lastRtcSet < NTP_ULANG_MS) return;

  struct tm t;
  localtime_r(&now, &t);                                // sudah memakai zona WIB dari configTime
  rtc.adjust(DateTime(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec));
  ntpSudah = true;
  lastRtcSet = millis();
}

// ====== SETUP ======
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== GARUDA Robot (IoT: MQTT + Firebase + WiFiManager) ===");

  pinMode(PIN_TOMBOL_WIFI, INPUT_PULLUP);
  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);
  PWM_ATTACH(ENA, CH_A);
  PWM_ATTACH(ENB, CH_B);
  berhenti();
  setSpeedMode(MODE_AWAL);

  // Servo langsung diberi posisi awal (lengan 140, capit 20)
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  servoLengan.setPeriodHertz(50);
  servoCapit.setPeriodHertz(50);
  servoLengan.attach(SERVO_LENGAN_PIN, SERVO_MIN_US, SERVO_MAX_US);
  servoCapit.attach(SERVO_CAPIT_PIN, SERVO_MIN_US, SERVO_MAX_US);
  servoLengan.write(angLengan);
  servoCapit.write(angCapit);

  Wire.begin(21, 22);
  rtcOK = rtc.begin();
  if (rtcOK && rtc.lostPower()) rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
  mlxOK = mlx.begin();
  initSD();

  setupWiFi();
  configTime(GMT_OFFSET_DETIK, 0, NTP_SERVER1, NTP_SERVER2);

  // MQTT
#if MQTT_TLS
  netClient.setInsecure();
#endif
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(mqttCallback);
  mqtt.setBufferSize(768);                 
  mqtt.setKeepAlive(10);
  mqtt.setSocketTimeout(2);                

  // Task hotspot di core 0 (loop Arduino jalan di core 1)
  xTaskCreatePinnedToCore(taskHotspot, "hotspot", 10240, NULL, 1, NULL, 0);

  Serial.setTimeout(50);
  printStatus();
}

// ====== LOOP ======
void loop() {
  bacaSerial();
  cekTombolWiFi();
  wifiMaintain();
  mqttMaintain();
  cekNTP();
  cekFailsafeMotor();
  pushStatusMQTT();

  // Baca suhu untuk tampilan dashboard (di luar rentang MLX90614 dianggap tidak ada)
  if (millis() - lastSensor >= SENSOR_MS) {
    lastSensor = millis();
    lastObj = mlxOK ? mlx.readObjectTempC() : NAN;
    lastAmb = mlxOK ? mlx.readAmbientTempC() : NAN;
    if (lastObj < -40 || lastObj > 380) lastObj = NAN;
    if (lastAmb < -40 || lastAmb > 125) lastAmb = NAN;
  }

  // Log ke microSD, ditunda selama slider sedang digeser supaya tidak mengganggu servo
  if (millis() - lastLog >= LOG_INTERVAL_MS && !servoBergerak()) {
    lastLog = millis();
    if (sdOK) {
      String line = getTimestamp() + "," + String(lastObj, 2) + "," + String(lastAmb, 2) + "," +
                    String(motorJalan ? "JALAN" : "STOP") + "," +
                    String(angLengan) + "," + String(angCapit);
      sdTulisGagal = !logToSD(line);
      if (!sdTulisGagal) sdCount++;
    }
  }
}