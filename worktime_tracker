/*
 * M5Stack Core Ink - Arbeitszeittracker
 * 
 * Steuerung:
 * - Rocker DOWN: Start
 * - Rocker UP: Ende
 * - Rocker MID (hold): Reset
 * - BtnEXT (top): Sync
 *
 * Commands via Serial:
 * 'K' + value -> Set Konto (e.g., K120 or K-30)
 * 'W' + h,m   -> Set Work Time (e.g., W8,30)
 */

#include "M5CoreInk.h"
#include <WiFi.h>
#include <Preferences.h>
#include "time.h"

// ===== KONFIGURATION =====
#define WIFI_SSID "YOURSSID"
#define WIFI_PASSWORD "PASSWORD"
#define GMT_OFFSET 3600
#define DAYLIGHT_OFFSET 3600
#define NTP_SERVER "pool.ntp.org"

// Variables instead of defines to allow adjustment
int work_hours = 7;
int work_minutes = 45;
#define OVERTIME_BUFFER 3

Preferences prefs;
long totalOvertimeMinutes = 0;
bool isWorkStarted = false;
int targetEndH, targetEndM;

Ink_Sprite Sprite(&M5.M5Ink);

void setup() {
  M5.begin();
  Serial.begin(115200); // Ensure Serial is active
  
  if (!M5.M5Ink.isInit()) {
    while (1) delay(100);
  }

  // Load Preferences
  prefs.begin("work-tracker", false);
  totalOvertimeMinutes = prefs.getLong("overtime", 0);
  isWorkStarted = prefs.getBool("started", false);
  targetEndH = prefs.getInt("endH", 0);
  targetEndM = prefs.getInt("endM", 0);
  work_hours = prefs.getInt("wH", 0);     // Default if not set is 0
  work_minutes = prefs.getInt("wM", 5);   // Default if not set is 5

  Sprite.creatSprite(0, 0, 200, 200);

  // Check Serial for 2 seconds before proceeding or handle in loop
  checkSerial(); 

  // Check Wakeup reason (Timer/RTC)
  Wire1.begin(21, 22);
  Wire1.beginTransmission(0x51);
  Wire1.write(0x01);
  Wire1.endTransmission();
  uint8_t wakeupData = 0;
  if (Wire1.requestFrom(0x51, 1)) {
    wakeupData = Wire1.read();
  }

  if ((wakeupData & 0b00000100) == 0b00000100) {
    displayFeierabendScreen();
    Sprite.pushSprite();

    uint32_t waitStart = millis();
    while (millis() - waitStart < 60000) {
      M5.update();
      checkSerial(); // Keep listening while waiting
      if (M5.BtnUP.pressedFor(500)) { finishDay(); return; }
      if (M5.BtnDOWN.pressedFor(500)) { startNewDay(); return; }
      delay(50);
    }
    M5.shutdown();
  } else {
    M5.M5Ink.clear();
    displayWelcomeScreen();
    Sprite.pushSprite();
  }
}

void loop() {
  M5.update();
  checkSerial(); // Listen for commands
  
  if (M5.BtnDOWN.pressedFor(500)) startNewDay();
  if (M5.BtnUP.pressedFor(500) && isWorkStarted) finishDay();
  if (M5.BtnEXT.pressedFor(1000)) {
    syncTime();
    displayWelcomeScreen();
    Sprite.pushSprite();
  }
  if (M5.BtnMID.pressedFor(5000)) {
    totalOvertimeMinutes = 0;
    prefs.putLong("overtime", 0);
    showTempMessage("RESET");
  }
  delay(50);
}

// ===== SERIAL CONTROL LOGIC =====
void checkSerial() {
  if (Serial.available() > 0) {
    char type = Serial.read();
    
    if (type == 'K') { // Update Konto: K120
      totalOvertimeMinutes = Serial.parseInt();
      prefs.putLong("overtime", totalOvertimeMinutes);
      Serial.printf("Konto set to: %ld\n", totalOvertimeMinutes);
      showTempMessage("Konto Updated");
    } 
    else if (type == 'W') { // Update Work Time: W8,30
      work_hours = Serial.parseInt();
      if (Serial.read() == ',') {
        work_minutes = Serial.parseInt();
      }
      prefs.putInt("wH", work_hours);
      prefs.putInt("wM", work_minutes);
      Serial.printf("Work time set to: %02d:%02d\n", work_hours, work_minutes);
      showTempMessage("Work Updated");
    }
  }
}

void showTempMessage(const char* msg) {
  M5.M5Ink.clear();
  Sprite.clear();
  Sprite.drawString(10, 90, msg, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  Sprite.pushSprite();
  delay(1500);
  displayWelcomeScreen();
  Sprite.pushSprite();
}

void startNewDay() {
  RTC_TimeTypeDef nowTime;
  M5.rtc.GetTime(&nowTime);

  int endH = nowTime.Hours + work_hours;
  int endM = nowTime.Minutes + work_minutes;
  while (endM >= 60) { endH++; endM -= 60; }
  while (endH >= 24) { endH -= 24; }

  prefs.putBool("started", true);
  prefs.putInt("endH", endH);
  prefs.putInt("endM", endM);
  isWorkStarted = true;
  targetEndH = endH;
  targetEndM = endM;

  M5.M5Ink.clear();
  Sprite.clear();
  char buf[16];
  Sprite.drawString(10, 15, "Start:", (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  sprintf(buf, "%02d:%02d", nowTime.Hours, nowTime.Minutes);
  Sprite.drawString(30, 40, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold24pt7b);
  Sprite.drawRect(10, 95, 160, 1, 0xFF);
  Sprite.drawString(10, 110, "Ende:", (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  sprintf(buf, "%02d:%02d", endH, endM);
  Sprite.drawString(30, 135, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold24pt7b);
  Sprite.pushSprite();
  
  delay(5000);
  long currentSecs = nowTime.Hours * 3600 + nowTime.Minutes * 60 + nowTime.Seconds;
  long targetSecs = endH * 3600 + endM * 60;
  if (targetSecs <= currentSecs) targetSecs += 86400;
  M5.shutdown(targetSecs - currentSecs);
}

void finishDay() {
  RTC_TimeTypeDef nowTime;
  M5.rtc.GetTime(&nowTime);
  long nowTotal = nowTime.Hours * 60 + nowTime.Minutes;
  long targetTotal = targetEndH * 60 + targetEndM;
  if (nowTotal < targetTotal - 720) nowTotal += 1440;
  long diff = nowTotal - targetTotal;
  if (abs(diff) < OVERTIME_BUFFER) diff = 0;

  totalOvertimeMinutes += diff;
  prefs.putLong("overtime", totalOvertimeMinutes);
  prefs.putBool("started", false);

  M5.M5Ink.clear();
  Sprite.clear();

  Sprite.drawString(10, 20, "Heute:", (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  char buf[16];
  sprintf(buf, "%+ldm", diff);
  Sprite.drawString(30, 45, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold24pt7b);

  Sprite.drawRect(10, 105, 160, 1, 0xFF);

  Sprite.drawString(10, 120, "Gesamt:", (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  sprintf(buf, "%ld min", totalOvertimeMinutes);
  Sprite.drawString(20, 145, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);

  Sprite.pushSprite();
  delay(5000);
  M5.M5Ink.clear();
  M5.shutdown();
}

void syncTime() {
  Sprite.clear();
  Sprite.drawString(70, 90, "SYNC", (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  Sprite.pushSprite();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t timeout = millis() + 15000;
  while (WiFi.status() != WL_CONNECTED && millis() < timeout) delay(500);
  if (WiFi.status() == WL_CONNECTED) {
    configTime(GMT_OFFSET, DAYLIGHT_OFFSET, NTP_SERVER);
    struct tm ti;
    if (getLocalTime(&ti)) {
      RTC_TimeTypeDef TS;
      TS.Hours = (uint8_t)ti.tm_hour;
      TS.Minutes = (uint8_t)ti.tm_min;
      TS.Seconds = (uint8_t)ti.tm_sec;
      M5.rtc.SetTime(&TS);

      RTC_DateTypeDef DS;
      DS.Date = (uint8_t)ti.tm_mday;
      DS.Month = (uint8_t)(ti.tm_mon + 1);
      DS.Year = (uint16_t)(ti.tm_year + 1900);
      M5.rtc.SetDate(&DS);
    }
    WiFi.disconnect(true);
  }
}

void displayWelcomeScreen() {
  Sprite.clear();
  char buf[32];

  RTC_TimeTypeDef nowTime;
  M5.rtc.GetTime(&nowTime);
  sprintf(buf, "%02d:%02d", nowTime.Hours, nowTime.Minutes);
  Sprite.drawString(20, 40, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold24pt7b);

  Sprite.drawRect(20, 85, 160, 1, 0xFF);

  Sprite.drawString(15, 110, "Konto:", (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  sprintf(buf, "%+ld min", totalOvertimeMinutes);
  Sprite.drawString(25, 130, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);

  if (isWorkStarted) {
    sprintf(buf, "Ende: %02d:%02d", targetEndH, targetEndM);
    Sprite.drawString(15, 160, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  }
}

void displayFeierabendScreen() {
  M5.M5Ink.clear();
  Sprite.clear();
  char buf[16];
  snprintf(buf, sizeof(buf), "%dStd %dMin", work_hours, work_minutes);
  Sprite.drawString(15, 20, buf, (const lgfx::FixedBMPfont*)&fonts::FreeMonoBold12pt7b);
  Sprite.drawString(15, 60, "FINISH",   (const lgfx::FixedBMPfont*) &fonts::FreeMonoBold24pt7b);
  Sprite.drawString(15, 135, "Rocker UP:", (const lgfx::FixedBMPfont*) &fonts::FreeMonoBold12pt7b);
  Sprite.drawString(15, 160, "Feierabend", (const lgfx::FixedBMPfont*) &fonts::FreeMonoBold12pt7b);
}
