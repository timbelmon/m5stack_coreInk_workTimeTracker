/*
 * M5Stack Core Ink - Arbeitszeittracker (M5Unified + M5GFX)
 *
 * Steuerung (CoreInk / M5Unified):
 * - BtnC (G39) = Rocker DOWN: Start
 * - BtnA (G37) = Rocker UP: Ende
 * - BtnB (G38) = Rocker MID (Press / hold): Reset (hold)
 * - BtnEXT (G5) = Top Button: Sync
 *
 * Serial:
 * 'K' + value -> Set Konto (e.g., K120 or K-30)
 * 'W' + h,m   -> Set Work Time (e.g., W8,30)
 */

#include <M5Unified.h>
#include <M5GFX.h>

#include <WiFi.h>
#include <Preferences.h>
#include "time.h"

// ===== KONFIGURATION =====
#define WIFI_SSID "SSID"
#define WIFI_PASSWORD "PW"
#define GMT_OFFSET -3600
#define DAYLIGHT_OFFSET 3600
#define NTP_SERVER "pool.ntp.org"

int work_hours   = 7;
int work_minutes = 45;
#define OVERTIME_BUFFER 3

#define STATUS_LED_PIN 10   
#define STATUS_LED_ON  LOW


Preferences prefs;
long totalOvertimeMinutes = 0;
bool isWorkStarted = false;
int targetEndH, targetEndM;

// Sprite buffer (M5GFX)
M5Canvas canvas(&M5.Display);

static constexpr int W = 200;
static constexpr int H = 200;

using m5::rtc_time_t;
using m5::rtc_date_t;

// prefs keys
static constexpr const char* KEY_PENDING = "pendingFinish";
static constexpr const char* KEY_START_H = "startH";
static constexpr const char* KEY_START_M = "startM";
static constexpr const char* KEY_START_S = "startS";

// timeouts
static constexpr uint32_t WELCOME_TO_DETAIL_MS_STARTED    = 20000;   // 20s
static constexpr uint32_t DETAIL_SHOW_MS_STARTED          = 1000;   // 1s
static constexpr uint32_t WELCOME_AUTO_OFF_MS_NOT_STARTED = 40000;  // 40s

// Forward decl
void checkSerial();
void showTempMessage(const char* msg);
void startNewDay();
void finishDay();
void syncTime();
void displayWelcomeScreen();
void displayFeierabendScreen();
void displayDayRunningScreen();

inline void push() {
  canvas.pushSprite(0, 0);
}

void statusLed(bool on) {
  static bool init = false;
  if (!init) {
    pinMode(STATUS_LED_PIN, OUTPUT);
    digitalWrite(STATUS_LED_PIN, !STATUS_LED_ON);
    init = true;
  }
  digitalWrite(STATUS_LED_PIN, on ? STATUS_LED_ON : !STATUS_LED_ON);
}

bool isPastTargetEnd() {
  auto now = M5.Rtc.getTime();
  long nowSec    = (long)now.hours * 3600 + (long)now.minutes * 60 + (long)now.seconds;
  long targetSec = (long)targetEndH * 3600 + (long)targetEndM * 60;

  // if target is "earlier" than now, could be same-day or next-day logic.
  // For your use-case: work end is always after start; treat target as next day only if it’s extremely behind.
  // Simple robust rule: if now is within 12h "before" target, assume target is still upcoming.
  // else assume we passed it.
  long diff = nowSec - targetSec;             // >0 => past end (same day)
  if (diff >= 0) return true;

  // now < target: could still be before end, OR after midnight (now small, target big)
  // If target - now > 12h, we assume we've wrapped past midnight and are actually past end.
  return ((targetSec - nowSec) > 12L * 3600L);
}


void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);

  // Display init
  M5.Display.setRotation(0);
  M5.Display.fillScreen(TFT_WHITE);

  canvas.createSprite(W, H);
  canvas.setTextColor(TFT_BLACK, TFT_WHITE);
  canvas.fillScreen(TFT_WHITE);

  // Load Preferences
  prefs.begin("work-tracker", false);
  totalOvertimeMinutes = prefs.getLong("overtime", 0);
  isWorkStarted        = prefs.getBool("started", false);
  targetEndH           = prefs.getInt("endH", 0);
  targetEndM           = prefs.getInt("endM", 0);
  work_hours           = prefs.getInt("wH", 7);
  work_minutes         = prefs.getInt("wM", 45);

  // ===== FEIERABEND WAKE FLOW (reliable) =====
  bool pendingFinish = prefs.getBool(KEY_PENDING, false);
  if (pendingFinish && isPastTargetEnd()) {
    prefs.putBool(KEY_PENDING, false); // clear immediately

    displayFeierabendScreen();
    push();

    uint32_t waitStart = millis();
    while (millis() - waitStart < 60000) {
      M5.update();
      checkSerial();

      if (M5.BtnA.pressedFor(500)) { finishDay(); return; }   // UP
      if (M5.BtnC.pressedFor(500)) { startNewDay(); return; } // DOWN
      if (M5.BtnEXT.pressedFor(1000)) { syncTime(); displayFeierabendScreen(); push(); }

      delay(50);
    }
    M5.Power.powerOff();
    return;
  }

  // ===== DEFAULT BOOT SCREEN =====
  displayWelcomeScreen();
  push();
  checkSerial();

  // ===== IF DAY RUNNING: welcome 20s -> detail 10s -> sleep to end =====
  if (isWorkStarted) {
    uint32_t t0 = millis();
    while (millis() - t0 < WELCOME_TO_DETAIL_MS_STARTED) {
      M5.update();
      checkSerial();

      if (M5.BtnA.pressedFor(500)) { finishDay(); return; }
      if (M5.BtnC.pressedFor(500)) { startNewDay(); return; }
      if (M5.BtnEXT.pressedFor(1000)) { syncTime(); displayWelcomeScreen(); push(); t0 = millis(); }

      delay(50);
    }

    displayDayRunningScreen();
    push();

    t0 = millis();
    while (millis() - t0 < DETAIL_SHOW_MS_STARTED) {
      M5.update();
      checkSerial();

      if (M5.BtnA.pressedFor(500)) { finishDay(); return; }
      if (M5.BtnC.pressedFor(500)) { startNewDay(); return; }
      if (M5.BtnEXT.pressedFor(1000)) { syncTime(); displayDayRunningScreen(); push(); t0 = millis(); }

      delay(50);
    }

    // Recalculate remaining time to target and sleep again.
    auto now = M5.Rtc.getTime();
    long nowSec    = (long)now.hours * 3600 + (long)now.minutes * 60 + (long)now.seconds;
    long targetSec = (long)targetEndH * 3600 + (long)targetEndM * 60;
    if (targetSec <= nowSec) targetSec += 86400;

    int sleepSeconds = (int)(targetSec - nowSec);
    prefs.putBool(KEY_PENDING, true);
    M5.Power.timerSleep(sleepSeconds);
    return;
  }

  // ===== IF NOT STARTED: stay welcome 5 min max then power off =====
  uint32_t t0 = millis();
  while (millis() - t0 < WELCOME_AUTO_OFF_MS_NOT_STARTED) {
    M5.update();
    checkSerial();

    if (M5.BtnC.pressedFor(500)) { startNewDay(); return; }
    if (M5.BtnEXT.pressedFor(1000)) { syncTime(); displayWelcomeScreen(); push(); t0 = millis(); }
    if (M5.BtnB.pressedFor(5000)) {
      totalOvertimeMinutes = 0;
      prefs.putLong("overtime", 0);
      showTempMessage("RESET");
      t0 = millis();
    }

    delay(50);
  }

  M5.Power.powerOff();
}

void loop() {
  // setup() owns the flows and sleeps/powers off.
  // If you ever end up here, do minimal safe behavior.
  M5.update();
  checkSerial();

  if (M5.BtnC.pressedFor(500)) startNewDay();
  if (M5.BtnA.pressedFor(500) && isWorkStarted) finishDay();

  if (M5.BtnEXT.pressedFor(1000)) {
    syncTime();
    displayWelcomeScreen();
    push();
  }

  if (M5.BtnB.pressedFor(5000)) {
    totalOvertimeMinutes = 0;
    prefs.putLong("overtime", 0);
    showTempMessage("RESET");
  }

  delay(50);
}

// ===== SERIAL CONTROL LOGIC =====
void checkSerial() {
  if (Serial.available() <= 0) return;

  char type = Serial.read();

  if (type == 'K') { // Konto: K120
    totalOvertimeMinutes = Serial.parseInt();
    prefs.putLong("overtime", totalOvertimeMinutes);
    Serial.printf("Konto set to: %ld\n", totalOvertimeMinutes);
    showTempMessage("Konto Updated");
  }
  else if (type == 'W') { // Work time: W8,30
    work_hours = Serial.parseInt();
    if (Serial.peek() == ',') { Serial.read(); }
    work_minutes = Serial.parseInt();

    if (work_hours < 0) work_hours = 0;
    if (work_hours > 23) work_hours = 23;
    if (work_minutes < 0) work_minutes = 0;
    if (work_minutes > 59) work_minutes = 59;

    prefs.putInt("wH", work_hours);
    prefs.putInt("wM", work_minutes);

    Serial.printf("Work time set to: %02d:%02d\n", work_hours, work_minutes);
    showTempMessage("Work Updated");
  }
}

void showTempMessage(const char* msg) {
  canvas.fillScreen(TFT_WHITE);
  canvas.drawString(msg, 10, 90, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  push();

  delay(1500);
  displayWelcomeScreen();
  push();
}

void displayDayRunningScreen() {
  canvas.fillScreen(TFT_WHITE);

  int sH = prefs.getInt(KEY_START_H, 0);
  int sM = prefs.getInt(KEY_START_M, 0);

  char buf[16];
  canvas.drawString("Start:", 10, 15, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  snprintf(buf, sizeof(buf), "%02d:%02d", sH, sM);
  canvas.drawString(buf, 30, 40, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);

  canvas.drawLine(10, 95, 170, 95, TFT_BLACK);

  canvas.drawString("Ende:", 10, 110, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  snprintf(buf, sizeof(buf), "%02d:%02d", targetEndH, targetEndM);
  canvas.drawString(buf, 30, 135, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);
}

void startNewDay() {
  auto t = M5.Rtc.getTime();

  // store start time persistently
  prefs.putInt(KEY_START_H, t.hours);
  prefs.putInt(KEY_START_M, t.minutes);
  prefs.putInt(KEY_START_S, t.seconds);

  int endH = (int)t.hours + work_hours;
  int endM = (int)t.minutes + work_minutes;
  while (endM >= 60) { endH++; endM -= 60; }
  while (endH >= 24) { endH -= 24; }

  prefs.putBool("started", true);
  prefs.putInt("endH", endH);
  prefs.putInt("endM", endM);

  isWorkStarted = true;
  targetEndH = endH;
  targetEndM = endM;

  // show the nice screen immediately
  canvas.fillScreen(TFT_WHITE);

  char buf[16];
  canvas.drawString("Start:", 10, 15, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  snprintf(buf, sizeof(buf), "%02d:%02d", t.hours, t.minutes);
  canvas.drawString(buf, 30, 40, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);

  canvas.drawLine(10, 95, 170, 95, TFT_BLACK);

  canvas.drawString("Ende:", 10, 110, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  snprintf(buf, sizeof(buf), "%02d:%02d", endH, endM);
  canvas.drawString(buf, 30, 135, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);

  push();
  delay(5000);

  // Sleep until target end
  long currentSecs = (long)t.hours * 3600 + (long)t.minutes * 60 + (long)t.seconds;
  long targetSecs  = (long)endH * 3600 + (long)endM * 60;
  if (targetSecs <= currentSecs) targetSecs += 86400;

  const int sleepSeconds = (int)(targetSecs - currentSecs);

  prefs.putBool(KEY_PENDING, true);
  M5.Power.timerSleep(sleepSeconds);
}

void finishDay() {
  auto t = M5.Rtc.getTime();

  long nowTotal    = (long)t.hours * 60 + (long)t.minutes;
  long targetTotal = (long)targetEndH * 60 + (long)targetEndM;

  if (nowTotal < targetTotal - 720) nowTotal += 1440;

  long diff = nowTotal - targetTotal;
  if (labs(diff) < OVERTIME_BUFFER) diff = 0;

  totalOvertimeMinutes += diff;
  prefs.putLong("overtime", totalOvertimeMinutes);

  prefs.putBool("started", false);
  prefs.putBool(KEY_PENDING, false);
  isWorkStarted = false;

  // cleanup start time (optional but neat)
  prefs.remove(KEY_START_H);
  prefs.remove(KEY_START_M);
  prefs.remove(KEY_START_S);

  canvas.fillScreen(TFT_WHITE);

  canvas.drawString("Heute:", 10, 20, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  char buf[24];
  snprintf(buf, sizeof(buf), "%+ldm", diff);
  canvas.drawString(buf, 30, 45, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);

  canvas.drawLine(10, 105, 170, 105, TFT_BLACK);

  canvas.drawString("Gesamt:", 10, 120, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  snprintf(buf, sizeof(buf), "%ld min", totalOvertimeMinutes);
  canvas.drawString(buf, 20, 145, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);

  push();
  delay(5000);

  displayWelcomeScreen();
  push();

  M5.Power.powerOff();
}

void syncTime() {
  canvas.fillScreen(TFT_WHITE);
  canvas.drawString("SYNC", 70, 90, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  push();

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t timeout = millis() + 15000;
  while (WiFi.status() != WL_CONNECTED && millis() < timeout) delay(250);

  if (WiFi.status() == WL_CONNECTED) {
    configTime(GMT_OFFSET, DAYLIGHT_OFFSET, NTP_SERVER);

    struct tm ti;
    if (getLocalTime(&ti)) {
      rtc_time_t rt{};
      rt.hours   = (uint8_t)ti.tm_hour;
      rt.minutes = (uint8_t)ti.tm_min;
      rt.seconds = (uint8_t)ti.tm_sec;
      M5.Rtc.setTime(rt);

      rtc_date_t rd{};
      rd.year    = (uint16_t)(ti.tm_year + 1900);
      rd.month   = (uint8_t)(ti.tm_mon + 1);
      rd.date    = (uint8_t)ti.tm_mday;
      rd.weekDay = (uint8_t)ti.tm_wday;
      M5.Rtc.setDate(rd);
    }
    WiFi.disconnect(true);
  }
}

void displayWelcomeScreen() {
  canvas.fillScreen(TFT_WHITE);

  auto t = M5.Rtc.getTime();

  char buf[32];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.hours, t.minutes);
  canvas.drawString(buf, 20, 40, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);

  canvas.drawLine(20, 85, 180, 85, TFT_BLACK);

  canvas.drawString("Konto:", 15, 110, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  snprintf(buf, sizeof(buf), "%+ld min", totalOvertimeMinutes);
  canvas.drawString(buf, 25, 130, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);

  if (isWorkStarted) {
    snprintf(buf, sizeof(buf), "Ende: %02d:%02d", targetEndH, targetEndM);
    canvas.drawString(buf, 15, 160, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  }
}

void displayFeierabendScreen() {
  canvas.fillScreen(TFT_WHITE);

  char buf[24];
  snprintf(buf, sizeof(buf), "%dStd %dMin", work_hours, work_minutes);
  canvas.drawString(buf, 15, 20, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);

  canvas.drawString("FINISH", 15, 60, (const lgfx::IFont*)&fonts::FreeMonoBold24pt7b);

  canvas.drawString("Rocker UP:", 15, 135, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
  canvas.drawString("Feierabend", 15, 160, (const lgfx::IFont*)&fonts::FreeMonoBold12pt7b);
}
