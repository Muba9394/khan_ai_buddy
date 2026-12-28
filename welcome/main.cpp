// Khan's Companion - AI Buddy v2
// Main screen: NEXT PRAYER + time + countdown.  Touch (jumper GPIO3 -> 3V3) = next screen.
// Screens: 7 Air quality | 8 Money | 9 Status. Habits popups: water/stretch/eyes/sleep (see HABITS[]). 0 Next prayer | 1 All prayer times | 2 Clock+date | 3 Weather | 4 Tech/AI news | 5 AI Buddy | 6 Phone notifications
// Screens change automatically (15 s prayer, 8 s others); touch also moves to the next screen.
// Wi-Fi: set WIFI_SSID / WIFI_PASS in src/secrets.h (phone hotspot, 2.4 GHz). API_KEY is only for the AI Buddy note.
#include <Arduino.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <sys/time.h>
#include "esp_sntp.h"
#include <Preferences.h>
#define NO_BLE 1                  // Bluetooth removed (Wi-Fi + ntfy do everything); delete this line to try it again
#if __has_include(<BLE.h>) && !defined(NO_BLE)          // arduino-esp32 4.0 BLE library (new API); otherwise everything else still builds
#define HAVE_BLE 1
#include <BLE.h>
#endif
#include "secrets.h"
#if __has_include(<ArduinoOTA.h>) && defined(OTA_PASS)      // wireless code update: only when you add  #define OTA_PASS "..."  in secrets.h
#define HAVE_OTA 1
#include <ArduinoOTA.h>
#endif

#define TZ_OFFSET_SEC 19800          // India UTC+5:30
#define PIN_TOUCH 3
#define DEFAULT_LAT 13.0827f         // Chennai, used if the location lookup fails
#define DEFAULT_LON 80.2707f
#define PRAYER_METHOD 1              // 1 = Karachi (common in India). 2 ISNA, 3 MWL, 4 Umm al-Qura
#define PRAYER_SCHOOL 1              // 1 = Hanafi Asr, 0 = Shafi Asr
#define S_FACE 13                    // animated face (touch = pet)
#define S_EXTRA 14                   // prayer extras: Qibla, Ishraq, Tahajjud, Ramadan
#define NAUTO 15                     // auto-rotating info screens 0..14
#define S_TAS   (NAUTO)              // touch apps (long press cycles through them)
#define S_POMO  (NAUTO + 1)
#define S_SW    (NAUTO + 2)
#define S_REFLEX (NAUTO + 3)
#define S_DICE  (NAUTO + 4)
#define S_COIN  (NAUTO + 5)
#define S_LOG   (NAUTO + 6)          // prayer log (touch = tick the prayer you just prayed)
#define S_FLAP  (NAUTO + 7)          // flappy buddy game (touch = flap)
#define S_BALL  (NAUTO + 8)          // magic 8 ball
#define NSCREENS (NAUTO + 9)
#define NIGHT_START_H 23             // screen sleeps 11 PM .. 5 AM (prayer alerts still wake it)
#define NIGHT_END_H 5
#define PIN_BUZZ 10                  // optional active buzzer: (+) -> GPIO10, (-) -> G. Harmless if not connected
#define HIJRI_ADJUST 0               // +1 / -1 if the Hijri date is a day off from your local moon sighting
#ifndef NTFY_TOPIC
#define NTFY_TOPIC ""                // phone-notification relay topic (see secrets.h)
#endif
#ifndef GEMINI_KEY
#define GEMINI_KEY ""                // optional: Google Gemini key (free tier). Put it in secrets.h
#endif
// Gemini models are tried in this order (next one is used when a model gives 404 "no longer available")
static bool aiNoThink = false;   // set when a model rejects the "no thinking" setting
const char *GEMINI_MODELS[] = {"gemini-3.8-flash", "gemini-3.6-flash", "gemini-3.1-flash-lite", "gemini-2.5-flash"};
const int NGEMINI = 4; int geminiPick = 0;
// Fixed location (ip-api only knows the ISP's city, e.g. Salem). Comment this line out to use auto location again.
//#define FIXED_LOC 1
#define LOC_LAT 11.575f
#define LOC_LON 77.592f
#define LOC_NAME "Anthiyur"

U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, 9, 8);

float lat = LOC_LAT, lon = LOC_LON;          // fixed home location (ip lookup only knew the ISP city, so it is not used)
String city = LOC_NAME; bool locDirty = false, ratesFresh = false;
float tempC = NAN; int wcode = -1;
float hiC = NAN, loC = NAN; int rainP = -1, aqi = -1; float usdInr = NAN, btcInr = NAN;
uint32_t lastOk = 0;
bool wifiOk = false, timeOk = false;

const char *PNAME[6]  = {"Fajr", "Sunrise", "Dhuhr", "Asr", "Maghrib", "Isha"};
const char *PSHORT[6] = {"Fajr", "Sun", "Dhuhr", "Asr", "Magh", "Isha"};

// ---- Names of Allah (transliteration + meaning; the OLED font has no Arabic) ----
struct NameM { const char *n; const char *m; };
const NameM NAMES[] = {
{"Ar-Rahman","The Most Gracious"},{"Ar-Raheem","The Most Merciful"},{"Al-Malik","The King"},{"Al-Quddus","The Most Holy"},
{"As-Salam","The Source of Peace"},{"Al-Mu'min","The Giver of Faith"},{"Al-Muhaymin","The Guardian"},{"Al-Aziz","The Almighty"},
{"Al-Jabbar","The Compeller"},{"Al-Mutakabbir","The Supreme"},{"Al-Khaliq","The Creator"},{"Al-Bari","The Maker"},
{"Al-Musawwir","The Fashioner"},{"Al-Ghaffar","The Great Forgiver"},{"Al-Qahhar","The Subduer"},{"Al-Wahhab","The Giver of All"},
{"Ar-Razzaq","The Provider"},{"Al-Fattah","The Opener"},{"Al-Alim","The All-Knowing"},{"Al-Qabid","The Withholder"},
{"Al-Basit","The Expander"},{"Al-Khafid","The Abaser"},{"Ar-Rafi","The Exalter"},{"Al-Mu'izz","The Giver of Honour"},
{"Al-Mudhill","The Giver of Dishonour"},{"As-Sami","The All-Hearing"},{"Al-Basir","The All-Seeing"},{"Al-Hakam","The Judge"},
{"Al-Adl","The Just"},{"Al-Latif","The Subtle"},{"Al-Khabir","The All-Aware"},{"Al-Halim","The Forbearing"},
{"Al-Azim","The Magnificent"},{"Al-Ghafur","The Forgiving"},{"Ash-Shakur","The Appreciative"},{"Al-Ali","The Most High"},
{"Al-Kabir","The Most Great"},{"Al-Hafiz","The Preserver"},{"Al-Muqit","The Sustainer"},{"Al-Hasib","The Reckoner"},
{"Al-Jalil","The Majestic"},{"Al-Karim","The Generous"},{"Ar-Raqib","The Watchful"},{"Al-Mujib","The Responsive"},
{"Al-Wasi","The All-Encompassing"},{"Al-Hakim","The All-Wise"},{"Al-Wadud","The Loving"},{"Al-Majid","The Glorious"},
{"Al-Ba'ith","The Resurrector"},{"Ash-Shahid","The Witness"},{"Al-Haqq","The Truth"},{"Al-Wakil","The Trustee"},
{"Al-Qawiyy","The Most Strong"},{"Al-Matin","The Firm"},{"Al-Waliyy","The Protecting Friend"},{"Al-Hamid","The Praiseworthy"},
{"Al-Muhsi","The Counter of All"},{"Al-Mubdi","The Originator"},{"Al-Mu'id","The Restorer"},{"Al-Muhyi","The Giver of Life"},
{"Al-Mumit","The Bringer of Death"},{"Al-Hayy","The Ever-Living"},{"Al-Qayyum","The Self-Subsisting"},{"Al-Wajid","The Finder"},
{"Al-Wahid","The One"},{"Al-Ahad","The Unique"},{"As-Samad","The Eternal"},{"Al-Qadir","The All-Powerful"},
{"Al-Muqtadir","The Determiner"},{"Al-Muqaddim","The Expediter"},{"Al-Mu'akhkhir","The Delayer"},{"Al-Awwal","The First"},
{"Al-Akhir","The Last"},{"Az-Zahir","The Manifest"},{"Al-Batin","The Hidden"},{"Al-Wali","The Governor"},
{"Al-Muta'ali","The Self-Exalted"},{"Al-Barr","The Source of Goodness"},{"At-Tawwab","Acceptor of Repentance"},{"Al-Muntaqim","The Avenger"},
{"Al-Afuww","The Pardoner"},{"Ar-Ra'uf","The Compassionate"},{"Malik-ul-Mulk","Owner of Sovereignty"},{"Dhul-Jalali wal-Ikram","Lord of Majesty and Generosity"},
{"Al-Muqsit","The Equitable"},{"Al-Jami","The Gatherer"},{"Al-Ghani","The Self-Sufficient"},{"Al-Mughni","The Enricher"},
{"Al-Mani","The Preventer"},{"Ad-Darr","The Distresser"},{"An-Nafi","The Benefactor"},{"An-Nur","The Light"},
{"Al-Hadi","The Guide"},{"Al-Badi","The Incomparable Originator"},{"Al-Baqi","The Everlasting"},{"Al-Warith","The Inheritor"},
{"Ar-Rashid","The Guide to the Right Path"},{"As-Sabur","The Patient"}
};
const int NNAMES = sizeof(NAMES) / sizeof(NAMES[0]);

int pmin[6]; bool prayerOk = false, prayerCalc = false; int prayerDay = -1;   // prayerCalc = computed offline (no internet)

String news[12]; int newsN = 0;   // each entry: "TAG|headline"
String aiNote = ""; int aiErr = 0; String aiErrMsg = "";

uint32_t lastUpdate = 0, retryMs = 30UL * 60000UL, lastNtp = 0, lastAi = 0;
uint32_t lastTouch = 0, lastInteract = 0;
int screenNo = 0; bool lastT = false;
struct Notif { String t, m; };
String pendingAsk, aiAnswer, aiQuestion; uint32_t aiAnswerUntil = 0;
Notif notifs[5]; int nN = 0; uint32_t notifUntil = 0, lastPoll = 0, lastReconn = 0; long lastNtfyTime = 0; int pollCode = 0, pollN = 0;
enum Mode { ACTIVE, WALL, OFFM };
Mode mode = ACTIVE; int wallIdx = 0; uint32_t wallChange = 0, wallStart = 0;
int alertKey = -1, alertIdx = -1; uint32_t alertUntil = 0;
int remindKey = -1, remindIdx = -1; uint32_t remindUntil = 0;
#define SLEEP_AFTER_MS  600000UL     // 10 min idle -> Names-of-Allah wallpaper (dim)
#define SCREEN_OFF_MS   300000UL     // 5 more min -> screen off

void beep(int n, int onMs, int offMs) { for (int i = 0; i < n; i++) { digitalWrite(PIN_BUZZ, HIGH); delay(onMs); digitalWrite(PIN_BUZZ, LOW); if (i < n - 1) delay(offMs); } }
// non-prayer sounds are muted at night (22:30 to 05:00). Prayer and stand-up use beep() directly.
bool quietNow() { tm t; if (!getLocalTime(&t, 5)) return false; int m = t.tm_hour * 60 + t.tm_min; return m >= 22 * 60 + 30 || m < 5 * 60; }
void beepQ(int n, int onMs, int offMs) { if (!quietNow()) beep(n, onMs, offMs); }

// Hijri (Islamic) date, tabular calendar. Local moon sighting can differ by 1 day -> HIJRI_ADJUST
const char *HMON[12] = {"Muharram","Safar","Rabi I","Rabi II","Jumada I","Jumada II","Rajab","Shaban","Ramadan","Shawwal","Dhul Qadah","Dhul Hijjah"};
void hijriOf(const tm &ti, int *hd, int *hm, int *hy) {
  long Y = ti.tm_year + 1900, M = ti.tm_mon + 1, D = ti.tm_mday;
  long a = (14 - M) / 12, y = Y + 4800 - a, m = M + 12 * a - 3;
  long jd = D + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045 + HIJRI_ADJUST;
  long l = jd - 1948440 + 10632, n = (l - 1) / 10631;
  l = l - 10631 * n + 354;
  long j = ((10985 - l) / 5316) * ((50 * l) / 17719) + (l / 5670) * ((43 * l) / 15238);
  l = l - ((30 - j) / 15) * ((17719 * j) / 50) - (j / 16) * ((15238 * j) / 43) + 29;
  long mm = (24 * l) / 709;
  *hd = l - (709 * mm) / 24; *hm = mm; *hy = 30 * n + j - 30;
}

void centered(const char *t, int y) { u8g2.drawStr((128 - u8g2.getStrWidth(t)) / 2, y, t); }

void clean(String &s) { for (size_t i = 0; i < s.length(); i++) if ((uint8_t)s[i] < 32 || (uint8_t)s[i] > 126) s[i] = ' '; s.trim(); }

void drawWrapped(const String &s, int y0, int maxLines) {
  u8g2.setFont(u8g2_font_6x10_tf);
  String line = ""; int y = y0, n = 0, start = 0;
  while (start <= (int)s.length() && n < maxLines) {
    int sp = s.indexOf(' ', start);
    String w = (sp < 0) ? s.substring(start) : s.substring(start, sp);
    while (w.length() > 21) { u8g2.drawStr(0, y, w.substring(0, 21).c_str()); w = w.substring(21); y += 10; if (++n >= maxLines) return; }
    if (line.length() + w.length() + (line.length() ? 1 : 0) > 21) { u8g2.drawStr(0, y, line.c_str()); y += 10; n++; line = w; }
    else line += (line.length() ? " " : "") + w;
    if (sp < 0) break;
    start = sp + 1;
  }
  if (line.length() && n < maxLines) u8g2.drawStr(0, y, line.c_str());
}

const char *greeting(int h) {
  if (h >= 5 && h < 12)  return "Good Morning";
  if (h >= 12 && h < 17) return "Good Afternoon";
  if (h >= 17 && h < 21) return "Good Evening";
  return "Good Night";
}

const char *wtext(int c) {
  if (c < 0) return "--";
  if (c == 0) return "Clear sky";
  if (c <= 2) return "Partly cloudy";
  if (c == 3) return "Cloudy";
  if (c == 45 || c == 48) return "Fog";
  if (c >= 51 && c <= 57) return "Drizzle";
  if (c >= 61 && c <= 67) return "Rain";
  if (c >= 80 && c <= 82) return "Rain showers";
  if (c >= 95) return "Thunderstorm";
  return "Weather";
}

void fmt12(int mins, char *out, bool space) {
  mins = ((mins % 1440) + 1440) % 1440;
  int h = mins / 60, m = mins % 60, h12 = h % 12; if (h12 == 0) h12 = 12;
  snprintf(out, 12, space ? "%d:%02d %s" : "%d:%02d%s", h12, m, h < 12 ? "AM" : "PM");
}

// ---- fallback clock from the PC time at upload ----
static volatile bool ntpSynced = false;
static void ntpCb(struct timeval *) { ntpSynced = true; }     // called by the system when a real internet time sync happens
void setClockFromBuild() {
  static const char *mon = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char m[4] = {__DATE__[0], __DATE__[1], __DATE__[2], 0};
  tm t = {};
  t.tm_mon = (strstr(mon, m) - mon) / 3;
  t.tm_mday = atoi(__DATE__ + 4);
  t.tm_year = atoi(__DATE__ + 7) - 1900;
  t.tm_hour = atoi(__TIME__); t.tm_min = atoi(__TIME__ + 3); t.tm_sec = atoi(__TIME__ + 6) + 20;
  setenv("TZ", "UTC0", 1); tzset();
  time_t e = mktime(&t) - TZ_OFFSET_SEC;
  timeval tv = { e, 0 }; settimeofday(&tv, nullptr);
  sntp_set_time_sync_notification_cb(ntpCb);
  configTime(TZ_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com");
}

bool wifiConnect() {
  if (String(WIFI_SSID).startsWith("your-")) return false;
  if (WiFi.status() == WL_CONNECTED) { wifiOk = true; return true; }
  WiFi.mode(WIFI_STA); WiFi.setTxPower(WIFI_POWER_11dBm);   // lower current peaks (battery friendly)
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t s = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - s < 12000) delay(200);
  wifiOk = WiFi.status() == WL_CONNECTED;
  return wifiOk;
}

// ---- online data ----
// Wi-Fi positioning (Unwired Labs): scans nearby Wi-Fi networks and asks where they are. Needs  #define LOC_TOKEN "..."  in secrets.h
// Runs at start and then every 6 hours. Without a token the saved / fixed location (Anthiyur) is used.
void fetchLocation() {
#ifdef LOC_TOKEN
  static uint32_t lastFix = 0; static bool tried = false;
  if (tried && millis() - lastFix < 6UL * 3600000UL) return;
  tried = true; lastFix = millis();
  int n = WiFi.scanNetworks(false, false, false, 300);
  if (n < 2) { WiFi.scanDelete(); return; }
  JsonDocument q; q["token"] = LOC_TOKEN; q["address"] = 1;
  JsonArray w = q["wifi"].to<JsonArray>();
  for (int i = 0; i < n && i < 15; i++) { JsonObject o = w.add<JsonObject>(); o["bssid"] = WiFi.BSSIDstr(i); }
  WiFi.scanDelete();
  String body; serializeJson(q, body);
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(15000);
  if (!http.begin(cl, "https://us1.unwiredlabs.com/v2/process")) return;
  http.addHeader("Content-Type", "application/json");
  if (http.POST(body) == 200) {
    JsonDocument d;
    if (!deserializeJson(d, http.getString()) && String((const char*)(d["status"] | "")) == "ok" && (d["accuracy"] | 99999) <= 3000) {
      float la = d["lat"] | 0.0f, lo = d["lon"] | 0.0f;
      if (la != 0.0f || lo != 0.0f) {
        bool moved = fabsf(la - lat) > 0.02f || fabsf(lo - lon) > 0.02f;      // about 2 km
        lat = la; lon = lo; locDirty = true;
        String c = String((const char*)(d["address_detail"]["city"] | ""));
        if (c.length() == 0) c = String((const char*)(d["address_detail"]["county"] | ""));
        clean(c); if (c.length() > 18) c = c.substring(0, 18);
        city = c.length() ? c : String("My place");
        if (moved) prayerOk = false;                                              // new place: recompute prayer times
      }
    }
  }
  http.end();
#endif
}

void fetchWeather() {
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(15000);
  char url[320];
  snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f&current=temperature_2m,weather_code&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=auto&forecast_days=1", lat, lon);
  if (!http.begin(cl, url)) return;
  if (http.GET() == 200) {
    JsonDocument d;
    if (!deserializeJson(d, http.getString())) { tempC = d["current"]["temperature_2m"]; wcode = d["current"]["weather_code"]; hiC = d["daily"]["temperature_2m_max"][0] | NAN; loC = d["daily"]["temperature_2m_min"][0] | NAN; rainP = d["daily"]["precipitation_probability_max"][0] | -1; lastOk = millis(); }
  }
  http.end();
}

void fetchMarkets() {
  WiFiClientSecure cl; cl.setInsecure();
  { HTTPClient http; http.setTimeout(15000);
    if (http.begin(cl, "https://open.er-api.com/v6/latest/USD")) {
      if (http.GET() == 200) { JsonDocument d; if (!deserializeJson(d, http.getString())) { usdInr = d["rates"]["INR"] | NAN; if (!isnan(usdInr)) ratesFresh = true; } }
      http.end(); } }
  { HTTPClient http; http.setTimeout(15000);
    if (http.begin(cl, "https://api.coingecko.com/api/v3/simple/price?ids=bitcoin&vs_currencies=inr")) {
      if (http.GET() == 200) { JsonDocument d; if (!deserializeJson(d, http.getString())) { btcInr = d["bitcoin"]["inr"] | NAN; if (!isnan(btcInr)) ratesFresh = true; } }
      http.end(); } }
}

bool fetchPrayer(const tm &ti) {
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(15000);
  char url[320];
  snprintf(url, sizeof url, "https://api.aladhan.com/v1/timings/%02d-%02d-%04d?latitude=%.4f&longitude=%.4f&method=%d&school=%d",
           ti.tm_mday, ti.tm_mon + 1, ti.tm_year + 1900, lat, lon, PRAYER_METHOD, PRAYER_SCHOOL);
  if (!http.begin(cl, url)) return false;
  bool ok = false;
  if (http.GET() == 200) {
    JsonDocument d;
    if (!deserializeJson(d, http.getString())) {
      ok = true;
      for (int i = 0; i < 6; i++) {
        const char *v = d["data"]["timings"][PNAME[i]];
        if (!v || strlen(v) < 5) { ok = false; break; }
        pmin[i] = (v[0]-'0')*600 + (v[1]-'0')*60 + (v[3]-'0')*10 + (v[4]-'0');
      }
    }
  }
  http.end();
  if (ok) { prayerOk = true; prayerCalc = false; prayerDay = ti.tm_yday; }
  else Serial.println("Aladhan fetch failed -> using offline calculation");
  return ok;
}

// ---- offline prayer times (works with NO internet). Karachi 18/18, Hanafi Asr. Accuracy about +-2 min ----
static double dsin(double d) { return sin(d * DEG_TO_RAD); }
static double dcos(double d) { return cos(d * DEG_TO_RAD); }
static double fixh(double h) { h = fmod(h, 24.0); return h < 0 ? h + 24.0 : h; }
void calcPrayer(const tm &ti) {
  int Y = ti.tm_year + 1900, M = ti.tm_mon + 1, D = ti.tm_mday;
  if (M <= 2) { Y--; M += 12; }
  int A = Y / 100, B = 2 - A + A / 4;
  double jd = floor(365.25 * (Y + 4716)) + floor(30.6001 * (M + 1)) + D + B - 1524.5;
  double d = jd - 2451545.0;
  double g = fmod(357.529 + 0.98560028 * d, 360.0), q = fmod(280.459 + 0.98564736 * d, 360.0);
  double L = fmod(q + 1.915 * dsin(g) + 0.020 * dsin(2 * g), 360.0);
  double e = 23.439 - 0.00000036 * d;
  double RA = atan2(dcos(e) * dsin(L), dcos(L)) * RAD_TO_DEG / 15.0;
  double decl = asin(dsin(e) * dsin(L)) * RAD_TO_DEG;
  double eqt = q / 15.0 - fixh(RA);
  if (eqt > 12) eqt -= 24;
  if (eqt < -12) eqt += 24;
  double noon = 12 + TZ_OFFSET_SEC / 3600.0 - lon / 15.0 - eqt;
  auto ang = [&](double a) { double c = (-dsin(a) - dsin(lat) * dsin(decl)) / (dcos(lat) * dcos(decl)); if (c > 1) c = 1; if (c < -1) c = -1; return acos(c) * RAD_TO_DEG / 15.0; };
  double asrAng = atan(1.0 / ((PRAYER_SCHOOL ? 2.0 : 1.0) + tan(fabs(lat - decl) * DEG_TO_RAD))) * RAD_TO_DEG;
  double ca = (dsin(asrAng) - dsin(lat) * dsin(decl)) / (dcos(lat) * dcos(decl)); if (ca > 1) ca = 1; if (ca < -1) ca = -1;
  double asrT = acos(ca) * RAD_TO_DEG / 15.0;
  double t[6] = { noon - ang(18.0), noon - ang(0.833), noon, noon + asrT, noon + ang(0.833), noon + ang(18.0) };
  for (int i = 0; i < 6; i++) pmin[i] = (int)floor(fixh(t[i]) * 60.0 + 0.5);
  pmin[2] += 1;                                  // Dhuhr safety margin, like most calendars
  prayerOk = true; prayerCalc = true; prayerDay = ti.tm_yday;
}

// RSS: reads the first few <item><title> from a feed while it streams (no big memory use)
static void rssTitles(const char *url, const char *tag, int want, String *out, int &n) {
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.useHTTP10(true); http.setTimeout(15000); http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(cl, url)) return;
  if (http.GET() == 200) {
    WiFiClient *st = http.getStreamPtr(); String buf; bool inItem = false; int got = 0; uint32_t t0 = millis();
    while ((http.connected() || st->available()) && got < want && n < 12 && millis() - t0 < 15000) {
      if (!st->available()) { delay(2); continue; }
      char c = st->read(); buf += c;
      if (buf.length() > 900) buf.remove(0, buf.length() - 200);
      if (c != '>') continue;
      if (buf.endsWith("<item>")) { inItem = true; buf = ""; }
      else if (inItem && buf.endsWith("</title>")) {
        int a = buf.indexOf("<title>"); String t = a >= 0 ? buf.substring(a + 7, buf.length() - 8) : String("");
        t.replace("<![CDATA[", ""); t.replace("]]>", ""); t.replace("&amp;", "&"); t.replace("&#39;", "'"); t.replace("&#x27;", "'"); t.replace("&quot;", "\"");
        clean(t); if (t.length() > 90) t = t.substring(0, 90);
        if (t.length() > 5) { out[n++] = String(tag) + "|" + t; got++; }
        inItem = false; buf = "";
      }
    }
  }
  http.end();
}

// Hacker News (via Algolia, one small request) -> tech and AI headlines
static void hnTitles(const char *url, const char *tag, int want, String *out, int &n) {
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(15000);
  if (!http.begin(cl, url)) return;
  if (http.GET() == 200) {
    JsonDocument f; f["hits"][0]["title"] = true; JsonDocument d;
    if (!deserializeJson(d, http.getString(), DeserializationOption::Filter(f))) {
      int got = 0;
      for (JsonObject h : d["hits"].as<JsonArray>()) {
        if (got >= want || n >= 12) break;
        String t = String((const char*)(h["title"] | "")); clean(t); if (t.length() > 90) t = t.substring(0, 90);
        if (t.length() > 5) { out[n++] = String(tag) + "|" + t; got++; }
      }
    }
  }
  http.end();
}

// News mix: Tamil Nadu, India, World, Tech, AI (2 each). English text only (the screen font has no Tamil letters).
void fetchNews() {
  String tmp[12]; int n = 0;
  rssTitles("https://www.thehindu.com/news/national/tamil-nadu/feeder/default.rss", "TAMIL NADU", 2, tmp, n);
  rssTitles("https://www.thehindu.com/news/national/feeder/default.rss", "INDIA", 2, tmp, n);
  rssTitles("https://feeds.bbci.co.uk/news/world/rss.xml", "WORLD", 2, tmp, n);
  hnTitles("https://hn.algolia.com/api/v1/search?tags=front_page&hitsPerPage=2", "TECH", 2, tmp, n);
  hnTitles("https://hn.algolia.com/api/v1/search_by_date?tags=story&query=AI&hitsPerPage=2", "AI", 2, tmp, n);
  if (n > 0) { for (int i = 0; i < n; i++) news[i] = tmp[i]; newsN = n; }
}

bool geminiSet() { return String(GEMINI_KEY).length() > 20; }
bool aiKeySet() { return geminiSet(); }

const char *AI_SYSTEM = "You are Khan's warm, practical pocket buddy. Reply with ONE short note, under 95 characters, plain ASCII text, no emojis, no quotes. Encourage good habits, prayer and focus.";

void fetchAI(const tm &ti, const String &nextInfo) {
  if (!aiKeySet()) return;
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(25000);
  char prompt[200];
  const char *ask = (ti.tm_hour % 2) ? "Give me one short inspiring quote about discipline or faith." : "Give me one short note for now.";
  snprintf(prompt, sizeof prompt, "It is %02d:%02d. %s %s", ti.tm_hour, ti.tm_min, nextInfo.c_str(), ask);
  JsonDocument doc; String body, url; const char *txt = nullptr; JsonDocument r; String resp;
  for (int tries = 0; tries < NGEMINI && !txt; tries++) {
    url = String("https://generativelanguage.googleapis.com/v1beta/models/") + GEMINI_MODELS[geminiPick] + ":generateContent";
    if (!http.begin(cl, url)) return;
    http.addHeader("content-type", "application/json");
    http.addHeader("x-goog-api-key", GEMINI_KEY);
    doc.clear(); body = "";
    doc["system_instruction"]["parts"][0]["text"] = AI_SYSTEM;
    doc["contents"][0]["parts"][0]["text"] = prompt;
    doc["generationConfig"]["maxOutputTokens"] = 800;
    if (!aiNoThink) { if (strstr(GEMINI_MODELS[geminiPick], "2.5")) doc["generationConfig"]["thinkingConfig"]["thinkingBudget"] = 0; else doc["generationConfig"]["thinkingConfig"]["thinkingLevel"] = "minimal"; }
    serializeJson(doc, body);
    int code = http.POST(body);
    if (code == 400 && !aiNoThink) aiNoThink = true;
    if (code == 200) { if (!deserializeJson(r, http.getString())) { txt = r["candidates"][0]["content"]["parts"][0]["text"]; if (txt) aiErr = 0; } http.end(); break; }
    aiErr = code; aiErrMsg = "";
    String eb = http.getString();
    JsonDocument ed; if (!deserializeJson(ed, eb)) { aiErrMsg = String((const char*)(ed["error"]["message"] | "")); clean(aiErrMsg); }
    Serial.printf("Gemini %s error %d: %s\n", GEMINI_MODELS[geminiPick], code, eb.c_str());
    http.end();
    if (code == 404 || code == 400 || code == 503 || code == 429 || code == 500) geminiPick = (geminiPick + 1) % NGEMINI; else break;   // try next model only for model problems
  }
  if (txt) { aiNote = String(txt); clean(aiNote); if (aiNote.length() > 100) aiNote = aiNote.substring(0, 100); lastAi = millis(); }
}

const char *ASK_SYSTEM = "You are Khan's pocket AI buddy shown on a tiny 128x64 screen. Answer in under 100 characters, plain ASCII only, no emojis, no markdown. For translations give only the translation, Tamil written in English letters.";
bool geminiAsk(const String &q, String &out) {
  if (!aiKeySet() || WiFi.status() != WL_CONNECTED) { aiErr = -1; return false; }
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(30000);
  for (int tries = 0; tries < NGEMINI; tries++) {
    String url = String("https://generativelanguage.googleapis.com/v1beta/models/") + GEMINI_MODELS[geminiPick] + ":generateContent";
    if (!http.begin(cl, url)) return false;
    http.addHeader("content-type", "application/json"); http.addHeader("x-goog-api-key", GEMINI_KEY);
    JsonDocument doc; String body;
    doc["system_instruction"]["parts"][0]["text"] = ASK_SYSTEM;
    doc["contents"][0]["parts"][0]["text"] = q;
    doc["generationConfig"]["maxOutputTokens"] = 300;
    if (!aiNoThink) { if (strstr(GEMINI_MODELS[geminiPick], "2.5")) doc["generationConfig"]["thinkingConfig"]["thinkingBudget"] = 0; else doc["generationConfig"]["thinkingConfig"]["thinkingLevel"] = "minimal"; }
    serializeJson(doc, body);
    int code = http.POST(body);
    if (code == 400 && !aiNoThink) aiNoThink = true;   // this model does not accept the thinking setting: next try without it
    if (code == 200) {
      JsonDocument r; bool ok = false;
      if (!deserializeJson(r, http.getString())) { const char *t = r["candidates"][0]["content"]["parts"][0]["text"]; if (t) { out = String(t); clean(out); if (out.length() > 105) out = out.substring(0, 105); ok = out.length() > 0; } }
      http.end(); if (ok) aiErr = 0; return ok;
    }
    aiErr = code; aiErrMsg = ""; { String eb = http.getString(); JsonDocument ed; if (!deserializeJson(ed, eb)) { aiErrMsg = String((const char*)(ed["error"]["message"] | "")); clean(aiErrMsg); } Serial.printf("Ask %s error %d: %s\n", GEMINI_MODELS[geminiPick], code, eb.c_str()); } http.end();
    if (code == 404 || code == 400 || code == 503 || code == 429 || code == 500) geminiPick = (geminiPick + 1) % NGEMINI; else break;
  }
  return false;
}

int nextPrayerIdx(int nowMin, int *diff) {
  const int order[5] = {0, 2, 3, 4, 5};
  for (int k = 0; k < 5; k++) { int i = order[k]; if (pmin[i] > nowMin) { *diff = pmin[i] - nowMin; return i; } }
  *diff = pmin[0] + 1440 - nowMin; return 0;   // tomorrow's Fajr (approx.)
}

void showUpdating(const char *step = "") {
  if (mode != ACTIVE) return;
  int k = 6;                                            // which step (for the progress bar and icon)
  if (!strcmp(step, "Wi-Fi")) k = 0; else if (!strcmp(step, "Time")) k = 1; else if (!strcmp(step, "Location")) k = 2;
  else if (!strcmp(step, "Weather")) k = 3; else if (!strcmp(step, "Prayer times")) k = 4; else if (!strncmp(step, "Rates", 5)) k = 5;
  u8g2.clearBuffer();
  switch (k) {
    case 0:  // Wi-Fi
      for (int r = 6; r <= 18; r += 6) u8g2.drawCircle(64, 36, r, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
      u8g2.drawDisc(64, 36, 2); break;
    case 1:  // clock
      u8g2.drawCircle(64, 26, 16); u8g2.drawLine(64, 26, 64, 15); u8g2.drawLine(64, 26, 72, 31); u8g2.drawDisc(64, 26, 2); break;
    case 2:  // location pin
      u8g2.drawDisc(64, 20, 10); u8g2.drawTriangle(55, 26, 73, 26, 64, 42); u8g2.setDrawColor(0); u8g2.drawDisc(64, 20, 4); u8g2.setDrawColor(1); break;
    case 3:  // sun
      u8g2.drawDisc(64, 26, 8);
      for (int i = 0; i < 8; i++) { float an = i * 0.7854f; u8g2.drawLine(64 + (int)(12 * cosf(an)), 26 + (int)(12 * sinf(an)), 64 + (int)(18 * cosf(an)), 26 + (int)(18 * sinf(an))); }
      break;
    case 4:  // crescent moon (prayer)
      u8g2.drawDisc(62, 26, 16); u8g2.setDrawColor(0); u8g2.drawDisc(71, 21, 14); u8g2.setDrawColor(1); u8g2.drawDisc(78, 14, 2); break;
    case 5:  // news paper
      u8g2.drawFrame(46, 8, 36, 34); u8g2.drawBox(50, 12, 28, 6); u8g2.drawHLine(50, 24, 28); u8g2.drawHLine(50, 29, 28); u8g2.drawHLine(50, 34, 20); break;
    default: u8g2.drawDisc(52, 26, 4); u8g2.drawDisc(64, 26, 4); u8g2.drawDisc(76, 26, 4); break;
  }
  u8g2.setFont(u8g2_font_6x10_tf); centered(step, 54);
  u8g2.drawFrame(14, 59, 100, 5); if (k < 6) u8g2.drawBox(14, 59, (k + 1) * 100 / 6, 5);   // progress bar
  u8g2.sendBuffer();
}

// ---- map outline: roads, rivers and rail around you (OpenStreetMap via Overpass), drawn as lines on the OLED ----
#define MAP_MAXP 700
static int16_t mapX[MAP_MAXP], mapY[MAP_MAXP]; static int mapN = 0; static float mapLat0 = 999, mapLon0 = 999; static uint32_t mapTry = 0; static int mapErr = 0, mapC1 = 0, mapC2 = 0;   // mapErr: 0 ok/none, HTTP code if not 200, -1 connect fail, -2 json error, -3 no roads found
// reads a number from the stream (stops at the first character that is not part of a number)
static float mapNum(WiFiClient *st) {
  char b[20]; int i = 0; uint32_t t0 = millis();
  while (millis() - t0 < 2000) {
    if (!st->available()) { delay(1); continue; }
    char c = st->read();
    if ((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E') { if (i < 18) b[i++] = c; }
    else if (i > 0) break;
  }
  b[i] = 0; return (float)atof(b);
}
// scans the Overpass JSON text for "lat": and "lon": pairs and turns them straight into screen points
static bool endsWith(const char *t, const char *p) { int lt = strlen(t), lp = strlen(p); return lp <= lt && !strcmp(t + lt - lp, p); }
static int mapScan(HTTPClient &http, float pxLon, float pxLat) {
  WiFiClient *st = http.getStreamPtr(); if (!st) return 0;
  int n = 0; bool pen = false, haveLa = false; float la = 0; char tail[12] = {0}; uint32_t t0 = millis(), last = millis();
  auto cut = [&]() { if (pen && n < MAP_MAXP) { mapX[n] = -32768; mapY[n] = 0; n++; } pen = false; };
  while ((http.connected() || st->available()) && millis() - t0 < 20000UL && millis() - last < 6000UL && n < MAP_MAXP - 1) {
    if (!st->available()) { delay(2); continue; }
    last = millis();
    char c = st->read();
    memmove(tail, tail + 1, 10); tail[10] = c; tail[11] = 0;
    if (c != ':') continue;
    if (endsWith(tail, "\"lat\":")) { la = mapNum(st); haveLa = true; }
    else if (endsWith(tail, "\"lon\":") && haveLa) {
      float lo = mapNum(st); haveLa = false;
      int x = 64 + (int)((lo - lon) * pxLon), y = 32 - (int)((la - lat) * pxLat);
      if (x < -20 || x > 148 || y < -20 || y > 84) cut(); else { mapX[n] = x; mapY[n] = y; n++; pen = true; }
    } else if (endsWith(tail, "geometry\":")) cut();
  }
  cut();
  return n;
}

void fetchMap() {
  if (true) return;                                      // map screen switched off (not used for now)
  if (WiFi.status() != WL_CONNECTED) return;
  bool need = mapN == 0 || fabsf(lat - mapLat0) > 0.01f || fabsf(lon - mapLon0) > 0.01f;
  static int fails = 0;
  uint32_t gap = fails >= 6 ? 1800000UL : 90000UL;                       // retry every 90 s, then every 30 min after 6 failures
  if (!need || (mapTry && millis() - mapTry < gap)) return;
  mapTry = millis();
  const float DLON = 0.045f;                                              // map is about 10 km wide
  float c = cosf(lat * 3.14159f / 180.0f), pxLon = 128.0f / (2 * DLON), pxLat = pxLon / c, dlat = 32.0f / pxLat;
  char bb[72]; snprintf(bb, sizeof bb, "(%.4f,%.4f,%.4f,%.4f)", lat - dlat, lon - DLON, lat + dlat, lon + DLON);
  String q = String("[out:json][timeout:15];(way[highway~\"^(trunk|primary|secondary|tertiary)$\"]") + bb + ";way[waterway=river]" + bb + ";way[railway=rail]" + bb + ";);out skel geom;";
  String enc = "data="; char h[4];
  for (size_t i = 0; i < q.length(); i++) { char ch = q[i]; if (isalnum((unsigned char)ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') enc += ch; else { snprintf(h, sizeof h, "%%%02X", (unsigned char)ch); enc += h; } }
  static const char *SERVERS[4] = {"https://overpass-api.de/api/interpreter", "https://overpass.private.coffee/api/interpreter", "https://overpass.kumi.systems/api/interpreter", "https://overpass.openstreetmap.fr/api/interpreter"};
  static int startSv = 0; mapC1 = mapC2 = 0;
  for (int k = 0; k < 2; k++) {                                           // 2 servers per try (rotating), so a busy one is skipped
    int sv = (startSv + k) % 4;
    WiFiClientSecure cl; cl.setInsecure();
    HTTPClient http; http.useHTTP10(true); http.setTimeout(9000); http.setUserAgent("KhanBuddy/1.0 (esp32 desk gadget)");
    if (!http.begin(cl, SERVERS[sv])) { mapErr = -1; continue; }
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    int code = http.POST(enc); mapErr = code; if (k == 0) mapC1 = code; else mapC2 = code;
    if (code != 200) { http.end(); continue; }
    int n = mapScan(http, pxLon, pxLat);                                   // reads the reply as it arrives and keeps only the line points (tiny memory)
    http.end();
    if (n > 0) { mapN = n; mapLat0 = lat; mapLon0 = lon; mapErr = 0; fails = 0; return; }
    mapErr = -3;                                                          // server answered but no roads here
    break;
  }
  startSv = (startSv + 2) % 4;
  fails++;
}

static bool slowPending = false;
void onlineUpdate(bool quick = false) {
  showUpdating("Wi-Fi");
  lastUpdate = millis(); retryMs = 5UL * 60000UL;           // retry soon if it fails
  if (!wifiConnect()) { WiFi.mode(WIFI_OFF); return; }
  showUpdating("Time");
  configTime(TZ_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com");
  { uint32_t s0 = millis(); while (!ntpSynced && millis() - s0 < 10000) delay(200); }
  tm ti; if (!getLocalTime(&ti, 3000)) return;
  if (ntpSynced) { timeOk = true; lastNtp = millis(); }   // only a real sync counts
  showUpdating("Location"); fetchLocation();
  showUpdating("Weather"); fetchWeather();
  showUpdating("Prayer times"); if (!fetchPrayer(ti) && !fetchPrayer(ti)) calcPrayer(ti);
  if (quick) slowPending = true; else { showUpdating("Rates + news"); fetchMarkets(); fetchNews(); fetchMap(); }
  String ni = "";
  if (prayerOk) { int d, i = nextPrayerIdx(ti.tm_hour * 60 + ti.tm_min, &d); char tb[12]; fmt12(pmin[i], tb, true); ni = String("Next prayer is ") + PNAME[i] + " at " + tb + "."; }
  (void)ni;                                      // no automatic AI call (saves API usage); AI only runs when you ask:
  retryMs = 30UL * 60000UL;                      // Wi-Fi stays connected for phone notifications
  if (lastNtfyTime == 0) lastNtfyTime = time(nullptr);
}

// ---- screens ----
void drawPrayerMain() {
  tm ti; bool haveT = getLocalTime(&ti, 5);
  char tb[12] = "--:--";
  if (haveT) fmt12(ti.tm_hour * 60 + ti.tm_min, tb, false);
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, "NEXT PRAYER"); u8g2.drawStr(128 - u8g2.getStrWidth(tb), 10, tb);
  if (!prayerOk || !haveT) {
    u8g2.setFont(u8g2_font_6x13B_tr); centered("Starting...", 36);
    u8g2.setFont(u8g2_font_6x10_tf); centered("getting prayer times", 52); return;
  }
  int diff, i = nextPrayerIdx(ti.tm_hour * 60 + ti.tm_min, &diff);
  bool jum = ti.tm_wday == 5 && i == 2;
  u8g2.setFont(u8g2_font_logisoso20_tr); centered(jum ? "Jumu'ah" : PNAME[i], 40);
  { const int ord[5] = {0, 2, 3, 4, 5}; int prevMin = pmin[5] - 1440; for (int k = 1; k < 5; k++) if (ord[k] == i) prevMin = pmin[ord[k - 1]];
    int total = pmin[i] - prevMin; if (total < 1) total = 1; int fill = (total - diff) * 120 / total; if (fill < 0) fill = 0; if (fill > 120) fill = 120;
    u8g2.drawFrame(4, 45, 120, 4); u8g2.drawBox(4, 45, fill, 4); }                 // time-passed bar
  char pt[12]; fmt12(pmin[i], pt, true);
  char cd[32]; if (diff >= 60) snprintf(cd, sizeof cd, "in %dh %dm", diff / 60, diff % 60); else snprintf(cd, sizeof cd, "in %dm", diff);
  char ln[40]; snprintf(ln, sizeof ln, "%s  %s", pt, cd);
  u8g2.setFont(u8g2_font_6x13B_tr); centered(ln, 61);
  if (prayerCalc) u8g2.drawPixel(127, 63);   // tiny dot = offline calculation
}

void drawPrayerAll() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("TODAY'S PRAYERS", 10);
  if (!prayerOk) { u8g2.setFont(u8g2_font_6x13B_tr); centered("Starting...", 40); return; }
  tm ti; int nxt = -1;
  if (getLocalTime(&ti, 5)) { int d; nxt = nextPrayerIdx(ti.tm_hour * 60 + ti.tm_min, &d); }
  u8g2.setFont(u8g2_font_5x8_tf);
  for (int i = 0; i < 6; i++) {
    int col = i / 3, row = i % 3;
    int x = col * 66 + 2, y = 28 + row * 15;
    char tb[12]; fmt12(pmin[i], tb, false);
    u8g2.drawStr(x, y, PSHORT[i]); u8g2.drawStr(x + 29, y, tb);
    if (i == nxt) u8g2.drawFrame(x - 2, y - 9, 64, 12);
  }
}

void drawClock() {
  tm ti; if (!getLocalTime(&ti, 5)) { u8g2.setFont(u8g2_font_6x13B_tr); centered("Setting time...", 36); return; }
  u8g2.setFont(u8g2_font_6x13B_tr);
  char g[32]; snprintf(g, sizeof g, "%s Khan", greeting(ti.tm_hour)); centered(g, 13);
  char tb[12]; fmt12(ti.tm_hour * 60 + ti.tm_min, tb, true);
  u8g2.setFont(u8g2_font_logisoso20_tr); centered(tb, 46);
  char db[32];
  if ((millis() / 4000) % 2 == 0) strftime(db, sizeof db, "%a, %d %b %Y", &ti);
  else { int hd, hm, hy; hijriOf(ti, &hd, &hm, &hy); if (hm < 1 || hm > 12) hm = 1; snprintf(db, sizeof db, "%d %s %d AH", hd, HMON[hm - 1], hy); }
  u8g2.setFont(u8g2_font_6x10_tf); centered(db, 61);
  if (!timeOk) { u8g2.setFont(u8g2_font_5x8_tf); u8g2.drawStr(0, 24, "offline"); }   // time is from memory, not synced yet
}

void drawWeather() {
  u8g2.setFont(u8g2_font_6x10_tf); centered(city.c_str(), 10);
  if (isnan(tempC)) { u8g2.setFont(u8g2_font_6x13B_tr); centered("No weather yet", 38);
    u8g2.setFont(u8g2_font_6x10_tf); centered("will update online", 58); return; }
  char t[12]; snprintf(t, sizeof t, "%.0f C", tempC);
  u8g2.setFont(u8g2_font_logisoso24_tr); centered(t, 38);
  u8g2.setFont(u8g2_font_6x10_tf); centered(wtext(wcode), 49);
  char hl[32]; if (!isnan(hiC) && !isnan(loC)) snprintf(hl, sizeof hl, "H%.0f L%.0f  Rain %d%%", hiC, loC, rainP < 0 ? 0 : rainP); else snprintf(hl, sizeof hl, " ");
  centered(hl, 62);
}

void drawMap() {
  if (mapN == 0) { u8g2.setFont(u8g2_font_6x10_tf); centered("MAP", 10); u8g2.setFont(u8g2_font_6x13B_tr); centered("loading...", 36);
    char eb[24]; snprintf(eb, sizeof eb, "code %d %d  %dK", mapC1, mapC2, (int)(ESP.getFreeHeap() / 1024)); u8g2.setFont(u8g2_font_5x8_tf); centered(eb, 56); return; }
  for (int i = 1; i < mapN; i++) if (mapX[i] != -32768 && mapX[i - 1] != -32768) u8g2.drawLine(mapX[i - 1], mapY[i - 1], mapX[i], mapY[i]);
  u8g2.setDrawColor(0); u8g2.drawDisc(64, 32, 5); u8g2.setDrawColor(1); u8g2.drawCircle(64, 32, 4); u8g2.drawDisc(64, 32, 2);   // you are here
  u8g2.setFont(u8g2_font_5x8_tf); int w = u8g2.getStrWidth(city.c_str()) + 3;
  u8g2.setDrawColor(0); u8g2.drawBox(0, 55, w, 9); u8g2.setDrawColor(1); u8g2.drawStr(1, 63, city.c_str());
}

void drawAir() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("AIR QUALITY (AQI)", 10);
  if (aqi < 0) { u8g2.setFont(u8g2_font_6x13B_tr); centered("No data yet", 40); return; }
  char b[16]; snprintf(b, sizeof b, "%d", aqi);
  u8g2.setFont(u8g2_font_logisoso24_tr); centered(b, 42);
  const char *lv = aqi <= 50 ? "Good" : aqi <= 100 ? "Moderate" : aqi <= 150 ? "Unhealthy for some" : aqi <= 200 ? "Unhealthy" : aqi <= 300 ? "Very unhealthy" : "Hazardous";
  u8g2.setFont(u8g2_font_6x10_tf); centered(lv, 54);
  if (aqi > 150) { u8g2.setFont(u8g2_font_5x8_tf); centered("Wear a mask outside", 63); }
  else if (aqi <= 50) { u8g2.setFont(u8g2_font_5x8_tf); centered("Fresh air. Go outside!", 63); }
}

void drawMarkets() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("MONEY", 10);
  char a[32], c[32];
  if (isnan(usdInr)) snprintf(a, sizeof a, "USD  --"); else snprintf(a, sizeof a, "1 USD = Rs %.2f", usdInr);
  if (isnan(btcInr)) snprintf(c, sizeof c, "BTC  --"); else snprintf(c, sizeof c, "BTC Rs %.0f L", btcInr / 100000.0);
  u8g2.setFont(u8g2_font_6x13B_tr); centered(a, 33); centered(c, 52);
  if (!ratesFresh && !isnan(usdInr)) { u8g2.setFont(u8g2_font_5x8_tf); centered("saved rates (offline)", 63); }
}

void drawStatus() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("STATUS", 10);
  char l[32];
  bool c = WiFi.status() == WL_CONNECTED;
  snprintf(l, sizeof l, "Wi-Fi: %s", c ? "connected" : "offline"); u8g2.drawStr(0, 24, l);
  if (c) {
#ifdef HAVE_BLE
    snprintf(l, sizeof l, "%d dBm  BLE on", WiFi.RSSI());
#else
    snprintf(l, sizeof l, "%d dBm  BLE off", WiFi.RSSI());
#endif
    u8g2.drawStr(0, 35, l); }
  uint32_t mins = lastOk ? (millis() - lastOk) / 60000UL : 0;
  if (lastOk) snprintf(l, sizeof l, "Updated %lu min ago", (unsigned long)mins); else snprintf(l, sizeof l, "Not updated yet");
  u8g2.drawStr(0, 46, l);
  snprintf(l, sizeof l, "Up %luh%lum heap %uk/%uk", (unsigned long)(millis() / 3600000UL), (unsigned long)((millis() / 60000UL) % 60), (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024)); u8g2.drawStr(0, 57, l);
}

void drawNews() {
  if (newsN == 0) { u8g2.setFont(u8g2_font_6x10_tf); centered("NEWS", 10);
    u8g2.setFont(u8g2_font_6x13B_tr); centered("No news yet", 40); return; }
  int idx = (millis() / 7000) % newsN;
  int bar = news[idx].indexOf('|'); String tg = bar > 0 ? news[idx].substring(0, bar) : String("NEWS"), hd = bar > 0 ? news[idx].substring(bar + 1) : news[idx];
  char h[12]; snprintf(h, sizeof h, "%d/%d", idx + 1, newsN);
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, tg.c_str()); u8g2.drawStr(128 - u8g2.getStrWidth(h), 10, h);
  drawWrapped(hd, 24, 5);
}

const char *QUOTES[] = {
  "Small steps every day beat big plans.", "Pray on time, the rest follows.", "Be patient. Allah is with the patient.",
  "Discipline is choosing what you want most.", "Start now. Perfect later.", "Hard work in silence, results make noise.",
  "Make dua, then do your best.", "One focused hour beats a distracted day.", "Be thankful, your day will feel lighter.",
  "Learn something new today.", "Your future self is watching. Make him proud.", "Fall seven times, stand up eight.",
  "Ease comes after hardship.", "Do less, but do it well.", "Good habits build a good life."
};
const int NQUOTES = 15;
void drawAI() {
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, "Khan's AI Buddy");
  if (aiErr && aiKeySet()) { char eb[12]; snprintf(eb, sizeof eb, "E%d", aiErr); u8g2.drawStr(128 - u8g2.getStrWidth(eb), 10, eb); }
  if (aiAnswer.length() && millis() < aiAnswerUntil) {          // answer to a question sent from the phone
    u8g2.setFont(u8g2_font_5x7_tf); String q = aiQuestion; if (q.length() > 24) q = q.substring(0, 24); u8g2.drawStr(0, 19, ("> " + q).c_str());
    u8g2.setFont(u8g2_font_6x10_tf); drawWrapped(aiAnswer, 30, 4); return;
  }
  if (aiNote.length()) { drawWrapped(aiNote, 26, 5); return; }
  tm ti; int h = getLocalTime(&ti, 5) ? ti.tm_hour + ti.tm_yday : 0;
  drawWrapped(QUOTES[(h * 3 + millis() / 60000UL) % NQUOTES], 26, 5);   // offline quote while Gemini is not working
}

// one ntfy JSON line -> notification (or a phone question). true = a new message was added
// ---------- phone commands: alarm / timer / remind / lock / water ----------
#ifndef LOCK_PATTERN
#define LOCK_PATTERN "SSL"          // S = short touch, L = long touch (hold ~1 s). Put your own in secrets.h (max 7)
#endif
struct Ev { int min; char txt[22]; char kind; bool daily, on; int fired; };
Ev evs[4]; uint32_t tmrAt = 0;
bool lockOn = false, isLocked = false, lockSave = false, remOn = true, remSave = false;
char cfmH[22] = "", cfmA[24] = "", cfmB[24] = ""; bool cfmPending = false;
uint32_t ringUntil = 0, ringBeep = 0, lockLast = 0, lockBadUntil = 0; char ringT[12] = "", ringM[24] = ""; char lockIn[8] = ""; int lockN = 0;
bool netDownG = false;
int waterKey = -1, eyeKey = -1, rainKey = -1, sumKey = -1;
void cfm(const char *h, const char *a, const char *b = "") { snprintf(cfmH, sizeof cfmH, "%s", h); snprintf(cfmA, sizeof cfmA, "%s", a); snprintf(cfmB, sizeof cfmB, "%s", b); cfmPending = true; }
bool parseHM(const char *s, int &mins, const char **rest) {          // "6:30", "06.30", "6:30pm", "18:05 text"
  while (*s == ' ') s++;
  char *e; long h = strtol(s, &e, 10); if (e == s || h < 0 || h > 23) return false;
  long m = 0;
  if (*e == ':' || *e == '.') { char *e2; m = strtol(e + 1, &e2, 10); if (e2 == e + 1) return false; e = e2; }
  while (*e == ' ') e++;
  if ((e[0] == 'p' || e[0] == 'P') && (e[1] == 'm' || e[1] == 'M')) { if (h < 12) h += 12; e += 2; }
  else if ((e[0] == 'a' || e[0] == 'A') && (e[1] == 'm' || e[1] == 'M')) { if (h == 12) h = 0; e += 2; }
  if (m > 59) return false;
  mins = (int)(h * 60 + m); *rest = e; return true;
}
bool cmdPhone(const String &ms, const String &lm) {
  if (lm.startsWith("timer:")) {
    String a = ms.substring(6); a.trim(); String al = a; al.toLowerCase();
    if (al == "off" || al == "cancel") { tmrAt = 0; cfm("TIMER", "cancelled"); return true; }
    int n = a.toInt();
    if (n < 1 || n > 600) { cfm("TIMER", "use  timer: 10", "(minutes)"); return true; }
    tmrAt = millis() + (uint32_t)n * 60000UL; char b[24]; snprintf(b, sizeof b, "%d min", n); cfm("TIMER SET", b); return true; }
  bool isA = lm.startsWith("alarm:"), isR = lm.startsWith("remind:");
  if (isA || isR) {
    String a = ms.substring(isA ? 6 : 7); a.trim(); String al = a; al.toLowerCase();
    if (al == "off" || al == "cancel" || al == "clear") { for (int i = 0; i < 4; i++) evs[i].on = false; tmrAt = 0; cfm("ALL CLEARED", "alarms + timer"); return true; }
    int mn; const char *rest;
    if (!parseHM(a.c_str(), mn, &rest)) { cfm(isA ? "ALARM" : "REMIND", isA ? "alarm: 6:30" : "remind: 15:30 text"); return true; }
    String tx = rest; tx.trim(); String tl = tx; tl.toLowerCase(); bool daily = false;
    if (tl.startsWith("daily")) { daily = true; tx = tx.substring(5); tx.trim(); }
    int slot = -1; for (int i = 0; i < 4; i++) if (!evs[i].on) { slot = i; break; }
    if (slot < 0) slot = 0;
    Ev &e = evs[slot]; e.min = mn; e.kind = isA ? 'A' : 'R'; e.daily = daily; e.on = true; e.fired = -1;
    snprintf(e.txt, sizeof e.txt, "%.21s", tx.length() ? tx.c_str() : (isA ? "Wake up" : "Reminder"));
    char b[12]; fmt12(mn, b, true);
    cfm(isA ? "ALARM SET" : "REMINDER SET", b, daily ? "every day" : e.txt); return true; }
  if (lm.startsWith("lock:")) { String a = lm.substring(5); a.trim();
    if (a == "on") { lockOn = true; isLocked = true; lockSave = true; cfm("LOCK ON", "touch pattern"); }
    else if (a == "off") { lockOn = false; isLocked = false; lockSave = true; cfm("LOCK OFF", ""); }
    else cfm("LOCK", "lock: on / off");
    return true; }
  if (lm.startsWith("water:")) { String a = lm.substring(6); a.trim();
    if (a == "on" || a == "off") { remOn = (a == "on"); remSave = true; cfm("WATER + EYE", remOn ? "reminders ON" : "reminders OFF"); }
    else cfm("WATER", "water: on / off");
    return true; }
  return false;
}

bool ntfyLine(const String &line) {
  JsonDocument d; if (deserializeJson(d, line)) return false;
  if (String((const char*)d["event"]) != "message") return false;
  long tm_ = d["time"] | 0; if (tm_ > lastNtfyTime) lastNtfyTime = tm_;
  String ti_ = String((const char*)(d["title"] | "Phone")), ms = String((const char*)(d["message"] | ""));
  clean(ti_); clean(ms); if (ms.length() == 0) ms = "(no text)";
  { String lm = ms; lm.toLowerCase();
    if (lm.startsWith("loc:")) { float la, lo; char nm[24] = "";                       // phone command  loc: 13.08,80.27,Chennai
      bool ok = sscanf(ms.c_str() + 4, " %f , %f , %23[^\n]", &la, &lo, nm) >= 2;
      if (!ok) { float v[2]; int k = 0; const char *p = ms.c_str() + 4;                  // any text with two numbers (e.g. a maps link): take the first two
        while (*p && k < 2) { if ((*p >= '0' && *p <= '9') || (*p == '-' && p[1] >= '0' && p[1] <= '9')) { char *e; v[k++] = strtof(p, &e); p = e; } else p++; }
        if (k == 2) { la = v[0]; lo = v[1]; ok = true; } }
      if (ok && la > -90 && la < 90 && lo > -180 && lo < 180) {
        lat = la; lon = lo; city = nm[0] ? String(nm) : String("Phone loc"); locDirty = true; prayerOk = false; lastUpdate = 0; }
      return false; }
    if (cmdPhone(ms, lm)) return false;
    if (lm.startsWith("ask:") || lm.startsWith("ask ")) { pendingAsk = ms.substring(4); pendingAsk.trim(); aiQuestion = pendingAsk; if (pendingAsk.length() > 0) return false; }
    else if (lm.startsWith("tr:")) { String w = ms.substring(3); w.trim(); aiQuestion = String("tr: ") + w; pendingAsk = String("Translate between Tamil and English: ") + w; return false; } }
  for (int i = 4; i > 0; i--) notifs[i] = notifs[i - 1];
  notifs[0].t = ti_; notifs[0].m = ms; if (nN < 5) nN++; pollN++;
  return true;
}

void pollNotif() {                                 // slow backup (used only while the live stream is down)
  if (String(NTFY_TOPIC).length() < 6) { pollCode = -1; return; }
  if (WiFi.status() != WL_CONNECTED) { pollCode = -2; return; }
  if (lastNtfyTime == 0) { pollCode = -3; return; }
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient http; http.setTimeout(6000);
  char url[160]; snprintf(url, sizeof url, "https://ntfy.sh/%s/json?poll=1&since=%ld", NTFY_TOPIC, lastNtfyTime + 1);
  if (!http.begin(cl, url)) return;
  pollCode = http.GET();
  if (pollCode == 200) {
    String body = http.getString(); int st = 0; bool got = false;
    while (st < (int)body.length()) {
      int nl = body.indexOf('\n', st); if (nl < 0) nl = body.length();
      String line = body.substring(st, nl); st = nl + 1;
      if (line.length() < 5) continue;
      if (ntfyLine(line)) got = true;
    }
    if (got) notifUntil = millis() + 10000UL;
  }
  http.end();
}

// LIVE connection to ntfy: the server pushes each message the moment it arrives (about 1 s instead of up to 20 s)
static WiFiClientSecure ntfyCl; static bool ntfyUp = false; static uint32_t ntfyTry = 0, ntfyRx = 0; static String ntfyBuf;
void ntfyStream() {
  if (String(NTFY_TOPIC).length() < 6 || WiFi.status() != WL_CONNECTED || lastNtfyTime == 0) { if (ntfyUp) { ntfyCl.stop(); ntfyUp = false; } return; }
  if (!ntfyUp) {
    if (millis() - ntfyTry < 15000UL) return;
    ntfyTry = millis(); ntfyCl.setInsecure();
    if (!ntfyCl.connect("ntfy.sh", 443, 5000)) return;
    ntfyCl.printf("GET /%s/json?since=%ld HTTP/1.1\r\nHost: ntfy.sh\r\nUser-Agent: khan-buddy\r\nAccept: */*\r\nConnection: keep-alive\r\n\r\n", NTFY_TOPIC, lastNtfyTime + 1);
    ntfyUp = true; ntfyBuf = ""; ntfyRx = millis(); return;
  }
  if (!ntfyCl.connected() || millis() - ntfyRx > 130000UL) { ntfyCl.stop(); ntfyUp = false; return; }   // server sends a keep-alive about every 45 s
  bool got = false; int guard = 0;
  while (ntfyCl.available() && guard++ < 1500) {
    char c = ntfyCl.read(); ntfyRx = millis();
    if (c == '\n') { ntfyBuf.trim(); if (ntfyBuf.length() > 4 && ntfyBuf[0] == '{' && ntfyLine(ntfyBuf)) got = true; ntfyBuf = ""; }   // header and chunk-size lines are skipped (they do not start with '{')
    else if (ntfyBuf.length() < 700) ntfyBuf += c;
    else ntfyBuf = "";
  }
  if (got) notifUntil = millis() + 10000UL;
}

void drawPopup() {
  if (isLocked) { u8g2.setFont(u8g2_font_6x13B_tr); centered("New message", 28); u8g2.setFont(u8g2_font_6x10_tf); centered("unlock to read", 46); return; }
  u8g2.setFont(u8g2_font_6x13B_tr);
  String t = notifs[0].t; if (t.length() > 21) t = t.substring(0, 21);
  u8g2.drawStr(0, 12, t.c_str());
  u8g2.drawHLine(0, 16, 128);
  drawWrapped(notifs[0].m, 29, 4);
}

void drawNotifs() {
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, "PHONE NOTIFICATIONS");
  if (isLocked) { u8g2.setFont(u8g2_font_6x13B_tr); centered("Locked", 40); return; }
  if (String(NTFY_TOPIC).length() < 6) { drawWrapped("Set NTFY_TOPIC in secrets.h", 30, 3); return; }
  char dbg[32]; snprintf(dbg, sizeof dbg, "poll %d  got %d", pollCode, pollN);
  u8g2.setFont(u8g2_font_5x8_tf); u8g2.drawStr(0, 63, dbg);
  if (nN == 0) { u8g2.setFont(u8g2_font_6x13B_tr); centered("No new messages", 40); return; }
  u8g2.setFont(u8g2_font_5x8_tf);
  for (int i = 0; i < nN && i < 4; i++) {
    String l = notifs[i].t + ": " + notifs[i].m; if (l.length() > 25) l = l.substring(0, 25);
    u8g2.drawStr(0, 24 + i * 13, l.c_str());
  }
}

void pickWall() { int n; do { n = esp_random() % NNAMES; } while (n == wallIdx && NNAMES > 1); wallIdx = n; wallChange = millis(); }

void drawWall() {
  const NameM &nm = NAMES[wallIdx];
  u8g2.setFont(u8g2_font_ncenB10_tr);
  if (u8g2.getStrWidth(nm.n) > 124) u8g2.setFont(u8g2_font_6x13B_tr);
  centered(nm.n, 28);
  String m = nm.m; u8g2.setFont(u8g2_font_6x10_tf);
  if (m.length() <= 21) centered(m.c_str(), 46);
  else { int sp = m.lastIndexOf(' ', 21); String a = m.substring(0, sp), b = m.substring(sp + 1); centered(a.c_str(), 42); centered(b.c_str(), 54); }
}

// ---- date helpers ----
long jdnOf(int y, int m, int d) { long a = (14 - m) / 12, yy = y + 4800 - a, mm = m + 12 * a - 3; return d + (153 * mm + 2) / 5 + 365 * yy + yy / 4 - yy / 100 + yy / 400 - 32045; }
int dowOf(int y, int m, int d) { static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4}; if (m < 3) y--; return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; }   // 0 = Sunday
int lastSunday(int y, int m) { for (int d = 31; d > 0; d--) if (dowOf(y, m, d) == 0) return d; return 31; }          // m = 3 or 10
int nthSunday(int y, int m, int n) { int c = 0; for (int d = 1; d <= 31; d++) if (dowOf(y, m, d) == 0 && ++c == n) return d; return 1; }
bool dstEU(const tm &u) { int y = u.tm_year + 1900, k = (u.tm_mon + 1) * 10000 + u.tm_mday * 100 + u.tm_hour; return k >= 30000 + lastSunday(y, 3) * 100 + 1 && k < 100000 + lastSunday(y, 10) * 100 + 1; }
bool dstUS(const tm &u) { int y = u.tm_year + 1900, k = (u.tm_mon + 1) * 10000 + u.tm_mday * 100 + u.tm_hour; return k >= 30000 + nthSunday(y, 3, 2) * 100 + 7 && k < 110000 + nthSunday(y, 11, 1) * 100 + 6; }
double moonAge(time_t t) { double jd = t / 86400.0 + 2440587.5, a = fmod(jd - 2451550.1, 29.530588853); return a < 0 ? a + 29.530588853 : a; }

struct Countdown { int y, m, d; const char *name; };
// EDIT THESE: your own dates (year, month, day, name <= 12 letters). "~" = approximate moon-dependent date
const Countdown CD[] = { {2027, 1, 1, "New Year"}, {2027, 2, 8, "~Ramadan"}, {2027, 3, 10, "~Eid"} };
const int NCD = sizeof(CD) / sizeof(CD[0]);

// ---- tasbeeh / pomodoro / stopwatch state ----
int tasCount = 0;
int pomMode = 0; bool pomRun = false; uint32_t pomRemain = 25UL * 60000UL, pomLast = 0;
int swState = 0; uint32_t swStart = 0, swAccum = 0;

void drawWorld() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("WORLD CLOCK", 10);
  time_t now = time(nullptr); tm u; gmtime_r(&now, &u);
  struct City { const char *n; int off; int dst; } c[4] = {{"Dubai", 240, 0}, {"London", 0, 1}, {"New York", -300, 2}, {"Singapore", 480, 0}};
  for (int i = 0; i < 4; i++) {
    int off = c[i].off + (c[i].dst == 1 && dstEU(u) ? 60 : 0) + (c[i].dst == 2 && dstUS(u) ? 60 : 0);
    int mins = (u.tm_hour * 60 + u.tm_min + off + 2880) % 1440;
    char tb[12]; fmt12(mins, tb, true);
    u8g2.drawStr(0, 24 + i * 13, c[i].n); u8g2.drawStr(128 - u8g2.getStrWidth(tb), 24 + i * 13, tb);
  }
}

void drawMoon() {
  double age = moonAge(time(nullptr)), p = age / 29.530588853;
  int cx = 30, cy = 30, r = 20;
  u8g2.drawCircle(cx, cy, r);
  double k = cos(2 * PI * p);
  for (int dy = -r; dy <= r; dy++) {
    int w = (int)sqrt((double)(r * r - dy * dy)), x0, x1;
    if (p < 0.5) { x0 = (int)(k * w); x1 = w; } else { x0 = -w; x1 = (int)(-k * w); }
    if (x1 >= x0) u8g2.drawHLine(cx + x0, cy + dy, x1 - x0 + 1);
  }
  const char *nm = p < 0.03 || p > 0.97 ? "New moon" : p < 0.22 ? "Waxing crescent" : p < 0.28 ? "First quarter" : p < 0.47 ? "Waxing gibbous" : p < 0.53 ? "Full moon" : p < 0.72 ? "Waning gibbous" : p < 0.78 ? "Last quarter" : "Waning crescent";
  u8g2.setFont(u8g2_font_5x8_tf);
  u8g2.drawStr(60, 20, nm);
  char b[24]; snprintf(b, sizeof b, "%.0f%% lit", (1 - cos(2 * PI * p)) * 50.0); u8g2.drawStr(60, 32, b);
  snprintf(b, sizeof b, "Day %d of 29", (int)age + 1); u8g2.drawStr(60, 44, b);
  if (prayerOk) { char a[12], c2[12], ln[40]; fmt12(pmin[1], a, false); fmt12(pmin[4], c2, false); snprintf(ln, sizeof ln, "Rise %s  Set %s", a, c2); u8g2.drawStr(0, 63, ln); }
}

void drawCountdown() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("COUNTDOWN", 10);
  tm ti; if (!getLocalTime(&ti, 5)) return;
  long today = jdnOf(ti.tm_year + 1900, ti.tm_mon + 1, ti.tm_mday); int row = 0;
  for (int i = 0; i < NCD && row < 3; i++) {
    long dd = jdnOf(CD[i].y, CD[i].m, CD[i].d) - today; if (dd < 0) continue;
    char b[16]; if (dd == 0) snprintf(b, sizeof b, "TODAY"); else snprintf(b, sizeof b, "%ld days", dd);
    u8g2.setFont(u8g2_font_6x13B_tr); u8g2.drawStr(0, 28 + row * 16, CD[i].name); u8g2.drawStr(128 - u8g2.getStrWidth(b), 28 + row * 16, b); row++;
  }
  if (row == 0) { u8g2.setFont(u8g2_font_6x10_tf); centered("Edit CD[] in code", 40); }
}

void drawTasbeeh() {
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, "TASBEEH"); char r[24]; snprintf(r, sizeof r, "Round %d/3", tasCount / 33 + 1 > 3 ? 3 : tasCount / 33 + 1); u8g2.drawStr(128 - u8g2.getStrWidth(r), 10, r);
  char b[8]; snprintf(b, sizeof b, "%d", tasCount); u8g2.setFont(u8g2_font_logisoso24_tr); centered(b, 44);
  u8g2.drawFrame(4, 52, 120, 8); u8g2.drawBox(4, 52, (tasCount % 33) * 120 / 33, 8);
  u8g2.setFont(u8g2_font_5x8_tf); u8g2.drawStr(0, 63, "touch=+1  hold=next"); 
}

void drawPomo() {
  u8g2.setFont(u8g2_font_6x10_tf); centered(pomMode == 0 ? "FOCUS 25 MIN" : "BREAK 5 MIN", 10);
  uint32_t s = pomRemain / 1000; char b[16]; snprintf(b, sizeof b, "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
  u8g2.setFont(u8g2_font_logisoso24_tr); centered(b, 42);
  u8g2.setFont(u8g2_font_5x8_tf); centered(pomRun ? "running - touch=pause" : "paused - touch=start", 55); centered("hold = next app", 63);
}

void drawStopwatch() {
  uint32_t ms = swAccum + (swState == 1 ? millis() - swStart : 0); uint32_t t = ms / 1000;
  u8g2.setFont(u8g2_font_6x10_tf); centered("STOPWATCH", 10);
  char b[16]; snprintf(b, sizeof b, "%02lu:%02lu.%lu", (unsigned long)(t / 60), (unsigned long)(t % 60), (unsigned long)((ms / 100) % 10));
  u8g2.setFont(u8g2_font_logisoso20_tr); centered(b, 42);
  u8g2.setFont(u8g2_font_5x8_tf); centered(swState == 1 ? "touch = stop" : swState == 2 ? "touch = reset" : "touch = start", 55); centered("hold = home", 63);
}

void drawMosque() {
  u8g2.setDrawColor(1);
  u8g2.drawBox(1, 58, 54, 2);                                   // ground
  u8g2.drawBox(14, 42, 28, 16);                                 // hall
  u8g2.drawDisc(28, 42, 12, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);   // dome
  u8g2.drawBox(27, 24, 2, 6);                                   // finial
  u8g2.drawDisc(28, 20, 4);                                     // crescent
  u8g2.setDrawColor(0); u8g2.drawDisc(30, 19, 3); u8g2.setDrawColor(1);
  u8g2.drawBox(3, 32, 6, 26); u8g2.drawTriangle(2, 32, 10, 32, 6, 22);   // left minaret
  u8g2.drawBox(47, 32, 6, 26); u8g2.drawTriangle(46, 32, 54, 32, 50, 22); // right minaret
  u8g2.setDrawColor(0);
  u8g2.drawBox(25, 49, 6, 9); u8g2.drawDisc(28, 49, 3, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);  // door
  u8g2.drawBox(17, 46, 3, 4); u8g2.drawBox(36, 46, 3, 4);       // windows
  u8g2.drawBox(5, 38, 2, 4); u8g2.drawBox(49, 38, 2, 4);        // minaret windows
  u8g2.setDrawColor(1);
}

void drawAdhan() {
  drawMosque();
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(62, 12, "PRAYER TIME");
  u8g2.drawHLine(62, 16, 64);
  tm tj; bool jum = getLocalTime(&tj, 5) && tj.tm_wday == 5 && alertIdx == 2;
  u8g2.setFont(u8g2_font_6x13B_tr); u8g2.drawStr(62, 34, jum ? "Jumu'ah" : PNAME[alertIdx]);
  if (jum) { u8g2.setFont(u8g2_font_5x8_tf); u8g2.drawStr(62, 62, "Jumu'ah Mubarak"); }
  char tb[12]; fmt12(pmin[alertIdx], tb, true);
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(62, 50, tb);
}

struct Habit { int h, m; const char *t1, *t2; };
const Habit HABITS[] = {
  {9,0,"Drink","water"},{11,0,"Drink","water"},{13,30,"Drink","water"},{15,0,"Drink","water"},{16,30,"Stretch","5 minutes"},
  {17,0,"Drink","water"},{19,0,"Look away","20 sec (eyes)"},{23,0,"Time to","sleep"}
};
const int NHAB = sizeof(HABITS) / sizeof(HABITS[0]);
int habIdx = -1, habKey = -1; uint32_t habUntil = 0;

void drawHabit() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("HEALTHY HABIT", 12);
  u8g2.setFont(u8g2_font_logisoso20_tr); centered(HABITS[habIdx].t1, 42);
  u8g2.setFont(u8g2_font_6x13B_tr); centered(HABITS[habIdx].t2, 60);
}

void drawRemind() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("REMINDER", 12);
  u8g2.setFont(u8g2_font_logisoso20_tr); centered(PNAME[remindIdx], 42);
  u8g2.setFont(u8g2_font_6x13B_tr); centered("in 10 minutes", 61);
}

// screen blinks twice when a prayer time starts
void blinkTwice() {
  for (int k = 0; k < 2; k++) {
    u8g2.clearBuffer(); u8g2.drawBox(0, 0, 128, 64); u8g2.sendBuffer(); delay(250);
    u8g2.clearBuffer(); u8g2.sendBuffer(); delay(250);
  }
}

void wake() {
  if (mode == OFFM) u8g2.setPowerSave(0);
  u8g2.setContrast(255);
  mode = ACTIVE; lastInteract = millis();
}

// ===================== Buddy extras: face, games, prayer log, prayer extras =====================
Preferences prefs;
uint8_t pMask = 0; int pDay = -1, pStreak = 0, pBest = 0, rBest = 0;     // prayer log (saved in flash)
const char TRK[5] = {'F', 'D', 'A', 'M', 'I'};
const int TRK_IDX[5] = {0, 2, 3, 4, 5};                                   // Fajr Dhuhr Asr Maghrib Isha -> pmin[] index

void loadPrefs() { prefs.begin("buddy", false); pMask = prefs.getUChar("mask", 0); pDay = prefs.getInt("pday", -1); pStreak = prefs.getInt("streak", 0); pBest = prefs.getInt("best", 0); rBest = prefs.getInt("rbest", 0); }
void loadLoc() {
  float la = prefs.getFloat("lat", NAN), lo = prefs.getFloat("lon", NAN);
  if (!isnan(la) && !isnan(lo)) { lat = la; lon = lo; String c = prefs.getString("city", ""); if (c.length()) city = c; }
  usdInr = prefs.getFloat("usd", NAN); btcInr = prefs.getFloat("btc", NAN);   // last known rates (shown as "saved" while offline)
}
void saveTimeNow() { time_t n = time(nullptr); if (n > 1700000000) prefs.putULong("lt", (uint32_t)n); }   // remember the clock in flash
void restoreSavedTime() { uint32_t sv = prefs.getULong("lt", 0); if (sv > (uint32_t)time(nullptr)) { timeval tv = { (time_t)sv, 0 }; settimeofday(&tv, nullptr); } }   // after power-off: continue from the last saved time
void trackSave() { prefs.putUChar("mask", pMask); prefs.putInt("pday", pDay); prefs.putInt("streak", pStreak); prefs.putInt("best", pBest); }
void trackSync(const tm &ti) {                                            // new day -> update streak, clear ticks
  if (pDay == ti.tm_yday) return;
  if (pDay >= 0) {
    bool consecutive = (ti.tm_yday == pDay + 1) || (ti.tm_yday == 0 && pDay >= 364);
    if (pMask == 31) pStreak = consecutive ? pStreak + 1 : 1; else pStreak = 0;
    if (pStreak > pBest) pBest = pStreak;
  }
  pDay = ti.tm_yday; pMask = 0; trackSave();
}
int dueUnmarked(int nowMin) { for (int k = 0; k < 5; k++) if (nowMin >= pmin[TRK_IDX[k]] && !(pMask & (1 << k))) return k; return -1; }
void logTouch() {
  tm ti; if (!getLocalTime(&ti, 5) || !prayerOk) return;
  int k = dueUnmarked(ti.tm_hour * 60 + ti.tm_min);
  if (k >= 0) { pMask |= (1 << k); trackSave(); beep(1, 80, 0); }
}
void drawCheck(int cx, int cy) { for (int d = 0; d < 2; d++) { u8g2.drawLine(cx - 6, cy + d, cx - 2, cy + 4 + d); u8g2.drawLine(cx - 2, cy + 4 + d, cx + 7, cy - 6 + d); } }
void drawLog() {
  tm ti; bool ok = getLocalTime(&ti, 5) && prayerOk; int nowMin = ok ? ti.tm_hour * 60 + ti.tm_min : 0;
  int done = 0; for (int k = 0; k < 5; k++) if (pMask & (1 << k)) done++;
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, "PRAYER LOG");
  char b[16]; snprintf(b, sizeof b, "%d/5 today", done); u8g2.drawStr(128 - u8g2.getStrWidth(b), 10, b);
  int due = ok ? dueUnmarked(nowMin) : -1;
  for (int k = 0; k < 5; k++) {
    int x = 2 + k * 25;
    if (pMask & (1 << k)) { u8g2.drawRBox(x, 16, 22, 24, 3); u8g2.setDrawColor(0); drawCheck(x + 11, 27); u8g2.setDrawColor(1); }
    else u8g2.drawRFrame(x, 16, 22, 24, 3);
    char c[2] = {TRK[k], 0}; u8g2.drawStr(x + 8, 52, c);
    if (k == due) u8g2.drawHLine(x, 54, 22);
  }
  u8g2.setFont(u8g2_font_5x8_tf);
  u8g2.drawStr(0, 63, due >= 0 ? "touch=tick" : "all done");
  snprintf(b, sizeof b, "Streak %d", pStreak + (pMask == 31 ? 1 : 0)); u8g2.drawStr(128 - u8g2.getStrWidth(b), 63, b);
}

// ---------- animated face ----------
enum Mood { M_HAPPY, M_SLEEPY, M_SAD, M_HOT, M_CALM, M_LOVE, M_ANGRY, M_WINK };
uint32_t petUntil = 0; int petCount = 0;
void petFace() { petUntil = millis() + 3000UL; petCount++; }
void drawHeart(int cx, int cy, int s) { u8g2.drawDisc(cx - s, cy, s); u8g2.drawDisc(cx + s, cy, s); u8g2.drawTriangle(cx - 2 * s + 1, cy + 2, cx + 2 * s - 1, cy + 2, cx, cy + 2 * s + 2); }
void drawFace() {
  tm ti; bool haveT = getLocalTime(&ti, 5); uint32_t now = millis();
  static uint32_t nextBlink = 0, blinkUntil = 0, nextLook = 0; static int lx = 0, ly = 0;
  if (now > nextBlink) { blinkUntil = now + 150; nextBlink = now + 2200 + (esp_random() % 3500); }
  if (now > nextLook) { lx = (int)(esp_random() % 3) - 1; ly = (int)(esp_random() % 3) - 1; nextLook = now + 1200 + (esp_random() % 2500); }
  bool blink = now < blinkUntil;
  int diff = 999; if (haveT && prayerOk) nextPrayerIdx(ti.tm_hour * 60 + ti.tm_min, &diff);
  Mood mood = M_HAPPY; char cap[24] = "";
  if (now < petUntil) { mood = M_LOVE; snprintf(cap, sizeof cap, "petted %d times", petCount); }
  else if (haveT && (ti.tm_hour >= 22 || ti.tm_hour < 6)) { mood = M_SLEEPY; }
  else if (netDownG) { mood = M_ANGRY; snprintf(cap, sizeof cap, "no internet!"); }
  else if (diff <= 10) { mood = M_CALM; snprintf(cap, sizeof cap, "prayer soon"); }
  else if (rainP >= 60 || (wcode >= 51 && wcode <= 67) || (wcode >= 80 && wcode <= 82) || wcode >= 95) { mood = M_SAD; snprintf(cap, sizeof cap, "rain..."); }
  else if (!isnan(tempC) && tempC >= 36) { mood = M_HOT; snprintf(cap, sizeof cap, "so hot!"); }
  else if (haveT && ti.tm_wday == 5) { snprintf(cap, sizeof cap, "Jumu'ah Mubarak"); }
  static uint32_t nextWink = 0, winkUntil = 0;
  if (now > nextWink) { winkUntil = now + 700; nextWink = now + 20000 + (esp_random() % 25000); }
  if (mood == M_HAPPY && now < winkUntil) mood = M_WINK;
  const int ex[2] = {38, 90}; const int ey = 14, ew = 24, eh = 26;
  int lid = 0;
  if (mood == M_SLEEPY) lid = 12 + (int)(3 * sin(now / 700.0)); else if (mood == M_CALM) lid = 8; else if (mood == M_HOT) lid = 6; else if (mood == M_ANGRY) lid = 5;
  if (blink && mood != M_LOVE) lid = eh - 3;
  for (int e = 0; e < 2; e++) {
    int x = ex[e] - ew / 2;
    if (mood == M_LOVE) { drawHeart(ex[e], ey + 8, 6); continue; }
    if (mood == M_WINK && e == 1) { u8g2.drawHLine(x, ey + eh / 2, ew); u8g2.drawHLine(x, ey + eh / 2 + 1, ew); u8g2.drawHLine(x, ey + eh / 2 + 2, ew); continue; }   // winking eye
    u8g2.drawRBox(x, ey, ew, eh, 7);
    u8g2.setDrawColor(0);
    u8g2.drawDisc(ex[e] + lx * 5, ey + eh / 2 + ly * 4, 5);
    if (lid > 0) u8g2.drawBox(x - 1, ey - 1, ew + 2, lid + 1);
    u8g2.setDrawColor(1);
    if (mood == M_ANGRY) {                                                 // angry eyebrows
      if (e == 0) { u8g2.drawLine(x, ey - 9, x + ew, ey - 3); u8g2.drawLine(x, ey - 8, x + ew, ey - 2); }
      else        { u8g2.drawLine(x, ey - 3, x + ew, ey - 9); u8g2.drawLine(x, ey - 2, x + ew, ey - 8); }
    }
    if (mood == M_SAD) {                                                   // sad eyebrows
      if (e == 0) { u8g2.drawLine(x, ey - 3, x + ew, ey - 9); u8g2.drawLine(x, ey - 2, x + ew, ey - 8); }
      else        { u8g2.drawLine(x, ey - 9, x + ew, ey - 3); u8g2.drawLine(x, ey - 8, x + ew, ey - 2); }
    }
  }
  int mx = 64;
  switch (mood) {
    case M_LOVE:   u8g2.drawDisc(mx, 42, 10, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT); break;
    case M_SAD:    u8g2.drawCircle(mx, 55, 10, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT); u8g2.drawCircle(mx, 55, 9, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
                   u8g2.drawDisc(ex[1] + 8, ey + eh + 3 + (now / 150) % 9, 2); break;                          // falling tear
    case M_HOT:    u8g2.drawHLine(mx - 10, 50, 20); u8g2.drawHLine(mx - 10, 51, 20);
                   u8g2.drawDisc(112, 16 + (now / 300) % 3, 2); u8g2.drawTriangle(110, 15, 114, 15, 112, 9); break;   // sweat drop
    case M_SLEEPY: u8g2.drawHLine(mx - 6, 50, 12); u8g2.setFont(u8g2_font_5x8_tf); u8g2.drawStr(108, 9, (now / 600) % 2 ? "z" : "Z"); u8g2.drawStr(116, 6 + (now / 600) % 2 * 3, "z"); break;
    case M_ANGRY:  u8g2.drawCircle(mx, 56, 9, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT); u8g2.drawCircle(mx, 56, 8, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT); break;
    case M_CALM:   u8g2.drawCircle(mx, 44, 7, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT); break;
    default:       u8g2.drawCircle(mx, 42, 12, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT); u8g2.drawCircle(mx, 42, 11, U8G2_DRAW_LOWER_LEFT | U8G2_DRAW_LOWER_RIGHT); break;
  }
  if (cap[0]) { u8g2.setFont(u8g2_font_5x8_tf); centered(cap, 63); }
}

// ---------- games ----------
int rState = 0, rLast = 0; uint32_t rGoAt = 0, rT0 = 0;                    // reflex: 0 idle, 1 wait, 2 go, 3 result, 4 too soon
void reflexTouch() {
  if (rState == 1) { rState = 4; }
  else if (rState == 2) { rLast = (int)(millis() - rT0); if (rBest == 0 || rLast < rBest) { rBest = rLast; prefs.putInt("rbest", rBest); } rState = 3; }
  else { rState = 1; rGoAt = millis() + 1500 + (esp_random() % 3500); }
}
void drawReflex() {
  if (rState == 1 && millis() >= rGoAt) { rState = 2; rT0 = millis(); }
  if (rState == 2 && millis() - rT0 > 3000) rState = 0;
  char b[24];
  if (rState == 2) { u8g2.drawBox(0, 0, 128, 64); u8g2.setDrawColor(0); u8g2.setFont(u8g2_font_logisoso24_tr); centered("TOUCH!", 44); u8g2.setDrawColor(1); return; }
  u8g2.setFont(u8g2_font_6x10_tf); centered("REFLEX GAME", 10);
  if (rState == 1) { u8g2.setFont(u8g2_font_logisoso20_tr); centered("wait...", 42); u8g2.setFont(u8g2_font_5x8_tf); centered("touch when screen flashes", 60); }
  else if (rState == 4) { u8g2.setFont(u8g2_font_logisoso20_tr); centered("Too soon!", 42); u8g2.setFont(u8g2_font_5x8_tf); centered("touch = try again", 60); }
  else if (rState == 3) {
    snprintf(b, sizeof b, "%d ms", rLast); u8g2.setFont(u8g2_font_logisoso24_tr); centered(b, 40);
    u8g2.setFont(u8g2_font_6x10_tf); centered(rLast < 200 ? "Super fast!" : rLast < 300 ? "Good!" : rLast < 450 ? "OK" : "Sleepy?", 52);
    snprintf(b, sizeof b, "best %d ms", rBest); u8g2.setFont(u8g2_font_5x8_tf); centered(b, 63);
  } else {
    u8g2.setFont(u8g2_font_6x13B_tr); centered("touch to start", 34);
    if (rBest) { snprintf(b, sizeof b, "best %d ms", rBest); u8g2.setFont(u8g2_font_6x10_tf); centered(b, 52); }
  }
}

int dA = 1, dB = 1, rolls = 0; uint32_t rollUntil = 0, rollNext = 0;
void diceTouch() { if (millis() < rollUntil) return; rollUntil = millis() + 900; rollNext = 0; rolls++; }
void drawDie(int x, int y, int v) {
  static const uint16_t P[7] = {0, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};
  u8g2.drawRFrame(x, y, 40, 40, 6);
  for (int c = 0; c < 9; c++) if (P[v] & (1 << c)) u8g2.drawDisc(x + 10 + (c % 3) * 10, y + 10 + (c / 3) * 10, 3);
}
void drawDice() {
  if (millis() < rollUntil && millis() >= rollNext) { dA = 1 + esp_random() % 6; dB = 1 + esp_random() % 6; rollNext = millis() + 80; }
  drawDie(14, 6, dA); drawDie(74, 6, dB);
  char b[24]; u8g2.setFont(u8g2_font_6x10_tf);
  if (rolls == 0) centered("touch to roll", 59); else { snprintf(b, sizeof b, "Total %d   roll #%d", dA + dB, rolls); centered(b, 59); }
}

uint32_t flipStart = 0, flipUntil = 0; bool heads = true; int flips = 0;
void coinTouch() { if (millis() < flipUntil) return; flipStart = millis(); flipUntil = flipStart + 1400; heads = (esp_random() & 1); flips++; }
void drawCoin() {
  uint32_t now = millis(); bool fl = now < flipUntil; float t = fl ? (now - flipStart) / 1400.0f : 1.0f;
  int rx = fl ? 3 + (int)(fabs(cos(t * 6 * PI)) * 21) : 24; int yo = fl ? -(int)(sin(t * PI) * 6) : 0;
  if (!fl) { u8g2.setFont(u8g2_font_6x10_tf); centered(flips ? "COIN TOSS" : "touch to flip", 10); }
  u8g2.drawFilledEllipse(64, 30 + yo, rx, 17);
  if (rx > 8) { u8g2.setDrawColor(0); u8g2.drawEllipse(64, 30 + yo, rx - 3 < 1 ? 1 : rx - 3, 14); if (!fl) { u8g2.setFont(u8g2_font_logisoso20_tr); centered(heads ? "H" : "T", 38); } u8g2.setDrawColor(1); }
  if (!fl && flips) { u8g2.setFont(u8g2_font_6x13B_tr); centered(heads ? "HEADS" : "TAILS", 62); }
}

// ---------- prayer extras (Qibla, Ishraq, Tahajjud, Ramadan) ----------
double qiblaBearing() {
  double p1 = lat * DEG_TO_RAD, p2 = 21.4225 * DEG_TO_RAD, dl = (39.8262 - lon) * DEG_TO_RAD;
  double y = sin(dl) * cos(p2), x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  double b = atan2(y, x) * RAD_TO_DEG; return b < 0 ? b + 360.0 : b;
}
void drawExtra() {
  tm ti; bool haveT = getLocalTime(&ti, 5);
  if (!prayerOk || !haveT) { u8g2.setFont(u8g2_font_6x10_tf); centered("PRAYER EXTRAS", 10); u8g2.setFont(u8g2_font_6x13B_tr); centered("Starting...", 40); return; }
  int hd = 1, hm = 1, hy = 1440; hijriOf(ti, &hd, &hm, &hy); if (hm < 1 || hm > 12) hm = 1;
  int now = ti.tm_hour * 60 + ti.tm_min; char b[32], tb[12];
  if (hm == 9) {                                                           // Ramadan: Sehri / Iftar countdown
    bool fasting = now >= pmin[0] && now < pmin[4];
    int target = fasting ? pmin[4] : (now < pmin[0] ? pmin[0] : pmin[0] + 1440); int d = target - now;
    snprintf(b, sizeof b, "RAMADAN  day %d", hd); u8g2.setFont(u8g2_font_6x10_tf); centered(b, 10);
    u8g2.setFont(u8g2_font_6x13B_tr); centered(fasting ? "IFTAR at" : "SEHRI ends", 28);
    fmt12(target, tb, true); u8g2.setFont(u8g2_font_6x10_tf); centered(tb, 40);
    if (d >= 60) snprintf(b, sizeof b, "%dh %dm", d / 60, d % 60); else snprintf(b, sizeof b, "%d min", d);
    u8g2.setFont(u8g2_font_logisoso20_tr); centered(b, 63); return;
  }
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, "PRAYER EXTRAS");
  double q = qiblaBearing(); int qd = (int)(q + 0.5) % 360;
  static const char *DIR8[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  u8g2.setFont(u8g2_font_5x8_tf);
  snprintf(b, sizeof b, "Qibla %d %s", qd, DIR8[((qd + 22) / 45) % 8]); u8g2.drawStr(0, 26, b);
  fmt12(pmin[1] + 15, tb, true); snprintf(b, sizeof b, "Ishraq %s", tb); u8g2.drawStr(0, 38, b);
  int night = pmin[0] + 1440 - pmin[4]; fmt12(pmin[4] + night * 2 / 3, tb, true); snprintf(b, sizeof b, "Tahajjud %s", tb); u8g2.drawStr(0, 50, b);
  snprintf(b, sizeof b, "%d %s %d", hd, HMON[hm - 1], hy); u8g2.drawStr(0, 62, b);
  const int cx = 108, cy = 40, r = 17;                                     // small compass, arrow = Qibla if the device faces North
  u8g2.drawCircle(cx, cy, r); u8g2.drawStr(cx - 2, 20, "N");
  double a = q * DEG_TO_RAD; int tx = cx + (int)(sin(a) * (r - 3)), ty = cy - (int)(cos(a) * (r - 3));
  u8g2.drawLine(cx, cy, tx, ty); u8g2.drawDisc(tx, ty, 2);
}

// ---------- popup message (after-prayer dhikr, Fajr ending, Isha not marked) ----------
char mH[22] = "", m1[24] = "", m2[24] = "", m3[24] = ""; uint32_t msgUntil = 0; int dhKey = -1, fjKey = -1, isKey = -1;
void showMsg(const char *h, const char *a, const char *b, const char *c, int secs, int beeps) {
  snprintf(mH, sizeof mH, "%s", h); snprintf(m1, sizeof m1, "%s", a); snprintf(m2, sizeof m2, "%s", b); snprintf(m3, sizeof m3, "%s", c);
  msgUntil = millis() + secs * 1000UL; wake(); if (beeps) beep(beeps, 120, 120);
}
void drawMsg() {
  u8g2.setFont(u8g2_font_6x10_tf); centered(mH, 10);
  const char *L[3] = {m1, m2, m3}; int n = 0; for (int i = 0; i < 3; i++) if (L[i][0]) n++;
  static const int Y1[1] = {40}, Y2[2] = {32, 50}, Y3[3] = {28, 43, 58}; int k = 0;
  u8g2.setFont(u8g2_font_6x13B_tr);
  for (int i = 0; i < 3; i++) if (L[i][0]) { centered(L[i], n == 1 ? Y1[0] : n == 2 ? Y2[k] : Y3[k]); k++; }
}

void startRing(const char *t, const char *m) {
  snprintf(ringT, sizeof ringT, "%s", t); snprintf(ringM, sizeof ringM, "%.21s", m);
  ringUntil = millis() + 90000UL; wake(); beep(4, 500, 150); ringBeep = millis();
}
void drawRing() {
  u8g2.setFont(u8g2_font_logisoso20_tr); centered(ringT, 26);
  u8g2.setFont(u8g2_font_6x13B_tr); centered(ringM, 46);
  u8g2.setFont(u8g2_font_6x10_tf); centered("touch = stop", 61);
  if ((millis() / 400) % 2) { u8g2.drawBox(0, 0, 6, 6); u8g2.drawBox(122, 0, 6, 6); }
}
void lockEntry(uint32_t dur) {                                     // one touch while locked: short or long
  char c = dur >= 600 ? 'L' : 'S'; lockLast = millis();
  if (lockN < 7) { lockIn[lockN++] = c; lockIn[lockN] = 0; }
  beepQ(1, c == 'L' ? 60 : 15, 0);
  if (lockN >= (int)strlen(LOCK_PATTERN)) {
    if (!strcmp(lockIn, LOCK_PATTERN)) { isLocked = false; beepQ(2, 60, 60); }
    else { lockBadUntil = millis() + 1200; beepQ(1, 300, 0); }
    lockN = 0; lockIn[0] = 0;
  }
}
void drawLock() {
  tm ti; bool ht = getLocalTime(&ti, 5);
  u8g2.drawBox(3, 7, 9, 7); u8g2.drawFrame(5, 2, 5, 7);
  u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(16, 11, "LOCKED");
  if (ht) { u8g2.drawStr(116, 11, ti.tm_hour < 12 ? "AM" : "PM");
    int h12 = ti.tm_hour % 12; if (!h12) h12 = 12; char tb[8]; snprintf(tb, sizeof tb, "%d:%02d", h12, ti.tm_min);
    u8g2.setFont(u8g2_font_logisoso24_tr); centered(tb, 42); u8g2.setFont(u8g2_font_6x10_tf); }
  if (millis() < lockBadUntil) centered("WRONG", 61);
  else if (lockN > 0) { for (int i = 0; i < lockN; i++) { int x = 64 - lockN * 5 + i * 10 + 5; if (lockIn[i] == 'L') u8g2.drawBox(x - 3, 57, 7, 3); else u8g2.drawDisc(x, 58, 2); } }
  else if (ht && prayerOk) { int df, pi = nextPrayerIdx(ti.tm_hour * 60 + ti.tm_min, &df); char pt[12], ln[32]; fmt12(pmin[pi], pt, true); snprintf(ln, sizeof ln, "Next %s %s", PSHORT[pi], pt); centered(ln, 61); }
}

#ifdef DASH_PASS                                                    // phone web dashboard: http://<buddy IP>  (user "khan", password = DASH_PASS from secrets.h)
#include <WebServer.h>
WebServer web(80);
static bool webStarted = false;
static String webBtn(const char *label, const char *cmd) { return String("<form method=post action=/cmd style='display:inline'><input type=hidden name=c value='") + cmd + "'><button>" + label + "</button></form> "; }
void webRoot() {
  if (!web.authenticate("khan", DASH_PASS)) { web.requestAuthentication(); return; }
  tm ti; bool ht = getLocalTime(&ti, 5); char b[48];
  String h = F("<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'><title>Khan Buddy</title><style>body{font-family:sans-serif;max-width:480px;margin:12px auto;padding:0 10px}button,input{font-size:18px;padding:10px;margin:3px}input[type=text]{width:90%}</style><h2>Khan's AI Buddy</h2>");
  if (ht) { snprintf(b, sizeof b, "%02d:%02d  %02d-%02d", ti.tm_hour, ti.tm_min, ti.tm_mday, ti.tm_mon + 1); h += String("<p>Time: <b>") + b + "</b></p>"; }
  if (ht && prayerOk) { int df, pi = nextPrayerIdx(ti.tm_hour * 60 + ti.tm_min, &df); char pt[12]; fmt12(pmin[pi], pt, true); snprintf(b, sizeof b, "%s %s", PSHORT[pi], pt); h += String("<p>Next prayer: <b>") + b + "</b></p>"; }
  if (!isnan(tempC)) { snprintf(b, sizeof b, "%.0f C, rain %d%%", tempC, rainP < 0 ? 0 : rainP); h += String("<p>Weather: ") + b + "</p>"; }
  h += String("<p>Wi-Fi ") + WiFi.RSSI() + " dBm, free RAM " + (ESP.getFreeHeap() / 1024) + " KB, lock " + (lockOn ? "ON" : "off") + (isLocked ? " (locked)" : "") + "</p><hr>";
  h += webBtn("Timer 5 min", "timer: 5") + webBtn("Timer 10", "timer: 10") + webBtn("Timer 25", "timer: 25") + webBtn("Stop all", "alarm: off") + "<br>";
  h += webBtn("Lock ON", "lock: on") + webBtn("Lock OFF", "lock: off") + webBtn("Water ON", "water: on") + webBtn("Water OFF", "water: off") + "<hr>";
  h += F("<form method=post action=/cmd><input type=text name=c placeholder='alarm: 6:30   |   remind: 15:30 text   |   msg:Title|text'><br><button>Send</button></form>");
  web.send(200, "text/html", h);
}
void webCmd() {
  if (!web.authenticate("khan", DASH_PASS)) { web.requestAuthentication(); return; }
  String c = web.arg("c"); c.trim(); clean(c); String lm = c; lm.toLowerCase();
  if (lm.startsWith("msg:")) { String m = c.substring(4); int bar = m.indexOf('|'); String t = bar > 0 ? m.substring(0, bar) : String("MESSAGE"); String x = bar > 0 ? m.substring(bar + 1) : m; showMsg(t.substring(0, 20).c_str(), x.substring(0, 23).c_str(), "", "", 10, 2); }
  else if (c.length()) cmdPhone(c, lm);
  web.sendHeader("Location", "/"); web.send(303);
}
static void webLoop() {
  if (!webStarted && WiFi.status() == WL_CONNECTED) { web.on("/", HTTP_GET, webRoot); web.on("/cmd", HTTP_POST, webCmd); web.begin(); webStarted = true; }
  if (webStarted) web.handleClient();
}
#else
static void webLoop() {}
#endif

#ifdef HAVE_OTA
bool otaOn = false; int otaPct = -1;
void otaBegin() {
  if (otaOn || WiFi.status() != WL_CONNECTED) return;
  ArduinoOTA.setHostname("khan-buddy");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() { otaPct = -1; u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x13B_tr); centered("UPDATING", 28); u8g2.setFont(u8g2_font_6x10_tf); centered("do not switch off", 46); u8g2.sendBuffer(); });
  ArduinoOTA.onProgress([](unsigned int p, unsigned int t) {
    int pct = t ? (int)((uint64_t)p * 100 / t) : 0; if (pct == otaPct) return; otaPct = pct;
    u8g2.clearBuffer(); u8g2.setFont(u8g2_font_6x13B_tr); centered("UPDATING", 20);
    u8g2.drawFrame(14, 30, 100, 10); u8g2.drawBox(14, 30, pct, 10);
    char b[8]; snprintf(b, sizeof b, "%d%%", pct); u8g2.setFont(u8g2_font_6x10_tf); centered(b, 58); u8g2.sendBuffer(); });
  ArduinoOTA.onEnd([]() { beep(2, 100, 100); });
  ArduinoOTA.begin(); otaOn = true;
}
#endif

void bleBegin();
void setup() {
  pinMode(PIN_TOUCH, INPUT_PULLDOWN);
  pinMode(PIN_BUZZ, OUTPUT); digitalWrite(PIN_BUZZ, LOW);
  u8g2.begin();
  loadPrefs();
  lockOn = prefs.getBool("lock", false); remOn = prefs.getBool("rem", true); isLocked = lockOn;
  setClockFromBuild();
  restoreSavedTime();
  loadLoc();
  Serial.begin(115200);
  u8g2.clearBuffer();
  { tm gt; int gh = getLocalTime(&gt, 5) ? gt.tm_hour : 12;                      // greeting by time of day
    const char *gr = gh < 5 ? "Good night" : gh < 12 ? "Good morning" : gh < 17 ? "Good afternoon" : gh < 21 ? "Good evening" : "Good night";
    u8g2.setFont(u8g2_font_6x13B_tr); centered(gr, 24); }
  u8g2.setFont(u8g2_font_logisoso24_tr); centered("Khan", 58);
  u8g2.sendBuffer();
  beep(1, 70, 70); beep(1, 70, 70); beep(1, 260, 0);   // welcome tune
  delay(400);
  onlineUpdate(true);
  beepQ(2, 80, 80);   // ready
  lastInteract = millis();
}

// ---------- FLAPPY BUDDY (touch = flap) ----------
static float fY = 32, fV = 0; static int fScore = 0, fBest = 0, fPX[2], fGY[2]; static bool fPass[2], fRun = false, fDead = false; static uint32_t fDeadAt = 0;
void flapReset() { fY = 32; fV = 0; fScore = 0; fPX[0] = 128; fPX[1] = 198; fGY[0] = 32; fGY[1] = 22 + esp_random() % 22; fPass[0] = fPass[1] = false; fRun = true; fDead = false; }
void flapTouch() { if (fDead) { if (millis() - fDeadAt > 700) flapReset(); return; } if (!fRun) flapReset(); fV = -2.6f; }
void drawFlap() {
  if (!fRun) {
    u8g2.setFont(u8g2_font_6x13B_tr); centered("FLAPPY BUDDY", 24);
    u8g2.setFont(u8g2_font_6x10_tf); centered("touch = flap", 40);
    char b[24]; snprintf(b, sizeof b, "best %d", fBest); centered(b, 56); return;
  }
  if (!fDead) {
    fV += 0.35f; fY += fV;
    for (int i = 0; i < 2; i++) {
      fPX[i] -= 2;
      if (fPX[i] < -10) { fPX[i] += 140; fGY[i] = 22 + esp_random() % 22; fPass[i] = false; }
      if (!fPass[i] && fPX[i] + 10 < 21) { fPass[i] = true; fScore++; if (fScore > fBest) fBest = fScore; }
      if (fPX[i] <= 27 && fPX[i] + 10 >= 21 && (fY - 3 < fGY[i] - 13 || fY + 3 > fGY[i] + 13)) fDead = true;
    }
    if (fY < 3 || fY > 61) fDead = true;
    if (fDead) { fDeadAt = millis(); beepQ(1, 120, 0); }
  }
  for (int i = 0; i < 2; i++) { u8g2.drawBox(fPX[i], 0, 10, fGY[i] - 13); u8g2.drawBox(fPX[i], fGY[i] + 13, 10, 64 - (fGY[i] + 13)); }
  u8g2.drawDisc(24, (int)fY, 3); u8g2.setDrawColor(0); u8g2.drawPixel(25, (int)fY - 1); u8g2.setDrawColor(1);
  char sc[8]; snprintf(sc, sizeof sc, "%d", fScore); u8g2.setFont(u8g2_font_6x10_tf); u8g2.drawStr(0, 10, sc);
  if (fDead) {
    u8g2.setDrawColor(0); u8g2.drawBox(14, 18, 100, 30); u8g2.setDrawColor(1); u8g2.drawFrame(14, 18, 100, 30);
    u8g2.setFont(u8g2_font_6x13B_tr); centered("GAME OVER", 33);
    char b[24]; snprintf(b, sizeof b, "%d  best %d", fScore, fBest); u8g2.setFont(u8g2_font_6x10_tf); centered(b, 44);
  }
}

// ---------- MAGIC 8 BALL (touch = ask) ----------
static const char* const BALLA[] = {"Aama, kandippa!", "Illa da", "Try pannu, pona poga", "Inshallah nadakkum", "Konjam wait pannu", "100% sure", "Vendaam, vittudu", "Seekiram nadakkum", "Allah knows best", "Doubt dhaan", "Dua pannitu kelu", "Mudiyaadhu pola", "Sema, poo!", "Nalladhe nadakkum"};
#define NBALL 14
static uint32_t bUntil = 0; static int bAns = -1;
void ballTouch() { if (millis() < bUntil) return; bUntil = millis() + 1300; bAns = esp_random() % NBALL; beepQ(1, 60, 0); }
void drawBall() {
  u8g2.setFont(u8g2_font_6x10_tf); centered("MAGIC 8 BALL", 10);
  if (millis() < bUntil) {
    int dx = (int)(sin(millis() / 40.0) * 8);
    u8g2.drawDisc(64 + dx, 40, 18); u8g2.setDrawColor(0); u8g2.setFont(u8g2_font_6x13B_tr); u8g2.drawStr(61 + dx, 45, "8"); u8g2.setDrawColor(1);
  } else if (bAns >= 0) {
    u8g2.drawRFrame(2, 20, 124, 28, 4); u8g2.setFont(u8g2_font_6x10_tf); centered(BALLA[bAns], 38);
    u8g2.setFont(u8g2_font_5x8_tf); centered("touch = ask again", 61);
  } else {
    u8g2.setFont(u8g2_font_6x10_tf); centered("Think of a question", 34); centered("then touch", 48);
  }
}

// ---------- STAND-UP REMINDER (every 30 min, 8 AM - 10 PM): a little stick-man stretches on screen ----------
static uint32_t standUntil = 0; static int standKey = -1;
static const char* const STAND_TIPS[] = {"Stretch arms", "Walk 2 minutes", "Drink water", "Look far, 20 sec", "Roll shoulders", "10 deep breaths"};
void drawStand() {
  int ph = (millis() / 450) % 2;
  u8g2.drawDisc(24, 14, 5);                                                       // head
  u8g2.drawLine(24, 20, 24, 40);                                                  // body
  if (ph) { u8g2.drawLine(24, 24, 11, 12); u8g2.drawLine(24, 24, 37, 12); }       // arms up
  else    { u8g2.drawLine(24, 24, 13, 36); u8g2.drawLine(24, 24, 35, 36); }       // arms down
  if (ph) { u8g2.drawLine(24, 40, 15, 56); u8g2.drawLine(24, 40, 33, 56); }       // legs apart
  else    { u8g2.drawLine(24, 40, 21, 56); u8g2.drawLine(24, 40, 27, 56); }
  u8g2.drawHLine(4, 58, 40);
  u8g2.setFont(u8g2_font_6x13B_tr); u8g2.drawStr(50, 22, "STAND"); u8g2.drawStr(50, 36, "UP!");
  u8g2.setFont(u8g2_font_5x8_tf); u8g2.drawStr(50, 48, STAND_TIPS[(millis() / 5000) % 6]); u8g2.drawStr(50, 60, "30 min sitting");
}

// ---------- BLUETOOTH (BLE, Nordic UART style): the phone sends short text commands, no internet needed ----------
//   time: 2026-12-25 22:20      set the clock       loc: 11.575,77.592,Anthiyur   set the place
//   msg: Title|text             show a popup        ask: your question            ask the AI
static String bleQueue; static volatile uint32_t bleLastRx = 0;
#ifdef HAVE_BLE
static BLEStream bleSerial;                                     // Nordic UART service (nRF Connect / Serial Bluetooth Terminal apps)
void bleBegin() { bleSerial.begin("Khan Buddy"); }
static void bleSay(const char *t) { bleSerial.write((const uint8_t *)t, strlen(t)); }
static void bleRxPump() { while (bleSerial.available()) { int c = bleSerial.read(); if (c >= 0) { bleQueue += (char)c; bleLastRx = millis(); } } }
#else
void bleBegin() {}
static void bleSay(const char *) {}
static void bleRxPump() {}
#endif
static void bleLine(String txt) {
  txt.trim(); if (txt.length() == 0) return;
  String lm = txt; lm.toLowerCase();
  if (lm.startsWith("time:")) {
    String a = txt.substring(5); a.trim(); time_t e = 0; int Y, M, D, h, m;
    if (a.length() >= 9 && a.indexOf('-') < 0) e = (time_t)strtoul(a.c_str(), nullptr, 10);
    else if (sscanf(a.c_str(), "%d-%d-%d %d:%d", &Y, &M, &D, &h, &m) == 5) { tm t = {}; t.tm_year = Y - 1900; t.tm_mon = M - 1; t.tm_mday = D; t.tm_hour = h; t.tm_min = m; setenv("TZ", "UTC0", 1); tzset(); e = mktime(&t) - TZ_OFFSET_SEC; }
    if (e > 1700000000) { timeval tv = { e, 0 }; settimeofday(&tv, nullptr); saveTimeNow(); configTime(TZ_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com"); prayerOk = false; bleSay("OK time\n"); }
    else { configTime(TZ_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com"); bleSay("time? use time: 2026-12-25 22:20\n"); }
    return;
  }
  String title = "Phone", body = txt;
  if (lm.startsWith("msg:")) { body = txt.substring(4); body.trim(); int b = body.indexOf('|'); if (b > 0) { title = body.substring(0, b); body = body.substring(b + 1); } }
  JsonDocument d; d["event"] = "message"; d["time"] = 0; d["title"] = title; d["message"] = body;
  String ln; serializeJson(d, ln);
  if (ntfyLine(ln)) { notifUntil = millis() + 10000UL; wake(); beepQ(2, 100, 100); bleSay("OK shown\n"); } else bleSay("OK\n");
}
static void bleLoop() {
  bleRxPump();
  if (bleQueue.length() == 0) return;
  if (bleQueue.indexOf('\n') < 0 && millis() - bleLastRx < 400) return;       // wait for the end of the message
  String q = bleQueue; bleQueue = "";
  int st = 0; while (st < (int)q.length()) { int nl = q.indexOf('\n', st); if (nl < 0) nl = q.length(); bleLine(q.substring(st, nl)); st = nl + 1; }
}

void loop() {
#ifdef HAVE_OTA
  otaBegin(); ArduinoOTA.handle();                                  // wireless update (waits quietly until you press Upload)
  { static uint32_t ipAt = 0; if (millis() - ipAt > 15000UL) { ipAt = millis(); Serial.printf("OTA %s  IP %s\n", otaOn ? "ready" : "waiting for Wi-Fi", WiFi.localIP().toString().c_str()); } }
#endif
  bool t = digitalRead(PIN_TOUCH) == HIGH;
  static uint32_t tStart = 0; static bool consumed = false, firedNow = false;
  if (t && !lastT) {                                                // press started
    tStart = millis(); consumed = false;
    if (mode != ACTIVE) { wake(); screenNo = 0; consumed = true; }   // first touch only wakes it
    else if (millis() < ringUntil) { ringUntil = 0; lastInteract = millis(); consumed = true; }   // touch stops alarm / timer
    else if (alertIdx >= 0 && millis() < alertUntil) { alertUntil = 0; lastInteract = millis(); consumed = true; }
    firedNow = false;
    if (!consumed && millis() < standUntil) { standUntil = 0; consumed = true; lastInteract = millis(); }   // touch closes the stand-up reminder
    if (!consumed && screenNo == S_REFLEX) { reflexTouch(); firedNow = true; lastInteract = millis(); }   // reflex reacts on press
    if (!consumed && screenNo == S_FLAP) { flapTouch(); firedNow = true; lastInteract = millis(); }        // flappy reacts on press
  }
  if (t && !consumed && !isLocked && millis() - tStart > 1000) {                  // LONG press
    consumed = true; lastInteract = millis();
    beepQ(1, 40, 0); if (screenNo < NAUTO) screenNo = S_TAS; else screenNo = (screenNo >= NSCREENS - 1) ? 0 : screenNo + 1;
  }
  if (!t && lastT && !consumed && !firedNow && !isLocked && millis() - tStart > 30 && millis() - lastTouch > 250) {   // SHORT press (on release)
    lastTouch = millis(); lastInteract = millis();
    if (screenNo == S_FACE) petFace();
    else if (screenNo < NAUTO) { beepQ(1, 15, 0); int nx = screenNo; do { nx = (nx + 1) % NAUTO; } while ((nx == 6 && nN == 0) || nx == 7); screenNo = nx; }
    else if (screenNo == S_DICE) diceTouch();
    else if (screenNo == S_COIN) coinTouch();
    else if (screenNo == S_LOG) logTouch();
    else if (screenNo == S_REFLEX) { }
    else if (screenNo == S_FLAP) { }
    else if (screenNo == S_BALL) ballTouch();
    else if (screenNo == S_TAS) { tasCount++; if (tasCount % 33 == 0) beepQ(1, 200, 0); if (tasCount >= 100) { beepQ(2, 300, 150); tasCount = 0; } }
    else if (screenNo == S_POMO) { pomRun = !pomRun; pomLast = millis(); }
    else { if (swState == 0) { swState = 1; swStart = millis(); } else if (swState == 1) { swAccum += millis() - swStart; swState = 2; } else { swState = 0; swAccum = 0; } }
  }
  if (isLocked && !t && lastT && !consumed && millis() - tStart > 30) { lockEntry(millis() - tStart); lastInteract = millis(); }   // locked: touches are pattern entries
  lastT = t;
  if (pomRun) {                                                      // pomodoro clock
    uint32_t el = millis() - pomLast; pomLast = millis();
    if (pomRemain > el) pomRemain -= el;
    else { beepQ(3, 300, 200); if (pomMode == 0) { pomMode = 1; pomRemain = 5UL * 60000UL; } else { pomMode = 0; pomRemain = 25UL * 60000UL; pomRun = false; } }
  }
  tm ti; bool haveT = getLocalTime(&ti, 5);
  if (haveT && (!prayerOk || (prayerCalc && ti.tm_yday != prayerDay))) calcPrayer(ti);   // never stay without prayer times
  static uint32_t alertBeepAt = 0, remindBeepAt = 0;
  // prayer-time alert: wakes the screen at each prayer time
  if (haveT && prayerOk) {
    int nowMin = ti.tm_hour * 60 + ti.tm_min;
    const int order[5] = {0, 2, 3, 4, 5};
    for (int k = 0; k < 5; k++) { int i = order[k], key = ti.tm_yday * 10 + i;
      if (nowMin == pmin[i] && alertKey != key) { alertKey = key; alertIdx = i; alertUntil = millis() + 90000UL; wake(); screenNo = 0; blinkTwice(); beep(3, 350, 250); alertBeepAt = millis(); }
      else if (nowMin == pmin[i] - 10 && remindKey != key) { remindKey = key; remindIdx = i; remindUntil = millis() + 20000UL; wake(); beep(3, 200, 150); remindBeepAt = millis(); }
    }
  }
  // AUTO screen change (no touch needed): Next prayer 15 s, news 14 s, others 8 s
  static int prevScreen = -1; static uint32_t lastScreenChange = 0;
  if (screenNo != prevScreen) { prevScreen = screenNo; lastScreenChange = millis(); }
  bool alerting = alertIdx >= 0 && millis() < alertUntil;
  bool reminding = !alerting && remindIdx >= 0 && millis() < remindUntil;
  if (alerting && millis() - alertBeepAt > 30000UL) { alertBeepAt = millis(); beep(3, 300, 200); }     // repeats every 30 s during the alert
  if (reminding && millis() - remindBeepAt > 8000UL) { remindBeepAt = millis(); beep(2, 150, 120); }
  if (haveT) { int nm = ti.tm_hour * 60 + ti.tm_min; for (int k = 0; k < NHAB; k++) { int key = ti.tm_yday * 100 + k; if (nm == HABITS[k].h * 60 + HABITS[k].m && habKey != key && !alerting && !reminding) { habKey = key; habIdx = k; habUntil = millis() + 15000UL; wake(); beepQ(1, 200, 0); } } }
  bool habit = !alerting && !reminding && habIdx >= 0 && millis() < habUntil;
  bool ringing = millis() < ringUntil;
  if (cfmPending) { cfmPending = false; showMsg(cfmH, cfmA, cfmB, "", 6, 1); }
  if (lockSave) { lockSave = false; prefs.putBool("lock", lockOn); if (isLocked) screenNo = 0; }
  if (remSave) { remSave = false; prefs.putBool("rem", remOn); }
  if (lockOn && !isLocked && millis() - lastInteract > 120000UL) { isLocked = true; screenNo = 0; lockN = 0; lockIn[0] = 0; }   // auto-lock after 2 min idle
  if (lockN && millis() - lockLast > 6000UL) { lockN = 0; lockIn[0] = 0; }
  if (haveT) {                                                      // alarms and reminders
    int nm = ti.tm_hour * 60 + ti.tm_min;
    for (int k = 0; k < 4; k++) if (evs[k].on && nm == evs[k].min && evs[k].fired != ti.tm_yday) {
      evs[k].fired = ti.tm_yday; if (!evs[k].daily) evs[k].on = false;
      startRing(evs[k].kind == 'A' ? "ALARM" : "REMINDER", evs[k].txt); ringing = true; }
  }
  if (tmrAt && (int32_t)(millis() - tmrAt) >= 0) { tmrAt = 0; startRing("TIMER", "Time is up"); ringing = true; }
  if (ringing && millis() - ringBeep > 1800UL) { beep(4, 500, 150); ringBeep = millis(); }   // long loud beeps, almost non-stop
  if (haveT && !alerting && !reminding && !habit && !ringing) {      // water, eye rest, rain, morning summary
    int hr = ti.tm_hour, mi = ti.tm_min, yd = ti.tm_yday;
    if (remOn && hr >= 9 && hr <= 21) {
      if (mi == 15 && waterKey != yd * 100 + hr) { waterKey = yd * 100 + hr; showMsg("WATER TIME", "Thanni kudi", "1 glass", "", 10, 1); }
      else if (mi == 45 && eyeKey != yd * 100 + hr) { eyeKey = yd * 100 + hr; showMsg("EYE REST", "Look far away", "for 20 seconds", "", 25, 1); }
    }
    bool rainNow = (wcode >= 51 && wcode <= 67) || (wcode >= 80 && wcode <= 82) || wcode >= 95;
    if (timeOk && hr >= 6 && hr <= 21 && rainKey != yd && (rainP >= 60 || rainNow)) {
      rainKey = yd; char b[24]; if (rainNow) snprintf(b, sizeof b, "Raining now"); else snprintf(b, sizeof b, "%d%% today", rainP);
      showMsg("RAIN ALERT", "Rain chance", b, "Umbrella edu", 20, 2); }
    if (hr == 6 && mi == 30 && sumKey != yd) { sumKey = yd;
      char l1[24], l2[24], l3[24] = "", pt[12];
      if (!isnan(tempC)) snprintf(l1, sizeof l1, "%.0fC %s", tempC, wtext(wcode)); else snprintf(l1, sizeof l1, "Have a great day");
      if (!isnan(hiC) && !isnan(loC)) snprintf(l2, sizeof l2, "H%.0f L%.0f Rain %d%%", hiC, loC, rainP < 0 ? 0 : rainP); else l2[0] = 0;
      if (prayerOk) { int df, pi = nextPrayerIdx(hr * 60 + mi, &df); fmt12(pmin[pi], pt, true); snprintf(l3, sizeof l3, "%s %s", PSHORT[pi], pt); }
      showMsg("GOOD MORNING", l1, l2, l3, 20, 1); }
  }
  { static uint32_t nwAt = 0, nwSince = 0; static int nwFail = 0; static bool nwDown = false;   // internet watchdog (checks once a minute)
    if (!String(WIFI_SSID).startsWith("your-") && millis() > 90000UL && millis() - nwAt > 60000UL) { nwAt = millis();
      bool ok = false; if (WiFi.status() == WL_CONNECTED) { WiFiClient c; ok = c.connect("1.1.1.1", 443, 2500); c.stop(); }
      if (ok) { nwFail = 0; if (nwDown) { nwDown = netDownG = false; if (!quietNow()) { char b[24]; snprintf(b, sizeof b, "down %lu min", (unsigned long)((millis() - nwSince) / 60000UL)); showMsg("INTERNET OK", "back online", b, "", 8, 1); } } }
      else if (++nwFail >= 3 && !nwDown) { nwDown = netDownG = true; nwSince = millis(); if (!quietNow()) showMsg("NO INTERNET", "Check router", "or Wi-Fi", "", 20, 3); } } }
  { static uint32_t lastTs = 0; static bool syncSaved = false;                  // save the time: right after a Wi-Fi sync, then every 15 min
    if (timeOk && !syncSaved) { syncSaved = true; saveTimeNow(); lastTs = millis(); }
    if (millis() - lastTs > 900000UL) { lastTs = millis(); saveTimeNow(); } }
  if (locDirty) { locDirty = false; prefs.putFloat("lat", lat); prefs.putFloat("lon", lon); prefs.putString("city", city); }
  { static float svU = NAN, svB = NAN;                                          // keep the latest rates in flash
    if (ratesFresh && !isnan(usdInr) && usdInr != svU) { svU = usdInr; prefs.putFloat("usd", usdInr); }
    if (ratesFresh && !isnan(btcInr) && btcInr != svB) { svB = btcInr; prefs.putFloat("btc", btcInr); } }
  if (ntpSynced && !timeOk) { timeOk = true; lastNtp = millis(); }          // sync that finished late
  if (haveT && timeOk) trackSync(ti);
  if (haveT && prayerOk && !alerting && !reminding && !habit) {                 // after-prayer dhikr, Fajr ending, Isha not ticked
    int nm = ti.tm_hour * 60 + ti.tm_min;
    for (int k = 0; k < 5; k++) { int key = ti.tm_yday * 10 + k;
      if (nm == pmin[TRK_IDX[k]] + 5 && dhKey != key) { dhKey = key; showMsg("AFTER PRAYER", "SubhanAllah x33", "Alhamdulillah x33", "Allahu Akbar x34", 25, 1); } }
    if (nm == pmin[1] - 20 && fjKey != ti.tm_yday && !(pMask & 1)) { fjKey = ti.tm_yday; showMsg("FAJR ENDING", "Sunrise in", "20 minutes", "", 20, 3); }
    if (nm == 22 * 60 + 30 && isKey != ti.tm_yday && !(pMask & 16) && nm > pmin[5]) { isKey = ti.tm_yday; showMsg("ISHA", "not ticked yet", "", "", 15, 2); }
  }
  if (haveT && ti.tm_hour >= 8 && ti.tm_hour < 22 && ti.tm_min % 30 == 0 && !alerting && !reminding && !habit) {   // every :00 and :30
    int key = ti.tm_yday * 100 + ti.tm_hour * 2 + (ti.tm_min >= 30);
    if (standKey != key) { standKey = key; standUntil = millis() + 25000UL; wake(); beep(2, 100, 100); } }
  bool msgOn = !alerting && !reminding && !habit && millis() < msgUntil;
  bool standOn = !alerting && !reminding && !habit && !msgOn && millis() < standUntil;
  if (mode == ACTIVE && !isLocked && screenNo < NAUTO && !alerting && !reminding && !habit && !msgOn && millis() >= notifUntil && !(screenNo == S_FACE && millis() < petUntil + 4000UL)) {
    uint32_t dwell = (screenNo == 0) ? 15000UL : (screenNo == S_FACE) ? 12000UL : (screenNo == S_EXTRA) ? 9000UL : (screenNo == 4 ? 28000UL : (screenNo == 5 && millis() < aiAnswerUntil) ? 30000UL : 8000UL);
    if (millis() - lastScreenChange > dwell) {
      int nx = screenNo;
      do { nx = (nx + 1) % NAUTO; } while ((nx == 6 && nN == 0) || nx == 7);   // skip empty notifications screen
      screenNo = nx;
    }
  }
  if (alerting || reminding || habit || msgOn || standOn || ringing) lastInteract = millis();
  if (mode == ACTIVE && ((screenNo == S_POMO && pomRun) || (screenNo == S_SW && swState == 1) || (screenNo == S_FLAP && fRun && !fDead))) lastInteract = millis();
  uint32_t idle = millis() - lastInteract;
  bool night = haveT && (ti.tm_hour >= NIGHT_START_H || ti.tm_hour < NIGHT_END_H);
  if (night && mode != OFFM && !alerting && !reminding && !habit && !msgOn && idle > 30000UL) { mode = OFFM; u8g2.setPowerSave(1); }
  if (mode == ACTIVE) {
    if (idle > SLEEP_AFTER_MS) { mode = WALL; wallStart = millis(); u8g2.setContrast(8); pickWall(); }
  } else if (mode == WALL) {
    if (millis() - wallStart > SCREEN_OFF_MS) { mode = OFFM; u8g2.setPowerSave(1); }
    else if (millis() - wallChange > 12000) pickWall();
  }
  if (WiFi.status() != WL_CONNECTED && !String(WIFI_SSID).startsWith("your-") && timeOk && millis() - lastReconn > 30000UL) { WiFi.reconnect(); lastReconn = millis(); }
  { static bool bleOn = false; if (!bleOn && millis() > 150000UL && newsN > 0) { bleOn = true; bleBegin(); } else if (!bleOn && millis() > 420000UL) { bleOn = true; bleBegin(); } }   // Bluetooth starts AFTER news + map are loaded (it uses a lot of RAM)
  bleLoop();
  webLoop();
  { uint32_t before = notifUntil; ntfyStream(); if (notifUntil != before) { wake(); beepQ(2, 100, 100); } }
  if (!ntfyUp && millis() - lastPoll > 20000UL) { lastPoll = millis(); uint32_t before = notifUntil; pollNotif(); if (notifUntil != before) { wake(); beepQ(2, 100, 100); } }
  if (pendingAsk.length()) {                                       // question sent from phone: "ask: ..." / "tr: ..."
    String q = pendingAsk; pendingAsk = ""; wake(); screenNo = 5; lastInteract = millis();
    showUpdating("Asking AI...");
    String a; if (geminiAsk(q, a)) aiAnswer = a; else aiAnswer = String("E") + aiErr + " " + aiErrMsg;
    aiAnswerUntil = millis() + 90000UL; beepQ(1, 150, 0); lastInteract = millis(); lastScreenChange = millis();
  }
  if (mapN == 0 && !slowPending && mode == ACTIVE && millis() > 30000UL && millis() - lastInteract > 4000UL && WiFi.status() == WL_CONNECTED) fetchMap();   // keep trying until the map loads
  if (slowPending && millis() > 25000UL && mode == ACTIVE) { slowPending = false; fetchMarkets(); fetchNews(); fetchMap(); }   // slow data loads after the screens are already usable
  bool newDay = prayerOk && haveT && ti.tm_yday != prayerDay;
  if (millis() - lastUpdate > retryMs || (newDay && millis() - lastUpdate > 60000UL)) onlineUpdate();
  if (mode == OFFM) { delay(100); return; }
  u8g2.clearBuffer();
  if (mode == WALL) drawWall();
  else if (ringing) drawRing();
  else if (millis() < notifUntil && nN > 0) drawPopup();
  else if (alerting) drawAdhan();
  else if (reminding) drawRemind();
  else if (habit) drawHabit();
  else if (msgOn) drawMsg();
  else if (standOn) drawStand();
  else if (isLocked) drawLock();
  else switch (screenNo) {
    case 0: drawPrayerMain(); break;
    case 1: drawPrayerAll(); break;
    case 2: drawClock(); break;
    case 3: drawWeather(); break;
    case 4: drawNews(); break;
    case 5: drawAI(); break;
    case 6: drawNotifs(); break;
    case 7: drawMap(); break;
    case 8: drawMarkets(); break;
    case 9: drawStatus(); break;
    case 10: drawWorld(); break;
    case 11: drawMoon(); break;
    case 12: drawCountdown(); break;
    case S_FACE: drawFace(); break;
    case S_EXTRA: drawExtra(); break;
    case S_TAS: drawTasbeeh(); break;
    case S_POMO: drawPomo(); break;
    case S_SW: drawStopwatch(); break;
    case S_REFLEX: drawReflex(); break;
    case S_DICE: drawDice(); break;
    case S_COIN: drawCoin(); break;
    case S_FLAP: drawFlap(); break;
    case S_BALL: drawBall(); break;
    default: drawLog(); break;
  }
  u8g2.sendBuffer();
  delay(50);
}
