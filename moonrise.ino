#include <Adafruit_NeoPixel.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "Adafruit_seesaw.h" // Rotary encoder for iteration

// Display
#define ENABLE_GxEPD2_GFX 1
#include <GxEPD2_4G_4G.h> // Version 1.0.9
#include <GxEPD2_4G_BW.h>
#include <Fonts/FreeMonoBold9pt7b.h>
//#include <Fonts/FreeMonoBold18pt7b.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>


// Create the display
#define GxEPD2_DISPLAY_CLASS GxEPD2_4G_4G
#define GxEPD2_DRIVER_CLASS GxEPD2_213_GDEY0213B74 // GDEY0213B74 122x250, SSD1680, (FPC-A002 20.04.08)
GxEPD2_DISPLAY_CLASS<GxEPD2_DRIVER_CLASS, GxEPD2_DRIVER_CLASS::HEIGHT> display(GxEPD2_DRIVER_CLASS(/*CS=5*/ 27, /*DC=*/ 25, /*RST=*/26, /*BUSY=*/ -1)); // For my Sparkle Motion Mini

#include "moonbitmap.h"
#include "secrets.h"
#include "musicnotes.h"
#include "fullmoondates.h"
#include "Arduino.h"

#define TESTING 0

// CONSTANTS
#define ARRAYSIZE(x) (sizeof(x) / sizeof((x)[0]))

// leds
#define PIXEL_PIN   33  // Digital IO pin connected to the NeoPixels.
#define PIXEL_COUNT 12  // Number of NeoPixels
Adafruit_NeoPixel pixels(PIXEL_COUNT, PIXEL_PIN, NEO_GRBW);

#define BUZZER_PIN 32   // Piezo buzzer on pin 32
#define BUTTON_PIN BUTTON    // Button pin (change if needed)

const float LAT = 47.71;
const float LON = -122.1;

// GLOBALS

bool g_debugMode = false; // Used for rotary and bitmap testing

// Debug encoder. Not required.
#define ENCODER_SWITCH        24
Adafruit_seesaw ss;
bool encoder_enabled = false;
int32_t encoder_position = 0;

// moon data

struct tm g_moonriseTm;
time_t g_moonriseTime;
float g_todaysIllumination = 50.0f;
float g_moonAzimuth = 0.0f;

struct tm g_fullmoonTm = {};
time_t g_fullmoonTime;
struct tm g_fullmoonriseTm = {};
time_t g_fullmoonriseTime;

time_t g_sunriseTime;
time_t g_sunsetTime;

time_t g_now;
struct tm g_nowTm;
//int g_lastUpdateDay = 0;
int g_todaysBeepCount = 0;

int g_moonriseAlertPreBuffer = 60 * 60; // Play an early warning
int g_moonriseAlertPostBuffer = 60 * 11; // When the moon breaches mtns.
int g_moonriseAfterUpdateBuffer = 60 * 90; // Wait 90 minutes to update tomorrow's moonrise.
#if TESTING
g_moonriseAfterUpdateBuffer = 60 * 2;
#endif

String g_apiError = "";

// Weather enum and struct
enum WeatherType {
  WEATHER_CLEAR,
  WEATHER_PARTLY_CLOUDY,
  WEATHER_CLOUDY,
  WEATHER_RAINY
};

WeatherType g_sunsetWeather[4] = {WEATHER_CLEAR, WEATHER_CLEAR, WEATHER_CLEAR, WEATHER_CLEAR};

// Moon phase enum
enum MoonPhase {
  PHASE_NEW,
  PHASE_WAXING_CRESCENT,
  PHASE_FIRST_QUARTER,
  PHASE_WAXING_GIBBOUS,
  PHASE_FULL,
  PHASE_WANING_GIBBOUS,
  PHASE_LAST_QUARTER,
  PHASE_WANING_CRESCENT,
  PHASE_UNKNOWN
};

MoonPhase g_todaysPhase = PHASE_UNKNOWN;
MoonPhase g_pendingPhase = PHASE_UNKNOWN;
time_t g_pendingPhaseTime = 0;

// Add moon phase pixmap array and index for debug mode
const uint8_t* g_phasePixmaps[8] = {
  phase_new_116,
  phase_waxing_crescent_116,
  phase_first_quarter_116,
  phase_waxing_gibbous_116,
  moonBitmap2, //phase_full_116,
  phase_waning_gibbous_116,
  phase_third_quarter_116,
  phase_waning_crescent_116
};
int g_debugPhaseIndex = 0;
time_t g_lastPhaseChange = 0;


// ACCELERATED_TIME_DEBUG: Compress time for rapid testing
// Set to 26 hours before next full moon to test full moon window behavior
// Uncomment to enable: then 1 real hour = 360x speed (1 hour per ~10 seconds)
//#define ACCELERATED_TIME_DEBUG
#ifdef ACCELERATED_TIME_DEBUG
time_t getAcceleratedNow() {
  time_t current_time = time(nullptr);
  
  static time_t simulatedStart = 0;
  static time_t boostAheadBuffer = 0;
  if (simulatedStart == 0) {
    // On first call, populate g_fullmoonTime from the table if not already set
    const int buffer = 60 * 60 * 18;
    for (size_t i = 0; i < ARRAYSIZE(g_fullMoonData); ++i) {
      if (g_fullMoonData[i] + buffer > current_time) {
        g_fullmoonTime = g_fullMoonData[i];
        break;
      }
    }
    
    time_t computedStartTime = g_fullmoonTime - (26 * 60 * 60);
    boostAheadBuffer = computedStartTime - current_time;
    
    simulatedStart = computedStartTime;
  }

  current_time += boostAheadBuffer;
  
  // 1 hour passes every 10 seconds: 3600/10 = 360x speedup
  return simulatedStart + (current_time - simulatedStart) * 360;
}

#define GET_NOW() getAcceleratedNow()
#else
#define GET_NOW() time(nullptr)
#endif

void setup()
{
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  // General setup
  Serial.begin(115200);
  Serial.println();
  Serial.println("setup");
  SPI.begin(14 /* SCK */, -1 /* MISO not used */, 13 /* MOSI / SDI / HSPID */);
  delay(100);

  // LEDs
  pixels.begin();
  pixels.setBrightness(192);
  pixels.fill(pixels.Color(0, 0, 0, 255));
  pixels.show();

  // Display setup
  display.init(115200);
  display.setRotation(1);

  Serial.println("hw setup done");

  WiFi.begin(SECRET_SSID, SECRET_PASS);

  setupEncoder();

  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected to WiFi!");
  Serial.println(WiFi.localIP());

  setTime();
  g_now = GET_NOW();
  localtime_r(&g_now, &g_nowTm);

  fetchNextFullMoon();
  fetchFullMoonriseData();

  g_moonriseTime = g_now;
  g_moonriseTm = *localtime(&g_moonriseTime);
  
  bool hasMoonrise = fetchTodaysAstronomyData();
  updateWeather();
  if (!hasMoonrise)
  {
#if defined(ACCELERATED_TIME_DEBUG)
    g_moonriseTime = g_now;
    g_moonriseTm = *localtime(&g_moonriseTime);
#endif
    updateNextMoonrise(true);
  }
  else
  {
    Serial.println("Today's moonrise is still upcoming.");
    drawDisplay();
  }
}

void loop()
{
  // Update time
  g_now = GET_NOW();
  localtime_r(&g_now, &g_nowTm);
#ifdef ACCELERATED_TIME_DEBUG
  debugPrintTime("Looping", g_nowTm);
#endif

  // If it's 20 hours past sunrise, fetch the moonrise and sunset/sunrise again.
  const time_t updateInterval = 20 * 60 * 60;
  if (g_now > g_sunriseTime + updateInterval) {
    fetchTodaysAstronomyData();
  }

  handleMoonriseTone();
  updateNextMoonrise(false);
  
#ifndef ACCELERATED_TIME_DEBUG
  if (updateWeather())
  {
    drawDisplay();
  }
#endif

  updateMonthly();
  updatePhase();
  updatePixelColor();

  checkForLongButtonPress();
  updateEncoder();

  if (encoder_enabled)
  {
    delay(200);
  }
  else
  {
    sleep(1);
  }

  if (g_apiError.length() > 0)
  {
    drawDisplay();
    // Draw Pixels green
    pixels.fill(pixels.Color(0, 150, 0, 100)); // Green color
    pixels.show();
    Serial.println("API error occurred. Sleeping for 1 hour.");
    sleep(/*hour*/ 60 * 60); // Sleep for 1 hour if there's an API error
    g_apiError = "";
  }
}

void updatePhase()
{
  if (g_pendingPhaseTime > 0 && g_now >= g_pendingPhaseTime && g_pendingPhase != PHASE_UNKNOWN)
  {
    // We download the moon phase a day in advance, but now's the time to show it.
    g_todaysPhase = g_pendingPhase;
    g_pendingPhase = PHASE_UNKNOWN;
    g_pendingPhaseTime = 0;

    Serial.println("Updating phase to: " + String(g_todaysPhase));
    // Update the display
    drawDisplay();
  }

  // Debug mode: rotate moon phase every 15 seconds
  // if (g_debugMode)
  // {
  //   if (g_now - g_lastPhaseChange >= 15)
  //   {
  //     g_lastPhaseChange = g_now;
  //     g_debugPhaseIndex = (g_debugPhaseIndex + 1) % 8;
  //     drawDisplay();
  //   }
  // }
}

// If it's past the moonrise time, fetch tomorrow's moonrise.
// populates g_moonriseTime and g_moonriseTm
void updateNextMoonrise(bool force)
{
  if (g_now > g_moonriseTime + g_moonriseAfterUpdateBuffer || force)
  {
    Serial.println("Past today's moonrise. Fetching tomorrow's moonrise.");

    struct tm tomorrowTm = g_moonriseTm;
    tomorrowTm.tm_mday += 1;
    mktime(&tomorrowTm);

    MoonPhase moonPhase = PHASE_UNKNOWN;
    bool success = fetchMoonriseForDate(tomorrowTm, g_moonriseTm, moonPhase);
    if (!success) {
      tomorrowTm.tm_mday += 1;
      mktime(&tomorrowTm);
      // Some days don't have moonrise
      debugPrintTime("Skip a moonrise day", tomorrowTm);
      success = fetchMoonriseForDate(tomorrowTm, g_moonriseTm, moonPhase);
    }
    if (success)
    {
      g_todaysBeepCount = 0;
      g_moonriseTime = mktime(&g_moonriseTm);
      g_pendingPhase = moonPhase;
      g_pendingPhaseTime = mktime(&tomorrowTm);
      debugPrintTime("Tomorrow's moonrise", g_moonriseTm);
      debugPrintTime("Pending phase time", tomorrowTm);
    }
    else
    {
      Serial.println("Failed to fetch tomorrow's moonrise.");
    }

    drawDisplay();
  }
}

void updatePixelColor()
{

  //Update the leds every 30 seconds.
  static time_t lastUpdate = 0;
  if (g_now - lastUpdate < 30) { return; }
  lastUpdate = g_now;

  int brightness = calculateLedBrightness();
  uint8_t warm = brightness + encoder_position * 10;
  uint8_t blue = warm * 0.6; // + encoder_position * 10;
  uint8_t red = 0;

  // Check if the full moon rise is today and it's a lunar eclipse.
  if (g_fullmoonriseTm.tm_mday == g_nowTm.tm_mday &&
      g_fullmoonriseTm.tm_mon == g_nowTm.tm_mon &&
      g_fullmoonriseTm.tm_year == g_nowTm.tm_year &&
      isLunarEclipse(g_fullmoonTime))
  {
    // Make it red for an eclipse.
    red = warm;
    blue = 0;
    warm = red * 0.2;
  }

  uint32_t color = pixels.Color(red, 0, blue, warm);
  pixels.fill(color);
  pixels.show();
}

int calculateLedBrightness()
{
  const int buffer = 2 * 60 * 60;

  // Calculate time windows
  time_t afterSunriseEnd = g_sunriseTime + buffer;
  time_t beforeSunsetStart = g_sunsetTime - buffer;
  struct tm midnightTm = g_nowTm;
  midnightTm.tm_hour = 0; midnightTm.tm_min = 0; midnightTm.tm_sec = 0;
  time_t midnight = mktime(&midnightTm);
  time_t sixAM = midnight + 6 * 60 * 60;
  time_t elevenPM = midnight + 23 * 60 * 60;

  int baseBrightness;

  if (g_now < sixAM){
    baseBrightness = 10;
  } else if (g_now < g_sunriseTime) {
    baseBrightness = 40;
  } else if (g_now < afterSunriseEnd) {
    baseBrightness = 100;
  } else if (g_now < beforeSunsetStart) {
    baseBrightness = 200;
  } else if (g_now < g_sunsetTime) {
    baseBrightness = 100;
  } else if (g_now < elevenPM) {
    baseBrightness = 40;
  } else {
    baseBrightness = 10;
  }

  // Within 36 hours before full moonrise, brightness boost.
  const int hour_buffer = 60 * 60;
  time_t delta = g_fullmoonriseTime + hour_buffer - g_now;

  float fullMoonBoost = 0.0;
  if (g_now > sixAM && g_now < elevenPM)
  {
    const time_t boostWindow = 36 * 3600;
    if (delta > 0 && delta <= boostWindow)
    {
      float factor = 1.0 - ((float)delta / boostWindow);
      fullMoonBoost = factor * 80.0;
    }
  }

  int brightness = baseBrightness + fullMoonBoost;
  brightness = min(brightness, 255);
  return brightness;
}

void setTime()
{
    // Set time from NTP
  configTzTime("PST8PDT", "pool.ntp.org");
  Serial.print("Waiting for NTP time");
  struct tm timeinfo;
  while (!getLocalTime(&timeinfo))
  {
    Serial.print(".");
    delay(500);
  }
  debugPrintTime("\nTime acquired from NTP:", timeinfo);
}

void handleMoonriseTone()
{
  // Play multiple different tones, 1 hour before, at time, and 10 after.
  // Play songs on calendar days: full moon -1, full moon day, +1 day, and +2 days
  // Calculate day difference based on calendar days
  struct tm fullMoonDayTm = g_fullmoonriseTm;
  fullMoonDayTm.tm_hour = 0; fullMoonDayTm.tm_min = 0; fullMoonDayTm.tm_sec = 0;
  time_t fullMoonMidnight = mktime(&fullMoonDayTm);
  
  struct tm todayMidnightTm = g_nowTm;
  todayMidnightTm.tm_hour = 0; todayMidnightTm.tm_min = 0; todayMidnightTm.tm_sec = 0;
  time_t todayMidnight = mktime(&todayMidnightTm);
  
  int dayDifference = (todayMidnight - fullMoonMidnight) / (24 * 60 * 60);
  if (dayDifference >= -1 && dayDifference <= 2)
  {
    switch (g_todaysBeepCount)
    {
      case 0:
        if (g_now >= g_moonriseTime - g_moonriseAlertPreBuffer) {
          g_todaysBeepCount++;
          Serial.println("Play! Pre-Moonrise time reached.");
          fetchTodaysAstronomyData(); // Azimuth
          drawDisplay();
          playMoonlightSonata();
        }
      break;
      case 1:
        if (g_now >= g_moonriseTime)
        {
          g_todaysBeepCount++;
          Serial.println("Play! Moonrise time reached.");
          fetchTodaysAstronomyData(); // Azimuth
          drawDisplay();
          playHereComesTheSun();
        }
      break;
      case 2:
        if (g_now >= g_moonriseTime + g_moonriseAlertPostBuffer)
        {
          g_todaysBeepCount++;
          Serial.println("Play! Post-Moonrise time reached.");
          fetchTodaysAstronomyData(); // Azimuth
          drawDisplay();
          playBadMoonRising();
        }
      break;
    }
  }
  else if (g_now >= g_moonriseTime && g_todaysBeepCount == 0)
  {
    Serial.println("Beep! Moonrise time reached.");
    g_todaysBeepCount++;

    // beep beep beep
    tone(BUZZER_PIN, NOTE_C5, 300);
    delay(333);
    tone(BUZZER_PIN, NOTE_G5, 300);
    delay(333);
    tone(BUZZER_PIN, NOTE_C6, 300);
    delay(500);
  }
} 

void updateMonthly()
{
  // Wait 2 days (48 hours) plus 12 hour buffer past full moonrise
  // so tones can play on days -1, 0, +1, +2
  const int day_buffer = 60 * 60 * 60;  // 48 hours + 12 hour buffer
  if (g_now > g_fullmoonriseTime + day_buffer)
  {
    Serial.println("Past full moon tones window. Updating to next full moon.");
    fetchNextFullMoon();
    fetchFullMoonriseData();
    drawDisplay();
  }
}

void drawDisplay()
{
  debugPrintTime("Drawing display at", g_nowTm);

  display.fillRect(0, 0, display.width(), display.height(), GxEPD_BLACK);

  // Use rotating phase in debug mode, otherwise use today's phase
  if (g_debugMode) {
    display.drawGreyPixmap(g_phasePixmaps[g_debugPhaseIndex], 2, 2, 10, 116, 116);
  } else {
    // Use g_todaysPhase, fallback to new moon if unknown
    int phaseIdx = (g_todaysPhase >= 0 && g_todaysPhase < 8) ? g_todaysPhase : PHASE_FULL;
    display.drawGreyPixmap(g_phasePixmaps[phaseIdx], 2, 2, 10, 116, 116);
  }

  // Draw weather icons for the next 4 days
  int icon_x[4] = {124, 154, 184, 214};

  for (int i = 0; i < 4; ++i)
  {
    switch (g_sunsetWeather[i])
    {
      case WEATHER_CLEAR:
        display.drawGreyPixmap(icon_clear_20, 2, icon_x[i], 14, 20, 20);
        break;
      case WEATHER_PARTLY_CLOUDY:
        display.drawGreyPixmap(icon_partlycloudy_20, 2, icon_x[i], 14, 20, 20);
        break;
      case WEATHER_CLOUDY:
        display.drawGreyPixmap(icon_cloudy_20, 2, icon_x[i], 14, 20, 20);
        break;
      case WEATHER_RAINY:
        display.drawGreyPixmap(icon_rain_20, 2, icon_x[i], 14, 20, 20);
        break;
    }
  }

  // Calculate how many days until full moonrise
  // and draw a line under the weather icon.
  if (g_fullmoonriseTime > g_now || g_fullmoonriseTm.tm_mday == g_nowTm.tm_mday)
  {
    int days_until_fullmoon = (g_fullmoonriseTime - g_now) / (60 * 60 * 24);
    Serial.printf("Days until full moonrise: %d\n", days_until_fullmoon);
    if (days_until_fullmoon >=0 && days_until_fullmoon < 4)
    {
        int x = icon_x[days_until_fullmoon];
        int y = 34 + 1;
        display.drawLine(x, y, x + 20, y, GxEPD_WHITE);
    }
  }

  if (g_apiError.length() > 0)
  {
    display.setCursor(120, 52);
    display.print(g_apiError);
    display.display();
  
    sleep(2);
    display.powerOff();
    return;
  }

  display.setFont(&FreeSansBold9pt7b);
  display.setTextColor(GxEPD_WHITE);
  display.setCursor(124, 52);
  display.print("moonrise");

  // Moonrise time
  display.setFont(&FreeSansBold18pt7b);
  display.setCursor(124, 88);
  String moonriseTimeStr = formatTime(g_moonriseTm);
  display.print(moonriseTimeStr);

  // Moon azimuth
  const time_t fullMoonWindow = 27 * 60 * 60;
  if (abs(g_now - g_fullmoonriseTime) <= fullMoonWindow && 
    abs(g_now - g_moonriseTime) <= 30 * 60 || TESTING) {
    display.setFont(&FreeSansBold9pt7b);
    display.setTextColor(GxEPD_WHITE);
    display.setCursor(214, 81);
    char azBuf[32];
    snprintf(azBuf, sizeof(azBuf), "%.0f", g_moonAzimuth);
    display.print(azBuf);
  }
  //  else {
  //   debugPrintTime("Skipping azimuth at", g_nowTm);
  //   debugPrintTime("Moonrise time", g_moonriseTm);
  //   debugPrintTime("Full moonrise time", g_fullmoonriseTm);
  // }

  // Full moonrise
  display.setFont(&FreeSansBold9pt7b);
  display.setCursor(124, 114);
  
  char formatted[32];
  snprintf(formatted, sizeof(formatted), "%.3s %d/%d  %d:%02d%s",
            &"SunMonTueWedThuFriSat"[g_fullmoonriseTm.tm_wday * 3],
            g_fullmoonriseTm.tm_mon + 1,
            g_fullmoonriseTm.tm_mday,
            (g_fullmoonriseTm.tm_hour % 12 == 0) ? 12 : g_fullmoonriseTm.tm_hour % 12,
            g_fullmoonriseTm.tm_min,
            (g_fullmoonriseTm.tm_hour < 12) ? "a" : "");

  // If the text wraps, adjust the cursor position left.
  int16_t x1, y1;
  uint16_t w, h;
  display.getTextBounds(formatted, 124, 114, &x1, &y1, &w, &h);
  
  if (h > 20)
  {
    Serial.printf("Formatted string size: (%d, %d)\n", w, h);
    display.setCursor(118, 114);
  }
  
  display.print(formatted);


  display.display();
  
  sleep(2);
  display.powerOff();
  Serial.println("Display Power off");
}

// Populates g_fullmoonTime and g_fullmoonTm with the 100% full moon time.
void fetchNextFullMoon()
{
  // Assume that a full moon that happened in the last (buffer time) is still the "next"
  const int buffer = 60 * 60 * 18;
  for (size_t i = 0; i < ARRAYSIZE(g_fullMoonData); ++i)
  {
    if (g_fullMoonData[i] + buffer > g_now)
    {
      g_fullmoonTime = g_fullMoonData[i];
      g_fullmoonTm = *localtime(&g_fullmoonTime);

      debugPrintTime("Next full moon: ", g_fullmoonTm);
      return;
    }
  }

  Serial.println("No upcoming full moon found in data.");
}

// The API reports problems (e.g. quota exceeded) as valid JSON with a "message"
// field and no astronomy data. Treat those as errors so we back off for an hour
// instead of retrying every loop.
bool isAstronomyResponseValid(JsonDocument& doc)
{
  return doc["message"].isNull() && !doc["sunrise"].isNull();
}

// Populates g_moonriseTm and g_moonriseTime from ipgeolocation
bool fetchTodaysAstronomyData()
{
  bool returnValue = false;
  Serial.println("Fetching today's moonrise from API.");

  HTTPClient http;
  // https://app.ipgeolocation.io/dashboard
  String url = "http://api.ipgeolocation.io/astronomy?apiKey=" + String(IPGEO_API_KEY) +
               "&lat=" + String(LAT, 6) + 
               "&long=" + String(LON, 6);

  http.begin(url);
  int httpCode = http.GET();

  if (httpCode > 0)
  {
    String payload = http.getString();
    Serial.println();
    Serial.println(payload);
    Serial.println();

    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);

    if (error)
    {
      Serial.println("Failed to parse JSON");
      g_apiError = "Error: fetchTodaysAstronomyData s";
      return false;
    }

    if (!isAstronomyResponseValid(doc))
    {
      Serial.println("API returned an error response (quota exceeded?).");
      g_apiError = "Error: API limit";
      http.end();
      return false;
    }

    // Extract the data from the JSON
    const char* moonriseStr = doc["moonrise"] | "unknown";
    g_moonAzimuth = doc["moon_azimuth"].as<float>();
    const char* sunriseStr = doc["sunrise"] | "6:30";
    const char* sunsetStr = doc["sunset"] | "19:30";
    g_todaysIllumination = fabs(doc["moon_illumination_percentage"].as<float>());
    String phaseStr = doc["moon_phase"] | "unknown";
    g_todaysPhase = phaseStringToEnum(phaseStr);

    int hr, min;
    if (sscanf(moonriseStr, "%d:%d", &hr, &min) == 2) {
      g_moonriseTm = g_nowTm;
      g_moonriseTm.tm_hour = hr;
      g_moonriseTm.tm_min = min;
      g_moonriseTm.tm_sec = 0;
      returnValue = true;
    }
    else
    {
      // Some days don't have a moonrise.
      Serial.println("No moonrise today.");
    }

    g_moonriseTime = mktime(&g_moonriseTm);
    debugPrintTime("Moonrise time", g_moonriseTm);

    // Sunrise, sunset for brightness calculations.
    if (sscanf(sunriseStr, "%d:%d", &hr, &min) == 2)
    {
      struct tm sunriseTm = g_nowTm;
      sunriseTm.tm_hour = hr;
      sunriseTm.tm_min = min;
      sunriseTm.tm_sec = 0;
      g_sunriseTime = mktime(&sunriseTm);
      debugPrintTime("Sunrise time", sunriseTm);
    }
    else
    {
      Serial.println("No sunrise time");
    }

    if (sscanf(sunsetStr, "%d:%d", &hr, &min) == 2)
    {
      struct tm sunsetTm = g_nowTm;
      sunsetTm.tm_hour = hr;
      sunsetTm.tm_min = min;
      sunsetTm.tm_sec = 0;
      g_sunsetTime = mktime(&sunsetTm);
      debugPrintTime("Sunset time", sunsetTm);
    }
  }
  else
  {
    Serial.printf("HTTP request failed, error: %s\n", http.errorToString(httpCode).c_str());
    g_apiError = "Error: fetchTodaysAstronomyData";
  }

  http.end();
  return returnValue;
}

// Download the moonrise for a date from ipgeolocation.
bool fetchMoonriseForDate(const struct tm& dateTm, struct tm& moonriseTmOut, MoonPhase& moonPhaseOut)
{
  char dateStr[64];
  snprintf(dateStr, sizeof(dateStr), "%04d-%02d-%02d", dateTm.tm_year + 1900, dateTm.tm_mon + 1, dateTm.tm_mday);

  HTTPClient http;
  String url = "http://api.ipgeolocation.io/astronomy?apiKey=" + String(IPGEO_API_KEY) +
               "&lat=" + String(LAT, 6) +
               "&long=" + String(LON, 6) +
               "&date=" + dateStr;

  http.begin(url);
  int httpCode = http.GET();

  bool success = false;
  if (httpCode > 0)
  {
    String payload = http.getString();
    Serial.println();
    Serial.println(payload);
    Serial.println();

    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);

    if (!error && !isAstronomyResponseValid(doc))
    {
      Serial.println("API returned an error response (quota exceeded?).");
      g_apiError = "Error: API limit";
    }
    else if (!error)
    {
      const char* moonrise = doc["moonrise"] | "unknown";
      const char* moonriseStr = (moonrise[0] == '0') ? moonrise + 1 : moonrise;
      const String phaseStr = doc["moon_phase"] | "unknown";
      moonPhaseOut = phaseStringToEnum(phaseStr);

      int hour, minute;
      if (sscanf(moonriseStr, "%d:%d", &hour, &minute) == 2)
      {
        moonriseTmOut = dateTm;
        moonriseTmOut.tm_hour = hour;
        moonriseTmOut.tm_min = minute;
        moonriseTmOut.tm_sec = 0;
        success = true;
      }
    }
    else
    {
      Serial.println("Failed to parse JSON for moonrise.");
      g_apiError = "Error: fetchMoonriseForDate s";
    }
  }
  else
  {
    Serial.printf("HTTP request failed, error: %s\n", http.errorToString(httpCode).c_str());
    g_apiError = "Error: fetchMoonriseForDate";
  }

  http.end();
  return success;
}

// Fetch moonrise for the full moon date of interest.
// Rounding to nearest moonrise.
void fetchFullMoonriseData()
{
  if (g_fullmoonTm.tm_year <= 0 || g_debugMode)
  {
    return;
  }

  struct tm workingFullmoonTm = actualOrPriorFullmoonBestRise(g_fullmoonTm);
  MoonPhase moonPhase;
  if (fetchMoonriseForDate(workingFullmoonTm, g_fullmoonriseTm, moonPhase))
  {
    g_fullmoonriseTime = mktime(&g_fullmoonriseTm);
    debugPrintTime("Full moon rise time", g_fullmoonriseTm);
  }
  else
  {
    g_fullmoonriseTm = g_fullmoonTm;
    g_fullmoonriseTime = mktime(&g_fullmoonriseTm);
    Serial.println("Failed to fetch moonrise for full moon date.");
    //g_apiError = "Error: fetchFullMoonriseData s";
  }
}

// WEATHER

// Classify weather based on cloud cover and precipitation probability
WeatherType classifyWeather(int cloud_cover, int precipitation_probability)
{
  if (precipitation_probability >= 40) {
    return WEATHER_RAINY;
  } else if (cloud_cover >= 70) {
    return WEATHER_CLOUDY;
  } else if (cloud_cover >= 30) {
    return WEATHER_PARTLY_CLOUDY;
  } else {
    return WEATHER_CLEAR;
  }
}

// Find the index in the Open-Meteo hourly time array closest to a given time_t
int findClosestHourIndex(JsonArray timeArray, time_t targetTime)
{
  int closestIdx = 0;
  long minDiff = LONG_MAX;
  for (int i = 0; i < timeArray.size(); ++i)
  {
    const char* timeStr = timeArray[i];
    struct tm tmStruct = {};
    // Parse ISO8601 string: "YYYY-MM-DDTHH:MM"
    sscanf(timeStr, "%d-%d-%dT%d:%d",
           &tmStruct.tm_year, &tmStruct.tm_mon, &tmStruct.tm_mday,
           &tmStruct.tm_hour, &tmStruct.tm_min);
    tmStruct.tm_year -= 1900;
    tmStruct.tm_mon -= 1;
    tmStruct.tm_sec = 0;
    time_t t = mktime(&tmStruct);
    long diff = labs((long)(t - targetTime));
    if (diff < minDiff)
    {
      minDiff = diff;
      closestIdx = i;
    }
  }
  return closestIdx;
}

// Get and classify weather at sunset using Open-Meteo hourly arrays
WeatherType getWeatherAtSunset(JsonArray timeArray, JsonArray cloudArray, JsonArray precipArray, time_t sunsetTime)
{
  int idx = findClosestHourIndex(timeArray, sunsetTime);
  Serial.print("findClosestHourIndex: ");
  Serial.println(idx);
  int cloud = cloudArray[idx] | 0;
  int precip = precipArray[idx] | 0;
  Serial.printf("Weather at sunset: cloud_cover=%d, precipitation_probability=%d\n", cloud, precip);
  return classifyWeather(cloud, precip);
}

// Update weather if more than 6 hours have passed since last update
bool updateWeather()
{
  static time_t last_weather_update = 0;
  const time_t interval = 60 * 60 * 6; // 6 hours
  if (g_now - last_weather_update > interval) {
    updateSunsetWeather4Days();
    last_weather_update = g_now;
    return true;
  }
  return false;
}

// Helper to fetch hourly weather and set g_sunsetWeather[4] for 4 days
void updateSunsetWeather4Days()
{
  HTTPClient http;
  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") + String(LAT, 6) +
               "&longitude=" + String(LON, 6) +
               "&hourly=cloud_cover,precipitation_probability" +
               "&forecast_days=4&timezone=auto";
  http.begin(url);
  int httpCode = http.GET();
  if (httpCode > 0)
  {
    String payload = http.getString();
    Serial.println("Weather API:");
    Serial.println(payload);
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);
    if (!error)
    {
      JsonArray timeArray = doc["hourly"]["time"].as<JsonArray>();
      JsonArray cloudArray = doc["hourly"]["cloud_cover"].as<JsonArray>();
      JsonArray precipArray = doc["hourly"]["precipitation_probability"].as<JsonArray>();
      for (int i = 0; i < 4; ++i)
      {
        time_t sunset = getSunsetTimeForDay(i);
        g_sunsetWeather[i] = getWeatherAtSunset(timeArray, cloudArray, precipArray, sunset);
      }
    }
    else
    {
      Serial.println("Failed to parse hourly weather JSON");
      g_apiError = "Error: updateSunsetWeather4Days parsing";
    }
  }
  else
  {
    Serial.printf("Hourly weather HTTP request failed, error: %s\n", http.errorToString(httpCode).c_str());
    g_apiError = "Error: updateSunsetWeather4Days" + http.errorToString(httpCode);
  }
  http.end();
}

// Helper to get sunset time_t for a given day offset (0 = today)
time_t getSunsetTimeForDay(int dayOffset)
{
  struct tm sunsetTm = g_nowTm;
  sunsetTm.tm_mday += dayOffset;
  mktime(&sunsetTm); // Normalize date
  // Use today's sunset hour/minute for each day (or fetch if you have per-day sunset)
  sunsetTm.tm_hour = localtime(&g_sunsetTime)->tm_hour;
  sunsetTm.tm_min = localtime(&g_sunsetTime)->tm_min;
  sunsetTm.tm_sec = 0;
  return mktime(&sunsetTm);
}

// Check if the button is pressed (goes LOW)
bool checkForLongButtonPress()
{
  if (digitalRead(BUTTON_PIN) == HIGH)
  {
    return false;
  }
  unsigned long pressStart = millis();
  while (digitalRead(BUTTON_PIN) == LOW)
  {
    delay(20);
    // Wait for release
  }
  unsigned long pressDuration = millis() - pressStart;
  Serial.print("Button pressed: ");
  Serial.print(pressDuration);
  if (pressDuration > 500)
  {
    //g_debugMode = !g_debugMode;
    playBadMoonRising();
    Serial.print("Debug mode toggled: ");
    Serial.println(g_debugMode ? "ON" : "OFF");
    delay(500);
    return true;
  }
  delay(100);
  return false;
}

// ---- SONG FUNCTIONS ----

// ---- Utility function to play a melody ----
void playMelody(int *melody, int *durations, int size)
{
  for (int i = 0; i < size; i++)
  {
    tone(BUZZER_PIN, melody[i], durations[i]);
    delay(durations[i] + 25); // Small pause between notes
  }
  noTone(BUZZER_PIN); // Stop sound
}

// Moonlight Sonata (Simplified)
void playMoonlightSonata()
{
  int melody[] = { NOTE_GS3, NOTE_CS4, NOTE_E4, NOTE_GS3, NOTE_CS4, NOTE_E4, NOTE_GS3, NOTE_CS4, NOTE_E4, NOTE_GS3, NOTE_CS4, NOTE_E4 };
  int durations[] = { 300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 300, 300 };

  playMelody(melody, durations, ARRAYSIZE(melody));
}

// Bad Moon Rising
void playBadMoonRising()
{
  int melody[] = { NOTE_A4, NOTE_A4, NOTE_F4, NOTE_G4, NOTE_F4, NOTE_G4, NOTE_F4, NOTE_A4, NOTE_F4 };
  int durations[] = { 330, 718, 334, 334, 334, 334, 206, 462, 900 };
  playMelody(melody, durations, ARRAYSIZE(melody));
}

// Here Comes the Sun
void playHereComesTheSun()
{
  int melody[] = { NOTE_B4, NOTE_A4, NOTE_B4, NOTE_G4, NOTE_B4, NOTE_G4, NOTE_A4, NOTE_B4 };
  int durations[] = { 200, 400, 400, 600, 200, 200, 200, 200 };
  playMelody(melody, durations, ARRAYSIZE(melody));
}

// Subtract a day from the full moon, if the prior night is a better match. (8am)
struct tm actualOrPriorFullmoonBestRise(const struct tm& fullmoonTm)
{
  struct tm result;
  if (fullmoonTm.tm_hour < 8)
  {
    time_t fullmoonTime = mktime((struct tm*)&fullmoonTm);
    fullmoonTime -= 86400;
    result = *localtime(&fullmoonTime);
  }
  else
  {
    result = fullmoonTm;
  }
  return result;
}


void setupEncoder()
{
  if (ss.begin(0x36))
  {
    encoder_enabled = true;
    Serial.println("seesaw started");

    ss.pinMode(ENCODER_SWITCH, INPUT_PULLUP);

    // get starting position
    encoder_position = ss.getEncoderPosition();

    delay(10);
    ss.setGPIOInterrupts((uint32_t)1 << ENCODER_SWITCH, 1);
    ss.enableEncoderInterrupt();
  }
}

void updateEncoder()
{
  if (encoder_enabled)
  {
    int32_t new_position = ss.getEncoderPosition();
    if (encoder_position != new_position)
    {
      Serial.println(new_position);
      encoder_position = new_position;
    }

    if (!ss.digitalRead(ENCODER_SWITCH))
    {
      Serial.println("Button pressed!");

      int delta = encoder_position * 10;
      tone(BUZZER_PIN, NOTE_C5, 250 + delta);
      delay(100);
      tone(BUZZER_PIN, NOTE_G5, 250 + delta);
      delay(100);
      tone(BUZZER_PIN, NOTE_C6, 250 + delta);
      delay(500);
    }
  }
}


String formatDate(const struct tm& timeinfo)
{
  char buffer[64];
  snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d", 
           timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday);
  return String(buffer);
}

String formatTime(const struct tm& timeinfo)
{
  char buffer[64];
  int displayHour = timeinfo.tm_hour % 12 == 0 ? 12 : timeinfo.tm_hour % 12;
  const char* formatter = timeinfo.tm_hour < 12 ? "%d:%02da" : "%d:%02d";
  snprintf(buffer, sizeof(buffer), formatter, displayHour, timeinfo.tm_min);
  return String(buffer);
}

void debugPrintTime(const char* label, const struct tm& timeinfo)
{
  Serial.print(label);
  Serial.print(": ");
  Serial.print(formatDate(timeinfo));
  Serial.print(" ");
  Serial.println(formatTime(timeinfo));
}

struct tm parseIso8601(const char* iso)
{
    struct tm t = {};
    sscanf(iso, "%4d-%2d-%2dT%2d:%2d",
        &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min);
    t.tm_year -= 1900;
    t.tm_mon -= 1;
    t.tm_sec = 0;
    t.tm_isdst = -1;
    return t;
}

// Helper to check if a time_t is a lunar eclipse
bool isLunarEclipse(time_t time)
{
  for (size_t i = 0; i < ARRAYSIZE(lunarEclipseDates); ++i)
  {
    if (lunarEclipseDates[i] == time)
    {
      return true;
    }
  }
  return false;
}

// Helper to map phase string to enum
MoonPhase phaseStringToEnum(const String& phase) {
  if (phase == "NEW_MOON") return PHASE_NEW;
  if (phase == "WAXING_CRESCENT") return PHASE_WAXING_CRESCENT;
  if (phase == "FIRST_QUARTER") return PHASE_FIRST_QUARTER;
  if (phase == "WAXING_GIBBOUS") return PHASE_WAXING_GIBBOUS;
  if (phase == "FULL_MOON") return PHASE_FULL;
  if (phase == "WANING_GIBBOUS") return PHASE_WANING_GIBBOUS;
  if (phase == "LAST_QUARTER") return PHASE_LAST_QUARTER;
  if (phase == "WANING_CRESCENT") return PHASE_WANING_CRESCENT;
  return PHASE_UNKNOWN;
}
