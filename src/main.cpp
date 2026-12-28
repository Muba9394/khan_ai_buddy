// Khan's Companion - AI Buddy (offline + online)
// Board: ESP32-C3 Super Mini | OLED SDA=8 SCL=9 | Touch=3 | Buzzer (active-high)=7
// Offline: rule-based buddy on the chip, always works.
// Online : at Sync (hold touch 2 s) it fetches the time and one short note from Claude,
//          saves it to flash, and shows it all day, even with Wi-Fi off.
#include <Arduino.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include "secrets.h"

#define PIN_TOUCH 3
#define PIN_BUZZ  7
#define WATER_GOAL 8
#define TZ_OFFSET_SEC 19800   // India, UTC+5:30

U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, 9, 8); // clock=9 (SCL), data=8 (SDA)
Preferences prefs;

int water = 0, dhikr = 0, screen = 0;
bool synced = false;
String onlineNote = "";      // today's note from Claude ("" = none yet)
String shown = "";           // text currently on Buddy screen
uint32_t lastPick = 0, lastDraw = 0, lastActivity = 0;
String status = "";          // short status line (Syncing..., etc.)

// ---------- sound ----------
void beep(int ms) { digitalWrite(PIN_BUZZ, HIGH); delay(ms); digitalWrite(PIN_BUZZ, LOW); }   // bare active buzzer: HIGH = sound

// ---------- touch gestures ----------
enum Gesture { G_NONE, G_TAP, G_DOUBLE, G_LONG };
Gesture readGesture() {
  static bool down = false, longFired = false;
  static uint32_t t0 = 0, lastUp = 0;
  static uint8_t taps = 0;
  bool t = digitalRead(PIN_TOUCH) == HIGH;
  uint32_t now = millis();
  if (t && !down) { down = true; t0 = now; longFired = false; }
  else if (t && down && !longFired && now - t0 >= 2000) { longFired = true; taps = 0; return G_LONG; }
  else if (!t && down) { down = false; if (!longFired && now - t0 > 30) { taps++; lastUp = now; } }
  if (!down && taps > 0 && now - lastUp > 350) { Gesture g = taps >= 2 ? G_DOUBLE : G_TAP; taps = 0; return g; }
  return G_NONE;
}

// ---------- storage ----------
void saveCounts() { prefs.putInt("w", water); prefs.putInt("d", dhikr); }

// ---------- time ----------
bool nowLocal(tm &ti) { return synced && getLocalTime(&ti, 5); }
int dayKey(const tm &ti) { return (ti.tm_year + 1900) * 1000 + ti.tm_yday; }

void dayRollover(const tm &ti) {
  int k = dayKey(ti);
  if (prefs.getInt("day", 0) != k) {      // new day: reset counters and yesterday's note
    water = 0; dhikr = 0; onlineNote = "";
    prefs.putInt("day", k); prefs.putString("note", ""); saveCounts();
  }
}

// ---------- OFFLINE buddy ----------
const char *MORNING[] = {"Bismillah. Start the day with a glass of water.", "Good morning! Plan your top 3 things today.", "Fresh start. Stretch for one minute."};
const char *NOON[]    = {"Take a short walk. Your body will thank you.", "Pause, breathe slowly 5 times.", "Eat on time. Skipping meals drains energy."};
const char *EVENING[] = {"Wind down. Dim your screens soon.", "Think of one good thing from today.", "Make dua before the day ends."};
const char *NIGHT[]   = {"Sleep early. Tomorrow needs you rested.", "Put the phone away. Rest well.", "Alhamdulillah for today. Sleep well."};
const char *LOWWATER[]= {"You are low on water. Drink a glass now.", "Water check! Tap after you drink."};
const char *DHIKR[]   = {"Quick dhikr? Tap as you count.", "SubhanAllah, Alhamdulillah, Allahu Akbar."};
const char *GREAT[]   = {"Great job today. Keep going!", "Goals on track. Proud of you."};
#define PICK(a) a[(millis() / 60000 + water + dhikr) % (sizeof(a) / sizeof(a[0]))]

String offlineMessage() {
  tm ti;
  bool have = nowLocal(ti);
  int h = have ? ti.tm_hour : -1;
  if (have && h >= 11 && water < (h - 7) / 2 && water < WATER_GOAL) return PICK(LOWWATER);
  if (water >= WATER_GOAL && dhikr >= 33) return PICK(GREAT);
  if (have && h >= 12 && dhikr == 0) return PICK(DHIKR);
  if (!have) return "Hold touch 2 s to Sync time and get today's AI note.";
  if (h >= 5 && h < 11) return PICK(MORNING);
  if (h >= 11 && h < 17) return PICK(NOON);
  if (h >= 17 && h < 22) return PICK(EVENING);
  return PICK(NIGHT);
}

String pickMessage() {                    // online note wins if we have one for today
  if (onlineNote.length()) return onlineNote;
  return offlineMessage();
}

// ---------- ONLINE buddy ----------
bool fetchOnline(const tm &ti) {
  WiFiClientSecure client;
  client.setInsecure();   // simple; for stronger security pin the API root certificate
  HTTPClient http;
  http.setTimeout(15000);
  if (!http.begin(client, "https://api.anthropic.com/v1/messages")) return false;
  http.addHeader("content-type", "application/json");
  http.addHeader("x-api-key", API_KEY);
  http.addHeader("anthropic-version", "2023-06-01");

  char prompt[200];
  snprintf(prompt, sizeof prompt,
           "Time %02d:%02d. Water %d of %d glasses. Dhikr count %d. Give today's one note for me.",
           ti.tm_hour, ti.tm_min, water, WATER_GOAL, dhikr);

  JsonDocument doc;
  doc["model"] = MODEL;
  doc["max_tokens"] = 60;
  doc["system"] = "You are Khan's warm, practical pocket buddy. Reply with ONE short note, "
                  "under 80 characters, plain text, no emojis, no quotes. Encourage health, "
                  "prayer and good habits based on the numbers.";
  JsonObject m = doc["messages"].add<JsonObject>();
  m["role"] = "user";
  m["content"] = prompt;
  String body; serializeJson(doc, body);

  int code = http.POST(body);
  if (code != 200) { Serial.printf("API error %d\n", code); http.end(); return false; }
  JsonDocument r;
  DeserializationError err = deserializeJson(r, http.getString());
  http.end();
  if (err) return false;
  const char *txt = r["content"][0]["text"];
  if (!txt) return false;
  onlineNote = String(txt);
  onlineNote.trim();
  if (onlineNote.length() > 84) onlineNote = onlineNote.substring(0, 84);
  prefs.putString("note", onlineNote);
  return true;
}

bool syncAll() {
  status = "Wi-Fi...";
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t s = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - s < 15000) delay(200);
  if (WiFi.status() != WL_CONNECTED) { WiFi.mode(WIFI_OFF); status = "No Wi-Fi"; return false; }
  status = "Time...";
  configTime(TZ_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com");
  tm ti;
  if (getLocalTime(&ti, 8000)) { synced = true; dayRollover(ti); }
  bool ai = false;
  if (synced) { status = "Asking AI..."; ai = fetchOnline(ti); }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);                    // save battery
  status = synced ? (ai ? "Synced + AI" : "Synced, AI off") : "Time failed";
  return synced;
}

// ---------- drawing ----------
void drawFace() {
  float p = ((float)water / WATER_GOAL + min(dhikr, 33) / 33.0f) / 2.0f;
  u8g2.drawCircle(12, 12, 11);
  u8g2.drawDisc(8, 9, 1); u8g2.drawDisc(16, 9, 1);
  if (p >= 0.5f)      { u8g2.drawLine(7, 15, 10, 18); u8g2.drawLine(10, 18, 14, 18); u8g2.drawLine(14, 18, 17, 15); }   // smile
  else if (p >= 0.2f) { u8g2.drawLine(8, 17, 16, 17); }                                                                  // neutral
  else                { u8g2.drawLine(7, 18, 10, 15); u8g2.drawLine(10, 15, 14, 15); u8g2.drawLine(14, 15, 17, 18); }   // sad
}

void drawWrapped(const String &s, int x, int y0) {
  u8g2.setFont(u8g2_font_6x10_tf);
  String line = ""; int y = y0, n = 0; int start = 0;
  while (start <= (int)s.length() && n < 4) {
    int sp = s.indexOf(' ', start);
    String w = (sp < 0) ? s.substring(start) : s.substring(start, sp);
    if (line.length() + w.length() + (line.length() ? 1 : 0) > 21) { u8g2.drawStr(x, y, line.c_str()); y += 10; n++; line = w; }
    else line += (line.length() ? " " : "") + w;
    if (sp < 0) break;
    start = sp + 1;
  }
  if (line.length() && n < 4) u8g2.drawStr(x, y, line.c_str());
}

void draw() {
  u8g2.clearBuffer();
  tm ti; char tb[8] = "--:--";
  if (nowLocal(ti)) snprintf(tb, sizeof tb, "%02d:%02d", ti.tm_hour, ti.tm_min);
  if (screen == 0) {
    drawFace();
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(32, 10, tb);
    u8g2.drawStr(80, 10, onlineNote.length() ? "[AI]" : "[local]");
    char c[24]; snprintf(c, sizeof c, "Water %d/%d  Dhikr %d", water, WATER_GOAL, dhikr);
    u8g2.drawStr(32, 22, c);
    u8g2.drawHLine(0, 27, 128);
    drawWrapped(status.length() ? status : shown, 0, 38);
  } else {
    u8g2.setFont(u8g2_font_6x10_tf);
    u8g2.drawStr(0, 10, screen == 1 ? "WATER (glasses)" : "DHIKR");
    u8g2.drawStr(98, 10, tb);
    u8g2.setFont(u8g2_font_logisoso32_tn);
    char n[8]; snprintf(n, sizeof n, "%d", screen == 1 ? water : dhikr);
    u8g2.drawStr(10, 56, n);
    if (screen == 1) { u8g2.setFont(u8g2_font_6x10_tf); char g[10]; snprintf(g, sizeof g, "/ %d", WATER_GOAL); u8g2.drawStr(90, 56, g); }
  }
  u8g2.sendBuffer();
}

// ---------- setup / loop ----------
void setup() {
  pinMode(PIN_BUZZ, OUTPUT); digitalWrite(PIN_BUZZ, LOW);   // LOW = silent
  pinMode(PIN_TOUCH, INPUT_PULLDOWN);
  Serial.begin(115200);
  u8g2.begin();
  prefs.begin("buddy", false);
  water = prefs.getInt("w", 0);
  dhikr = prefs.getInt("d", 0);
  onlineNote = prefs.getString("note", "");
  shown = pickMessage();
  beep(60);
  draw();
}

void loop() {
  Gesture g = readGesture();
  if (g != G_NONE) lastActivity = millis();
  if (g == G_TAP) {
    if (screen == 1) water++; else if (screen == 2) dhikr++; else shown = pickMessage();
    saveCounts(); status = ""; beep(25);
  } else if (g == G_DOUBLE) { screen = (screen + 1) % 3; status = ""; beep(25); }
  else if (g == G_LONG) {
    beep(80); draw(); syncAll(); shown = pickMessage(); beep(120);
  }
  if (millis() - lastPick > 5 * 60000UL) { shown = pickMessage(); lastPick = millis(); status = ""; }   // refresh message every 5 min
  if (millis() - lastDraw > 250 || g != G_NONE) { draw(); lastDraw = millis(); }
  if (g == G_LONG) { delay(1500); status = ""; }
  delay(5);
}
