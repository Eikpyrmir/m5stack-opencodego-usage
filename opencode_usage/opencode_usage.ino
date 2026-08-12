#include <M5Unified.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <soc/rtc_cntl_reg.h>

static const char* API_URL = "https://opencode.ai/zen/go/v1/usage";
static const uint32_t WIFI_TIMEOUT_MS = 15000;
static const uint32_t FETCH_TIMEOUT_MS = 10000;
static const uint32_t WIFI_RETRY_MS = 30000;

struct Config {
  String ssid;
  String password;
  String api_key;
  int interval_s = 300;
};

struct Usage {
  bool ok = false;
  int percent = 0;
  String resetsAt;
};

static Config g_cfg;
static Usage g_usage[3];
static bool g_timeSynced = false;
static String g_status = "起動中...";
static uint32_t g_nextFetchAt = 0;

static M5Canvas g_canvas(&M5.Display);
static uint8_t g_drawMode = 2; // 0: 16bpp sprite / 1: 8bpp sprite / 2: direct

// ---------------------------------------------------------------- time

static time_t parseISO8601(const String& iso) {
  struct tm t = {};
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
  if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 6) {
    return 0;
  }
  t.tm_year = y - 1900;
  t.tm_mon = mo - 1;
  t.tm_mday = d;
  t.tm_hour = h;
  t.tm_min = mi;
  t.tm_sec = s;
  t.tm_isdst = 0;
  return mktime(&t);
}

static bool syncNTP() {
  configTime(0, 0, "ntp.nict.jp", "pool.ntp.org");
  uint32_t t0 = millis();
  while (millis() - t0 < 8000) {
    if (time(nullptr) > 100000) {
      g_timeSynced = true;
      return true;
    }
    delay(200);
  }
  g_timeSynced = false;
  return false;
}

static String fmtCountdown(int idx) {
  if (!g_timeSynced || g_usage[idx].resetsAt.isEmpty()) {
    return "リセットまで --";
  }
  time_t reset = parseISO8601(g_usage[idx].resetsAt);
  if (reset == 0) {
    return "リセットまで --";
  }
  int64_t diff = (int64_t)reset - (int64_t)time(nullptr);
  if (diff <= 0) {
    return "リセット済み";
  }
  if (idx == 0) {
    int hours = (int)(diff / 3600);
    int mins = (int)((diff % 3600) / 60);
    return "リセットまで " + String(hours) + "時間" + String(mins) + "分";
  }
  int days = (int)(diff / 86400);
  int hours = (int)((diff % 86400) / 3600);
  return "リセットまで " + String(days) + "日" + String(hours) + "時間";
}

// ---------------------------------------------------------------- config

static bool initConfig() {
  if (!LittleFS.begin(false)) {
    Serial.println("[config] LittleFS mount failed, try format");
    if (!LittleFS.begin(true)) {
      Serial.println("[config] LittleFS format failed");
      return false;
    }
  }
  File f = LittleFS.open("/config.json", "r");
  if (!f) {
    Serial.println("[config] /config.json not found");
    return false;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    Serial.println("[config] /config.json parse error");
    return false;
  }
  g_cfg.ssid = doc["ssid"] | "";
  g_cfg.password = doc["password"] | "";
  g_cfg.api_key = doc["api_key"] | "";
  g_cfg.interval_s = doc["interval_s"] | 300;
  if (g_cfg.ssid.isEmpty() || g_cfg.api_key.isEmpty()) {
    Serial.println("[config] missing ssid/api_key");
    return false;
  }
  if (g_cfg.interval_s < 10) {
    g_cfg.interval_s = 300;
  }
  Serial.printf("[config] loaded ssid=%s interval=%ds\n", g_cfg.ssid.c_str(), g_cfg.interval_s);
  return true;
}

static void configWizard() {
  Serial.setTimeout(30000);
  Serial.println("=== config.json が無い/壊れているため設定を入力してください ===");
  Serial.print("SSID: ");
  g_cfg.ssid = Serial.readStringUntil('\n');
  g_cfg.ssid.trim();
  Serial.print("PASSWORD: ");
  g_cfg.password = Serial.readStringUntil('\n');
  g_cfg.password.trim();
  Serial.print("OPENCODE_API_KEY: ");
  g_cfg.api_key = Serial.readStringUntil('\n');
  g_cfg.api_key.trim();
  Serial.print("INTERVAL_SEC (default 300): ");
  String s = Serial.readStringUntil('\n');
  s.trim();
  g_cfg.interval_s = s.isEmpty() ? 300 : s.toInt();
  if (g_cfg.interval_s < 10) {
    g_cfg.interval_s = 300;
  }
  JsonDocument doc;
  doc["ssid"] = g_cfg.ssid;
  doc["password"] = g_cfg.password;
  doc["api_key"] = g_cfg.api_key;
  doc["interval_s"] = g_cfg.interval_s;
  File f = LittleFS.open("/config.json", "w");
  if (!f) {
    Serial.println("[config] write failed");
    delay(5000);
    ESP.restart();
  }
  serializeJson(doc, f);
  f.close();
  Serial.println("[config] saved. restarting...");
  delay(500);
  ESP.restart();
}

// ---------------------------------------------------------------- network / api

static bool ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return true;
  }
  g_status = "WiFi 接続中...";
  g_canvas.pushSprite(0, 0);
  WiFi.disconnect();
  WiFi.begin(g_cfg.ssid.c_str(), g_cfg.password.c_str());
  uint32_t t0 = millis();
  while (millis() - t0 < WIFI_TIMEOUT_MS) {
    if (WiFi.status() == WL_CONNECTED) {
      g_status = "WiFi OK";
      Serial.printf("[wifi] connected, ip=%s\n", WiFi.localIP().toString().c_str());
      return true;
    }
    delay(200);
  }
  g_status = "WiFi 接続失敗";
  Serial.println("[wifi] connect failed");
  return false;
}

static int fetchUsage() {
  HTTPClient http;
  http.begin(API_URL);
  http.setTimeout(FETCH_TIMEOUT_MS);
  http.addHeader("Authorization", "Bearer " + g_cfg.api_key);
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[api] http %d\n", code);
    http.end();
    return code;
  }
  String payload = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) {
    Serial.printf("[api] json error: %s\n", err.c_str());
    return -1;
  }
  const char* keys[3] = {"rolling", "weekly", "monthly"};
  for (int i = 0; i < 3; i++) {
    JsonObject o = doc["usage"][keys[i]].as<JsonObject>();
    String st = o["status"] | "err";
    g_usage[i].ok = !o.isNull() && st == "ok";
    g_usage[i].percent = constrain(o["percent"] | 0, 0, 999);
    g_usage[i].resetsAt = String(o["resetsAt"] | "");
    Serial.printf("[api] %s status=%s percent=%d reset=%s\n", keys[i], st.c_str(), g_usage[i].percent, g_usage[i].resetsAt.c_str());
  }
  return HTTP_CODE_OK;
}

// ---------------------------------------------------------------- display

static void initDisplay() {
  g_canvas.setColorDepth(16);
  if (g_canvas.createSprite(320, 240)) {
    g_drawMode = 0;
  } else {
    g_canvas.setColorDepth(8);
    if (g_canvas.createSprite(320, 240)) {
      g_drawMode = 1;
    } else {
      g_drawMode = 2;
    }
  }
  Serial.printf("[dbg] draw mode=%d heap=%u largestDMA=%u\n", g_drawMode, ESP.getFreeHeap(),
                heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
}

static uint16_t barColor(int percent) {
  if (percent >= 90) return 0xF800;
  if (percent >= 70) return 0xFFE0;
  return 0x07E0;
}

static void drawFrame(lgfx::LovyanGFX& dev) {
  const char* labels[3] = {"ローリング利用量", "週間利用量", "月間利用量"};
  dev.fillScreen(0x0000);
  for (int i = 0; i < 3; i++) {
    int y = i * 74;
    const Usage& u = g_usage[i];
    uint16_t pcolor = barColor(u.percent);

    dev.setFont(&fonts::efontJA_16);
    dev.setTextColor(u.ok ? 0xFFFF : 0x5AEB);
    dev.drawString(labels[i], 8, y + 2);

    dev.setTextColor(u.ok ? pcolor : 0x5AEB);
    dev.setTextDatum(textdatum_t::top_right);
    dev.setTextSize(1.5);
    dev.drawString(u.ok ? String(u.percent) + "%" : "--", 312, y + 2);
    dev.setTextSize(1);
    dev.setTextDatum(textdatum_t::top_left);

    dev.fillRoundRect(8, y + 36, 304, 10, 3, 0x4208);
    if (u.ok) {
      int w = constrain(u.percent, 0, 100) * 304 / 100;
      if (w > 0) {
        dev.fillRoundRect(8, y + 36, w, 10, 3, pcolor);
      }
    }

    dev.setTextColor(0xBDF7);
    dev.drawString(fmtCountdown(i), 8, y + 52);
  }

  dev.setFont(&fonts::efontJA_16);
  dev.setTextColor(0x07E0);
  dev.drawString(g_status, 8, 222);
}

static void drawUI() {
  if (g_drawMode == 2) {
    drawFrame(M5.Display);
  } else {
    drawFrame(g_canvas);
    g_canvas.pushSprite(0, 0);
  }
}

static void doUpdate() {
  if (!ensureWiFi()) {
    drawUI();
    return;
  }
  if (!g_timeSynced && !syncNTP()) {
    g_status = "NTP 同期失敗";
  }
  int code = fetchUsage();
  if (code == HTTP_CODE_OK) {
    g_status = "更新 OK";
  } else if (code == 401) {
    g_status = "APIキーエラー (401)";
  } else if (code == -1) {
    g_status = "JSON 解析エラー";
  } else {
    g_status = "API エラー HTTP " + String(code);
  }
  drawUI();
}

// ---------------------------------------------------------------- main

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  REG_WRITE(RTC_CNTL_BROWN_OUT_REG, 0);
  Serial.begin(115200);
  delay(300);
  Serial.println("=== OpenCode Usage Monitor ===");
  Serial.printf("FQBN: esp32:esp32:m5stack_core\n");
  Serial.printf("[dbg] display %dx%d rotation=%d\n", M5.Display.width(), M5.Display.height(), M5.Display.getRotation());

  initDisplay();

  setenv("TZ", "UTC0", 1);
  tzset();

  if (!initConfig()) {
    configWizard();
  }

  g_status = "WiFi 接続中...";
  drawUI();
  delay(800);

  ensureWiFi();
  if (WiFi.status() == WL_CONNECTED) {
    syncNTP();
  }
  doUpdate();
  g_nextFetchAt = millis() + (uint32_t)g_cfg.interval_s * 1000UL;
}

void loop() {
  M5.update();
  uint32_t now = millis();
  static uint32_t lastWifiCheck = 0;

  if (WiFi.status() != WL_CONNECTED && now - lastWifiCheck > WIFI_RETRY_MS) {
    lastWifiCheck = now;
    if (ensureWiFi()) {
      syncNTP();
    } else {
      drawUI();
    }
  }

  if (M5.BtnA.wasPressed()) {
    Serial.println("[ui] Button A: manual refresh");
    g_nextFetchAt = now;
  }

  if (now >= g_nextFetchAt) {
    g_nextFetchAt = now + (uint32_t)g_cfg.interval_s * 1000UL;
    doUpdate();
  }
  delay(20);
}
