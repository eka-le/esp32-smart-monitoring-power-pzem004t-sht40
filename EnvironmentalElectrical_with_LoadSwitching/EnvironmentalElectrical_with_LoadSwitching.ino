// BLYNK TOKEN
#define BLYNK_TEMPLATE_ID "TMPL6K--uEg7T"
#define BLYNK_TEMPLATE_NAME "MASUKKAN_TEMPLATE_NAME"
#define BLYNK_AUTH_TOKEN " MASUKKAN_AUTH_TOKEN"

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <SensirionI2cSht4x.h>
#include <PZEM004Tv30.h>
#include <math.h> 
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <BlynkSimpleEsp32.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>

// --- KONFIGURASI PIN I2C SHT40 (I2C1 / Wire1) ---
#define SHT_SDA_PIN 19
#define SHT_SCL_PIN 23

// --- KONFIGURASI WIFI & TELEGRAM ---
#define WIFI_SSID "MASUKAN_NAMA_WIFI_ANDA"          
#define WIFI_PASSWORD " MASUKKAN_SANDI_WIFI_ANDA "  
#define BOT_TOKEN "MASUKKAN_TOKEN_BOT_ANDA"
#define DEFAULT_CHAT_ID "MASUKKAN_CHAT_ID_ANDA 
// ------------------------------------

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
// OLED tetap menggunakan bus default (Wire pada GPIO 21 & 22)
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// SHT40 menggunakan objek driver
SensirionI2cSht4x sht4;

#if !defined(PZEM_RX_PIN) && !defined(PZEM_TX_PIN)
#define PZEM_RX_PIN 16
#define PZEM_TX_PIN 17
#endif
PZEM004Tv30 pzem(Serial2, PZEM_RX_PIN, PZEM_TX_PIN);

// ======================= KONFIGURASI RELAY & TELEGRAM =======================
#define RELAY_PIN 32            
#define RELAY_KIPAS 18 

// --- VARIABEL UNTUK TRIPPING DATA ---
float lastTripVoltage = 0.0;
float lastTripCurrent = 0.0;
float lastTripPower = 0.0;
String lastKnownChatId = DEFAULT_CHAT_ID; 

float MAX_CURRENT_LIMIT = 1.20; 
float KIPAS_TEMP_LIMIT = 32.0; // Dynamic Threshold Suhu Kipas (Default: 32.0 C)
bool isSystemTripped = false;
bool isTrippedByWiFi = false; 
bool isKipasManual = false;

// ============================================================================
const float SHT_TEMP_OFFSET = 0.0; 
const float SHT_HUM_OFFSET  = -4.0;  

float voltage = 0.0, current = 0.0, power = 0.0, va = 0.0, var = 0.0, pf = 0.0, frequency = 0.0, energy = 0.0;
float finalTemp = 0.0, finalHum = 0.0;

// --- VARIABEL TIMER NON-BLOCKING ---
unsigned long lastSensorRead = 0;
unsigned long timerInterval = 0;
unsigned long lastTelegramCheck = 0;
unsigned long lastBlynkPush = 0;       

const unsigned long sensorInterval = 1000;    // Baca sensor tiap 1 detik
const unsigned long blynkInterval = 2000;     // Kirim Blynk tiap 2 detik
const unsigned long telegramInterval = 5000;  // Cek Telegram tiap 5 detik (agar tidak blocking)
int oledPage = 0; 

WiFiClientSecure secured_client;
UniversalTelegramBot bot(BOT_TOKEN, secured_client);

void handleRelay() {
  if (WiFi.status() != WL_CONNECTED) {
    if (!isSystemTripped) {
      isSystemTripped = true;
      isTrippedByWiFi = true;
      Serial.println(F("WiFi Terputus! Semua relay dimatikan demi keamanan."));
    }
  } 
  else if (WiFi.status() == WL_CONNECTED && isTrippedByWiFi && current <= MAX_CURRENT_LIMIT) {
    isSystemTripped = false;
    isTrippedByWiFi = false;
    Serial.println(F("WiFi Terhubung Kembali! Aliran listrik dinyalakan otomatis."));
  }
}

void handleNewMessages(int numNewMessages) {
  for (int i = 0; i < numNewMessages; i++) {
    String chat_id = String(bot.messages[i].chat_id);
    String text = bot.messages[i].text;
    String from_name = bot.messages[i].from_name;
    lastKnownChatId = chat_id; 
    text.toLowerCase();

    if (text == "/start" || text == "/help") {
      String welcome = "Halo " + from_name + ",\n";
      welcome += "Berikut adalah perintah untuk mengendalikan beban skripsi Anda:\n\n";
      welcome += "📊 */status* : Melihat data sensor listrik & lingkungan.\n";
      welcome += "⚙️ */setlimit [nilai]* : Mengatur batas arus baru (Contoh: /setlimit 0.50).\n";
      welcome += "🌡️ */settemp [nilai]* : Mengatur batas suhu kipas otomatis (Contoh: /settemp 30.0).\n";
      welcome += "🔄 */reset* : Menghubungkan kembali listrik setelah status Overcurrent.\n";
      welcome += "🌀 *KENDALI KIPAS MANUAL:*\n";
      welcome += "▶️ */kipason* : Menyalakan kipas secara paksa.\n";
      welcome += "⏹ */kipasoff* : Mematikan kipas secara paksa.\n";
      welcome += "🤖 */kipasauto* : Mengembalikan kendali otomatis.";
      bot.sendMessage(chat_id, welcome, "Markdown");
    }
    else if (text == "/status") {
      String msg = "======= DATA TELEMETRI =======\n";
      msg += "🌡️ Lingkungan: " + String(finalTemp, 1) + " C | " + String(finalHum, 1) + " %\n";
      msg += "⚡ Listrik: " + String(voltage, 1) + " V | " + String(current, 2) + " A | " + String(power, 1) + " W\n";
      msg += "🔌 Daya Lain: " + String(va, 1) + " VA | " + String(var, 1) + " VAR | PF: " + String(pf, 2) + "\n";
      msg += "📈 Batas Aman Arus: " + String(MAX_CURRENT_LIMIT, 2) + " A\n";
      msg += "🌡️ Batas Suhu Kipas: " + String(KIPAS_TEMP_LIMIT, 1) + " C\n";
      msg += "🛡️ Status: " + String(isSystemTripped ? "⚠️ TERPUTUS (Overcurrent/WiFi)" : "✅ AMAN") + "\n";
      msg += "❄️ Mode Kipas: " + String(isKipasManual ? "🛠️ MANUAL" : "🤖 OTOMATIS") + "\n";
      msg += "🌀 Status Kipas: " + String((digitalRead(RELAY_KIPAS) == LOW) ? "🟢 NYALA" : "🔴 MATI");
      
      if (isSystemTripped && !isTrippedByWiFi) {
        msg += "\n🚨 *PENYEBAB TRIP TERAKHIR:*\n";
        msg += "⚡ Arus: *" + String(lastTripCurrent, 2) + " A*\n";
        msg += "🔌 Daya: *" + String(lastTripPower, 1) + " W*\n";
        msg += "🔋 Tegangan: *" + String(lastTripVoltage, 1) + " V*\n";
      }      
      bot.sendMessage(chat_id, msg, "Markdown");
    }
    else if (text.startsWith("/setlimit")) {
      String valueStr = text.substring(10); 
      float newLimit = valueStr.toFloat();
      if (newLimit > 0.0) {
        MAX_CURRENT_LIMIT = newLimit;
        bot.sendMessage(chat_id, "✅ Batas arus berhasil diubah menjadi: *" + String(MAX_CURRENT_LIMIT, 2) + " A*", "Markdown");
      } else {
        bot.sendMessage(chat_id, "❌ Format salah. Contoh penggunaan: /setlimit 1.50", "Markdown");
      }
    }
    else if (text.startsWith("/settemp")) {
      String valueStr = text.substring(9); 
      float newTempLimit = valueStr.toFloat();
      if (newTempLimit > 10.0 && newTempLimit < 80.0) {
        KIPAS_TEMP_LIMIT = newTempLimit;
        bot.sendMessage(chat_id, "✅ Batas suhu kipas berhasil diubah menjadi: *" + String(KIPAS_TEMP_LIMIT, 1) + " °C*\n(Kipas nyala pada ≥ " + String(KIPAS_TEMP_LIMIT, 1) + "°C & mati pada < " + String(KIPAS_TEMP_LIMIT - 1.0, 1) + "°C)", "Markdown");
      } else {
        bot.sendMessage(chat_id, "❌ Format salah atau nilai di luar jangkauan aman. Contoh: /settemp 30.5", "Markdown");
      }
    }
    else if (text == "/reset") {
      if (isSystemTripped) {
        isSystemTripped = false;
        isTrippedByWiFi = false;
        digitalWrite(RELAY_PIN, LOW); 
        bot.sendMessage(chat_id, "🔄 Sistem telah direset. Semua aliran listrik kembali NORMAL.", "Markdown");
      } else {
        bot.sendMessage(chat_id, "ℹ️ Sistem tidak sedang dalam kondisi Terputus.", "Markdown");
      }
    }
    else if (text == "/kipason") {
      if (!isSystemTripped) {
        isKipasManual = true;
        digitalWrite(RELAY_KIPAS, LOW); 
        bot.sendMessage(chat_id, "🌀 Kipas berhasil dinyalakan (Mode Manual aktif).", "Markdown");
      } else {
        bot.sendMessage(chat_id, "⚠️ Gagal: Sistem sedang TRIP (Overcurrent). Lakukan /reset terlebih dahulu.", "Markdown");
      }
    }
    else if (text == "/kipasoff") {
      if (!isSystemTripped) {
        isKipasManual = true; 
        digitalWrite(RELAY_KIPAS, HIGH); 
        bot.sendMessage(chat_id, "⏹️ Kipas berhasil dimatikan (Mode Manual aktif).", "Markdown");
      } else {
        bot.sendMessage(chat_id, "ℹ️ Kipas memang sedang mati karena sistem TRIP.", "Markdown");
      }
    }
    else if (text == "/kipasauto") {
      isKipasManual = false;
      bot.sendMessage(chat_id, "🤖 Mode Otomatis aktif kembali. Kipas mengikuti ambang batas suhu *" + String(KIPAS_TEMP_LIMIT, 1) + "°C*.", "Markdown");
    }
  }
}

void setup() {
  Serial.begin(115200);

  // 1. Inisialisasi Bus I2C Default untuk OLED (SDA: 21, SCL: 22)
  Wire.begin(); 
  Wire.setClock(100000);

  // 2. Inisialisasi Bus I2C Kedua untuk SHT40 (SDA: 19, SCL: 23)
  Wire1.begin(SHT_SDA_PIN, SHT_SCL_PIN);
  Wire1.setClock(100000);

  pinMode(RELAY_PIN, OUTPUT);
  pinMode(RELAY_KIPAS, OUTPUT);
  
  // Kontak Relay Active-LOW (HIGH = OFF / Memutus, LOW = ON / Terhubung)
  digitalWrite(RELAY_PIN, HIGH); 
  digitalWrite(RELAY_KIPAS, HIGH);

  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) { 
    Serial.println(F("Gagal mendeteksi OLED!"));
    while(1);
  }
  
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(0, 10);
  display.println(F("Menghubungkan WiFi..."));
  display.display();

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long startAttemptTime = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 10000) {
    delay(500);
    Serial.print(".");
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println(F("\nWiFi Terhubung!"));
    Blynk.config(BLYNK_AUTH_TOKEN); 
    Blynk.connect();
    
    digitalWrite(RELAY_PIN, LOW); 
  } else {
    Serial.println(F("\nGagal menghubungkan WiFi. Lanjut tanpa Blynk."));
  }

  secured_client.setInsecure(); 
  
  display.clearDisplay();
  display.setCursor(10, 25);
  display.println(F("SYSTEM CALIBRATED"));
  display.display();
  delay(1500);

  // Hubungkan driver SHT40 ke instance Wire1
  sht4.begin(Wire1, 0x44);
}

void loop() {
  if (WiFi.status() == WL_CONNECTED) {
    Blynk.run();
  }

  handleRelay();

  // ======================= BACA SENSOR & KALIBRASI (TIAP 1 DETIK) =======================
  if (millis() - lastSensorRead >= sensorInterval) {
    lastSensorRead = millis();

    // 1. Baca Sensor SHT4x (melalui Wire1)
    float rawTemp = 0.0, rawHum = 0.0;
    int shtError = sht4.measureHighPrecision(rawTemp, rawHum);
    finalTemp = (shtError == 0) ? (rawTemp + SHT_TEMP_OFFSET) : -99.9;
    finalHum  = (shtError == 0) ? (rawHum + SHT_HUM_OFFSET) : -99.9;

    // 2. Baca Sensor PZEM-004T
    float pzemVolt = pzem.voltage();
    float pzemCurr = pzem.current();
    float pzemPow  = pzem.power();
    float pzemPf   = pzem.pf();
    energy         = pzem.energy();
    frequency      = pzem.frequency();

    // Pengaman lengkap jika ada salah satu pembacaan yang NaN atau tegangan mati
    if (isnan(pzemVolt) || isnan(pzemCurr) || isnan(pzemPow) || isnan(pzemPf) || pzemVolt < 50.0) {
      voltage = 0.0; current = 0.0; power = 0.0; va = 0.0; var = 0.0; frequency = 0.0; pf = 0.0;
    } else {
      voltage = pzemVolt * 1.0746; 
      
      // Algoritma Kalibrasi Multi-Load
      if (pzemPow <= 0.4) {
        current = 0.0; power = 0.0; va = 0.0; var = 0.0; pf = 0.0;
      }
      else if (pzemPow >= 11.0 && pzemPow <= 25.0) {
        current = pzemCurr * 7.7778; 
        power   = pzemPow * 10.41;   
        va      = voltage * current;
        pf      = (va > 0) ? (power / va) : 1.00;
        if (pf > 1.0) pf = 1.00;
      }
      else if (pzemPow > 25.0) {
        current = pzemCurr * 0.9800; 
        power   = pzemPow * 1.0666;  
        pf      = pzemPf;
        va      = (pf > 0.0) ? (power / pf) : power;
      }
      else {
        power   = pzemPow * 1.00;   
        pf      = (pzemPf == 0.0 || pzemPf == 1.00) ? 0.55 : pzemPf; 
        if (pzemCurr <= 0.02 && voltage > 0) {
          va      = power / pf;        
          current = va / voltage;      
        } else {
          current = pzemCurr * 1.00;
          va      = voltage * current;
        }
      }

      // Hitung Daya Reaktif (VAR)
      if (power > 0.0 && current > 0.0) {
        if (va >= power) {
          var = sqrt(pow(va, 2) - pow(power, 2));
        } else {
          va = power;
          var = 0.0;
        }
      }
    }
    
    if (isnan(energy)) energy = 0.0;
    if (isnan(frequency)) frequency = 0.0;

    // ======================= LOGIKA SISTEM PROTEKSI =======================
    if (current > MAX_CURRENT_LIMIT && !isSystemTripped) {
      isSystemTripped = true;       
      isTrippedByWiFi = false; 

      lastTripVoltage = voltage;
      lastTripCurrent = current;
      lastTripPower = power;
      
      Serial.println(F("\n!!! PERINGATAN: TERJADI LONJAKAN ARUS !!!"));
      Serial.printf("Arus terdeteksi: %.2f A | Batas Aman: %.2f A\n", current, MAX_CURRENT_LIMIT);

      if (lastKnownChatId != "" && lastKnownChatId != "DEFAULT_CHAT_ID") {
        String alertMsg = "🚨 *PERINGATAN KERAS!*\n\n";
        alertMsg += "Sistem secara otomatis memutus *SELURUH ALIRAN LISTRIK & KIPAS* karena *Overcurrent*.\n\n";
        alertMsg += "📊 *Data Saat Trip Terjadi:*\n";
        alertMsg += "⚡ Arus: *" + String(lastTripCurrent, 2) + " A*\n";
        alertMsg += "🔌 Daya: *" + String(lastTripPower, 1) + " W*\n";
        alertMsg += "🔋 Tegangan: *" + String(lastTripVoltage, 1) + " V*\n";
        alertMsg += "🛡 Batas Aman: *" + String(MAX_CURRENT_LIMIT, 2) + " A*\n\n";
        alertMsg += "Silakan kurangi beban Anda, lalu kirim perintah */reset* untuk menyalakan kembali.";
        bot.sendMessage(lastKnownChatId, alertMsg, "Markdown");
      }
    }
  }

  // --- EKSEKUSI PROTEKSI RELAY & OTOMATISASI KIPAS ---
  if (isSystemTripped) {
    digitalWrite(RELAY_PIN, HIGH);   
    digitalWrite(RELAY_KIPAS, HIGH); 
  } else {
    digitalWrite(RELAY_PIN, LOW);   
    
    // Otomatisasi Kipas Dinamis
    if (!isKipasManual) {
      if (finalTemp >= KIPAS_TEMP_LIMIT && finalTemp != -99.9) {
        digitalWrite(RELAY_KIPAS, LOW);  // Kipas Nyala
      } 
      else if (finalTemp < (KIPAS_TEMP_LIMIT - 1.0)) { 
        digitalWrite(RELAY_KIPAS, HIGH); // Kipas Mati (Hysteresis 1.0 C)
      }
    }
  }

  // --- KIRIM DATA KE BLYNK IOT (TIAP 2 DETIK) ---
  if (Blynk.connected() && (millis() - lastBlynkPush >= blynkInterval)) {
    Blynk.virtualWrite(V0, voltage);
    Blynk.virtualWrite(V1, current);
    Blynk.virtualWrite(V2, power);
    Blynk.virtualWrite(V3, finalTemp);
    Blynk.virtualWrite(V4, finalHum);
    Blynk.virtualWrite(V5, va);      
    Blynk.virtualWrite(V6, var);     
    Blynk.virtualWrite(V7, energy);  
    Blynk.virtualWrite(V8, pf);      

    lastBlynkPush = millis();
  }

  // --- CEK PESAN TELEGRAM (TIAP 5 DETIK) ---
  if (WiFi.status() == WL_CONNECTED && (millis() - lastTelegramCheck >= telegramInterval)) {
    int numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    while (numNewMessages) {
      handleNewMessages(numNewMessages);
      numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    }
    lastTelegramCheck = millis();
  }

  // --- LOG TELEMETRI SERIAL & UPDATE OLED (TIAP 1 DETIK) ---
  if (millis() - timerInterval >= 1000) {
    timerInterval = millis();
    
    Serial.println(F("\n================ DATA TELEMETRI SISTEM ================"));
    
    // 1. Data Lingkungan (SHT40)
    Serial.print(F("[LINGKUNGAN] Suhu: "));
    if (finalTemp != -99.9) {
      Serial.print(finalTemp, 1);
      Serial.print(F(" °C"));
    } else {
      Serial.print(F("ERROR"));
    }
    Serial.print(F(" | Kelembapan: "));
    if (finalHum != -99.9) {
      Serial.print(finalHum, 1);
      Serial.println(F(" %RH"));
    } else {
      Serial.println(F("ERROR"));
    }

    // 2. Data Kelistrikan (PZEM-004T)
    Serial.print(F("[LISTRIK V/I/P] Tegangan: "));
    Serial.print(voltage, 1);
    Serial.print(F(" V | Arus: "));
    Serial.print(current, 2);
    Serial.print(F(" A | Daya Aktif: "));
    Serial.print(power, 1);
    Serial.println(F(" W"));

    Serial.print(F("[DAYA SEGI TIGA] S: "));
    Serial.print(va, 1);
    Serial.print(F(" VA | Q: "));
    Serial.print(var, 1);
    Serial.print(F(" VAR | PF: "));
    Serial.println(pf, 2);

    Serial.print(F("[JARINGAN/ENERG] Frekuensi: "));
    Serial.print(frequency, 1);
    Serial.print(F(" Hz | Energi: "));
    Serial.print(energy, 3);
    Serial.println(F(" kWh"));

    // 3. Status Sistem Kontrol & Proteksi
    Serial.print(F("[STATUS SISTEM] Relay Utama: "));
    Serial.print((digitalRead(RELAY_PIN) == LOW) ? F("TERHUBUNG (ON)") : F("TERPUTUS (OFF)"));
    Serial.print(F(" | Kipas: "));
    Serial.print((digitalRead(RELAY_KIPAS) == LOW) ? F("ON") : F("OFF"));
    Serial.print(isKipasManual ? F(" [MANUAL]") : F(" [AUTO]"));
    Serial.print(F(" | Trip Status: "));
    Serial.println(isSystemTripped ? F("TRIP / BAHAYA") : F("NORMAL"));
    Serial.println(F("========================================================"));

    // Update Tampilan OLED
    oledPage++;
    if (oledPage > 4) oledPage = 0; 

    display.clearDisplay();
    if(isSystemTripped) {
      display.fillRect(0, 0, 128, 14, WHITE);
      display.setTextColor(BLACK);
      display.setCursor(15, 3);
      display.println(F("!!! OVERCURRENT !!!"));
    } else {
      display.fillRect(0, 0, 128, 14, WHITE);
      display.setTextColor(BLACK);
      display.setCursor(10, 3);
      display.println(F("SMART MULTI-MONITOR"));
    }
    display.setTextColor(WHITE);
    
    if (oledPage == 0) {
      display.setCursor(0, 22); display.printf("Suhu : %.1f *C", finalTemp);
      display.setCursor(0, 42); display.printf("Hum  : %.1f %%", finalHum);
    } 
    else if (oledPage == 1) {
      display.setCursor(0, 20); display.printf("Volt : %.1f V", voltage);
      display.setCursor(0, 35); display.printf("Arus : %.2f A", current);
      display.setCursor(0, 50); display.printf("Daya : %.1f W", power);
    }
    else if (oledPage == 2) {
      display.setCursor(0, 20); display.printf("S(VA): %.1f VA", va);
      display.setCursor(0, 35); display.printf("Q(VR): %.1f VAR", var);
      display.setCursor(0, 50); display.printf("P.F. : %.2f", pf);
    }
    else if (oledPage == 3) {
      display.setCursor(0, 22); display.printf("Freq : %.1f Hz", frequency);
      display.setCursor(0, 42); display.printf("KWh  : %.3f kWh", energy);
    }
    else if (oledPage == 4) { 
      display.setCursor(0, 20); display.printf("Limit: %.2f A", MAX_CURRENT_LIMIT);
      display.setCursor(0, 38); display.println(isSystemTripped ? "Status: TERPUTUS" : "Status: TERHUBUNG");
      display.setCursor(0, 50); display.println(isSystemTripped ? "Beban Bahaya!" : "Sistem Aman");
    }
    display.display();
  }
}