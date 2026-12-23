/*
 * 干腌火腿存储环境监测与自动控制系统 - ESP32 固件 (Wi-Fi 版)
 *
 * 硬件清单与接线:
 *   - SHT30 / SHT40 (I2C 0x44): VCC->3.3V, GND->GND, SDA->GPIO21, SCL->GPIO22
 *   - 0.96寸 OLED SSD1306 (I2C 0x3C): VCC->3.3V, GND->GND, SDA->GPIO21, SCL->GPIO22
 *   - 4路 5V 继电器模块 (光耦隔离):
 *       VCC->5V(VIN), GND->GND
 *       IN1 (除湿机) -> GPIO25
 *       IN2 (加湿器) -> GPIO26
 *       IN3 (排风扇) -> GPIO27
 *   - 有源蜂鸣器: VCC->3.3V, GND->GND, I/O->GPIO32
 *
 * Arduino IDE 需要安装的库:
 *   1. Adafruit SHT31 Library (如使用 SHT40 请将 USE_SHT40 设为 1 并安装 Adafruit SHT4x Library)
 *   2. Adafruit SSD1306 & Adafruit GFX Library
 *   3. ArduinoJson (v6/v7 均兼容)
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Wire.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ===================== 用户配置区 =====================
const char* WIFI_SSID = "YOUR_WIFI_NAME";      // 修改为你的 Wi-Fi 名称
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";  // 修改为你的 Wi-Fi 密码
const char* MDNS_HOST = "ham-monitor";         // 局域网域名: http://ham-monitor.local

// 传感器型号: 0 = SHT30/SHT31, 1 = SHT40/SHT41/SHT45
#define USE_SHT40 0

// 继电器触发电平: 多数 5V 光耦继电器为低电平触发 (LOW = 吸合开启)
#define RELAY_ACTIVE_LOW 1
// 蜂鸣器触发电平: 若为高电平触发请改为 0
#define BUZZER_ACTIVE_LOW 0
// ======================================================

#if USE_SHT40
  #include <Adafruit_SHT4x.h>
  Adafruit_SHT4x sht4 = Adafruit_SHT4x();
#else
  #include <Adafruit_SHT31.h>
  Adafruit_SHT31 sht31 = Adafruit_SHT31();
#endif

// 引脚定义
constexpr uint8_t PIN_SDA = 21;
constexpr uint8_t PIN_SCL = 22;
constexpr uint8_t PIN_RELAY_DEHUM = 25; // IN1: 除湿机
constexpr uint8_t PIN_RELAY_HUM   = 26; // IN2: 加湿器
constexpr uint8_t PIN_RELAY_FAN   = 27; // IN3: 排风扇
constexpr uint8_t PIN_BUZZER      = 32; // 有源蜂鸣器

// OLED 配置
constexpr int SCREEN_WIDTH = 128;
constexpr int SCREEN_HEIGHT = 64;
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

WebServer server(80);
Preferences prefs;

// 控制参数与阈值（可通过 App 动态修改并掉电保存）
struct Config {
  String stage = "aging";       // curing(腌制) / drying(风干) / aging(发酵熟化)
  bool autoMode = true;         // true=自动托管, false=手动控制
  float tempAlarmHigh = 18.0f;  // 高温报警/排风触发阈值 (°C)
  float tempAlarmLow  = 4.0f;   // 低温报警阈值 (°C)
  float humHighOn     = 78.0f;  // 湿度高于此值 -> 开除湿机
  float humHighOff    = 72.0f;  // 湿度低于此值 -> 关除湿机 (回差保护)
  float humLowOn      = 65.0f;  // 湿度低于此值 -> 开加湿器
  float humLowOff     = 70.0f;  // 湿度高于此值 -> 关加湿器 (回差保护)
  float humAlarmHigh  = 85.0f;  // 湿度超高报警线
  float humAlarmLow   = 55.0f;  // 湿度超低报警线
  uint32_t minSwitchSec = 180;  // 继电器最短启停间隔（秒），保护压缩机
  uint32_t alarmDelaySec = 300; // 超限持续多久后响蜂鸣器（秒）
};

struct HistoryPoint {
  uint32_t ts; // 启动后秒数
  float temp;
  float hum;
};

constexpr size_t HISTORY_MAX = 120; // 每 1 分钟存 1 条，共约 2 小时
HistoryPoint historyBuf[HISTORY_MAX];
size_t historyHead = 0;
size_t historyCount = 0;

Config cfg;
bool sensorOk = false;
bool oledOk = false;
float curTemp = NAN;
float curHum = NAN;

bool relayDehum = false;
bool relayHum   = false;
bool relayFan   = false;

uint32_t lastDehumToggleMs = 0;
uint32_t lastHumToggleMs   = 0;
uint32_t lastFanToggleMs   = 0;

bool alarmActive = false;
bool alarmSilenced = false;
String alarmReason = "";
uint32_t outOfRangeSinceMs = 0;

uint32_t lastReadMs = 0;
uint32_t lastHistoryMs = 0;
uint32_t lastDisplayMs = 0;
uint32_t lastBeepMs = 0;
bool beepState = false;

void writeRelay(uint8_t pin, bool on) {
#if RELAY_ACTIVE_LOW
  digitalWrite(pin, on ? LOW : HIGH);
#else
  digitalWrite(pin, on ? HIGH : LOW);
#endif
}

void writeBuzzer(bool on) {
#if BUZZER_ACTIVE_LOW
  digitalWrite(PIN_BUZZER, on ? LOW : HIGH);
#else
  digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
#endif
}

bool canToggle(uint32_t lastMs, bool force = false) {
  if (force || lastMs == 0) return true;
  return (millis() - lastMs) >= (cfg.minSwitchSec * 1000UL);
}

void setDehum(bool on, bool force = false) {
  if (relayDehum == on) return;
  if (!canToggle(lastDehumToggleMs, force)) return;
  relayDehum = on;
  lastDehumToggleMs = millis();
  writeRelay(PIN_RELAY_DEHUM, relayDehum);
}

void setHum(bool on, bool force = false) {
  if (relayHum == on) return;
  if (!canToggle(lastHumToggleMs, force)) return;
  relayHum = on;
  lastHumToggleMs = millis();
  writeRelay(PIN_RELAY_HUM, relayHum);
}

void setFan(bool on, bool force = false) {
  if (relayFan == on) return;
  if (!canToggle(lastFanToggleMs, force)) return;
  relayFan = on;
  lastFanToggleMs = millis();
  writeRelay(PIN_RELAY_FAN, relayFan);
}

void loadConfig() {
  prefs.begin("ham", true);
  cfg.stage         = prefs.getString("stage", cfg.stage);
  cfg.autoMode      = prefs.getBool("autoMode", cfg.autoMode);
  cfg.tempAlarmHigh = prefs.getFloat("tHigh", cfg.tempAlarmHigh);
  cfg.tempAlarmLow  = prefs.getFloat("tLow", cfg.tempAlarmLow);
  cfg.humHighOn     = prefs.getFloat("hHighOn", cfg.humHighOn);
  cfg.humHighOff    = prefs.getFloat("hHighOff", cfg.humHighOff);
  cfg.humLowOn      = prefs.getFloat("hLowOn", cfg.humLowOn);
  cfg.humLowOff     = prefs.getFloat("hLowOff", cfg.humLowOff);
  cfg.humAlarmHigh  = prefs.getFloat("hAlmH", cfg.humAlarmHigh);
  cfg.humAlarmLow   = prefs.getFloat("hAlmL", cfg.humAlarmLow);
  cfg.minSwitchSec  = prefs.getUInt("minSw", cfg.minSwitchSec);
  cfg.alarmDelaySec = prefs.getUInt("almDly", cfg.alarmDelaySec);
  prefs.end();
}

void saveConfig() {
  prefs.begin("ham", false);
  prefs.putString("stage", cfg.stage);
  prefs.putBool("autoMode", cfg.autoMode);
  prefs.putFloat("tHigh", cfg.tempAlarmHigh);
  prefs.putFloat("tLow", cfg.tempAlarmLow);
  prefs.putFloat("hHighOn", cfg.humHighOn);
  prefs.putFloat("hHighOff", cfg.humHighOff);
  prefs.putFloat("hLowOn", cfg.humLowOn);
  prefs.putFloat("hLowOff", cfg.humLowOff);
  prefs.putFloat("hAlmH", cfg.humAlarmHigh);
  prefs.putFloat("hAlmL", cfg.humAlarmLow);
  prefs.putUInt("minSw", cfg.minSwitchSec);
  prefs.putUInt("almDly", cfg.alarmDelaySec);
  prefs.end();
}

void readSensor() {
#if USE_SHT40
  sensors_event_t humidity, temp;
  if (sht4.getEvent(&humidity, &temp)) {
    curTemp = temp.temperature;
    curHum  = humidity.relative_humidity;
    sensorOk = true;
  } else {
    sensorOk = false;
  }
#else
  float t = sht31.readTemperature();
  float h = sht31.readHumidity();
  if (!isnan(t) && !isnan(h)) {
    curTemp = t;
    curHum  = h;
    sensorOk = true;
  } else {
    sensorOk = false;
  }
#endif
}

void pushHistory(float t, float h) {
  historyBuf[historyHead] = { millis() / 1000UL, t, h };
  historyHead = (historyHead + 1) % HISTORY_MAX;
  if (historyCount < HISTORY_MAX) historyCount++;
}

void evaluateControlAndAlarm() {
  if (!sensorOk) {
    alarmActive = true;
    alarmReason = "传感器读取异常";
    return;
  }

  // 自动回差控制（防止除湿/加湿互斥冲突）
  if (cfg.autoMode) {
    if (curHum >= cfg.humHighOn) {
      setHum(false, true);
      setDehum(true);
    } else if (curHum <= cfg.humHighOff) {
      setDehum(false);
    }

    if (curHum <= cfg.humLowOn) {
      setDehum(false, true);
      setHum(true);
    } else if (curHum >= cfg.humLowOff) {
      setHum(false);
    }

    // 温度偏高或湿度过高时自动开启排风
    if (curTemp >= cfg.tempAlarmHigh || curHum >= cfg.humAlarmHigh) {
      setFan(true);
    } else if (curTemp <= (cfg.tempAlarmHigh - 1.5f) && curHum <= cfg.humHighOff) {
      setFan(false);
    }
  }

  // 超限报警判断
  String reason = "";
  if (curTemp > cfg.tempAlarmHigh)      reason = "温度过高";
  else if (curTemp < cfg.tempAlarmLow)  reason = "温度过低";
  else if (curHum > cfg.humAlarmHigh)   reason = "湿度过高";
  else if (curHum < cfg.humAlarmLow)    reason = "湿度过低";

  if (reason.length() > 0) {
    if (outOfRangeSinceMs == 0) outOfRangeSinceMs = millis();
    if ((millis() - outOfRangeSinceMs) >= (cfg.alarmDelaySec * 1000UL)) {
      alarmActive = true;
      alarmReason = reason;
    }
  } else {
    outOfRangeSinceMs = 0;
    alarmActive = false;
    alarmSilenced = false;
    alarmReason = "";
    writeBuzzer(false);
  }
}

void updateBuzzer() {
  if (!alarmActive || alarmSilenced) {
    writeBuzzer(false);
    return;
  }
  if (millis() - lastBeepMs >= 600) {
    lastBeepMs = millis();
    beepState = !beepState;
    writeBuzzer(beepState);
  }
}

void updateOLED() {
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  if (WiFi.status() == WL_CONNECTED) {
    display.print(WiFi.localIP().toString());
  } else {
    display.print("WiFi Disconnected");
  }

  display.setCursor(0, 16);
  display.setTextSize(2);
  if (sensorOk) {
    display.print(curTemp, 1);
    display.print("C ");
    display.print(curHum, 0);
    display.print("%");
  } else {
    display.print("SENSOR ERR");
  }

  display.setTextSize(1);
  display.setCursor(0, 40);
  display.print("D:");
  display.print(relayDehum ? "ON " : "off");
  display.print(" H:");
  display.print(relayHum ? "ON " : "off");
  display.print(" F:");
  display.print(relayFan ? "ON" : "off");

  display.setCursor(0, 54);
  if (alarmActive) {
    display.print("! ");
    display.print(alarmReason);
    if (alarmSilenced) display.print(" (MUTE)");
  } else {
    display.print(cfg.autoMode ? "AUTO MODE  OK" : "MANUAL MODE");
  }

  display.display();
}

void addCORS() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

void handleOptions() {
  addCORS();
  server.send(204);
}

void handleStatus() {
  addCORS();
  JsonDocument doc;
  doc["sensorOk"] = sensorOk;
  doc["temp"] = sensorOk ? round(curTemp * 10.0f) / 10.0f : 0;
  doc["hum"]  = sensorOk ? round(curHum * 10.0f) / 10.0f : 0;
  doc["uptimeSec"] = millis() / 1000UL;
  doc["ip"] = WiFi.localIP().toString();
  doc["rssi"] = WiFi.RSSI();

  JsonObject rel = doc["relays"].to<JsonObject>();
  rel["dehum"] = relayDehum;
  rel["hum"]   = relayHum;
  rel["fan"]   = relayFan;

  JsonObject alm = doc["alarm"].to<JsonObject>();
  alm["active"]   = alarmActive;
  alm["silenced"] = alarmSilenced;
  alm["reason"]   = alarmReason;

  JsonObject c = doc["config"].to<JsonObject>();
  c["stage"]         = cfg.stage;
  c["autoMode"]      = cfg.autoMode;
  c["tempAlarmHigh"] = cfg.tempAlarmHigh;
  c["tempAlarmLow"]  = cfg.tempAlarmLow;
  c["humHighOn"]     = cfg.humHighOn;
  c["humHighOff"]    = cfg.humHighOff;
  c["humLowOn"]      = cfg.humLowOn;
  c["humLowOff"]     = cfg.humLowOff;
  c["humAlarmHigh"]  = cfg.humAlarmHigh;
  c["humAlarmLow"]   = cfg.humAlarmLow;
  c["minSwitchSec"]  = cfg.minSwitchSec;
  c["alarmDelaySec"] = cfg.alarmDelaySec;

  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleHistory() {
  addCORS();
  JsonDocument doc;
  JsonArray arr = doc["points"].to<JsonArray>();
  size_t start = (historyHead + HISTORY_MAX - historyCount) % HISTORY_MAX;
  for (size_t i = 0; i < historyCount; i++) {
    size_t idx = (start + i) % HISTORY_MAX;
    JsonObject p = arr.add<JsonObject>();
    p["ts"]   = historyBuf[idx].ts;
    p["temp"] = round(historyBuf[idx].temp * 10.0f) / 10.0f;
    p["hum"]  = round(historyBuf[idx].hum * 10.0f) / 10.0f;
  }
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleConfig() {
  addCORS();
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"ok\":false,\"err\":\"invalid json\"}");
    return;
  }
  if (doc["stage"].is<const char*>())      cfg.stage         = doc["stage"].as<String>();
  if (doc["autoMode"].is<bool>())          cfg.autoMode      = doc["autoMode"].as<bool>();
  if (doc["tempAlarmHigh"].is<float>())    cfg.tempAlarmHigh = doc["tempAlarmHigh"].as<float>();
  if (doc["tempAlarmLow"].is<float>())     cfg.tempAlarmLow  = doc["tempAlarmLow"].as<float>();
  if (doc["humHighOn"].is<float>())        cfg.humHighOn     = doc["humHighOn"].as<float>();
  if (doc["humHighOff"].is<float>())       cfg.humHighOff    = doc["humHighOff"].as<float>();
  if (doc["humLowOn"].is<float>())         cfg.humLowOn      = doc["humLowOn"].as<float>();
  if (doc["humLowOff"].is<float>())        cfg.humLowOff     = doc["humLowOff"].as<float>();
  if (doc["humAlarmHigh"].is<float>())     cfg.humAlarmHigh  = doc["humAlarmHigh"].as<float>();
  if (doc["humAlarmLow"].is<float>())      cfg.humAlarmLow   = doc["humAlarmLow"].as<float>();
  if (doc["minSwitchSec"].is<uint32_t>())  cfg.minSwitchSec  = doc["minSwitchSec"].as<uint32_t>();
  if (doc["alarmDelaySec"].is<uint32_t>()) cfg.alarmDelaySec = doc["alarmDelaySec"].as<uint32_t>();

  saveConfig();
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleControl() {
  addCORS();
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"ok\":false,\"err\":\"invalid json\"}");
    return;
  }
  if (doc["autoMode"].is<bool>()) {
    cfg.autoMode = doc["autoMode"].as<bool>();
    saveConfig();
  }
  // 手动操作任意设备时自动切到手动模式并立即生效
  if (doc["dehum"].is<bool>()) { cfg.autoMode = false; setDehum(doc["dehum"].as<bool>(), true); saveConfig(); }
  if (doc["hum"].is<bool>())   { cfg.autoMode = false; setHum(doc["hum"].as<bool>(), true);     saveConfig(); }
  if (doc["fan"].is<bool>())   { cfg.autoMode = false; setFan(doc["fan"].as<bool>(), true);     saveConfig(); }
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleSilence() {
  addCORS();
  alarmSilenced = true;
  writeBuzzer(false);
  server.send(200, "application/json", "{\"ok\":true}");
}

void setup() {
  Serial.begin(115200);

  pinMode(PIN_RELAY_DEHUM, OUTPUT);
  pinMode(PIN_RELAY_HUM, OUTPUT);
  pinMode(PIN_RELAY_FAN, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);

  writeRelay(PIN_RELAY_DEHUM, false);
  writeRelay(PIN_RELAY_HUM, false);
  writeRelay(PIN_RELAY_FAN, false);
  writeBuzzer(false);

  Wire.begin(PIN_SDA, PIN_SCL);
  loadConfig();

  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    oledOk = true;
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 20);
    display.println("Ham Monitor Booting");
    display.display();
  }

#if USE_SHT40
  sht4.begin();
  sht4.setPrecision(SHT4X_HIGH_PRECISION);
#else
  sht31.begin(0x44);
#endif

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Connected! IP: ");
    Serial.println(WiFi.localIP());
    if (MDNS.begin(MDNS_HOST)) {
      Serial.printf("mDNS ready: http://%s.local\n", MDNS_HOST);
    }
  }

  server.on("/api/status",  HTTP_GET,     handleStatus);
  server.on("/api/history", HTTP_GET,     handleHistory);
  server.on("/api/config",  HTTP_POST,    handleConfig);
  server.on("/api/control", HTTP_POST,    handleControl);
  server.on("/api/silence", HTTP_POST,    handleSilence);

  server.on("/api/status",  HTTP_OPTIONS, handleOptions);
  server.on("/api/history", HTTP_OPTIONS, handleOptions);
  server.on("/api/config",  HTTP_OPTIONS, handleOptions);
  server.on("/api/control", HTTP_OPTIONS, handleOptions);
  server.on("/api/silence", HTTP_OPTIONS, handleOptions);

  server.begin();

  // 首读一次传感器并压入历史
  readSensor();
  if (sensorOk) pushHistory(curTemp, curHum);
  updateOLED();
}

void loop() {
  server.handleClient();

  uint32_t now = millis();
  if (now - lastReadMs >= 2000) {
    lastReadMs = now;
    readSensor();
    evaluateControlAndAlarm();
  }
  if (now - lastHistoryMs >= 60000) {
    lastHistoryMs = now;
    if (sensorOk) pushHistory(curTemp, curHum);
  }
  if (now - lastDisplayMs >= 1000) {
    lastDisplayMs = now;
    updateOLED();
  }
  updateBuzzer();
}
