# Khan's AI Buddy: ESP32-C3 desk gadget with prayer times, Gemini AI, OLED and phone control

**A pocket-size DIY desk companion built on the ESP32-C3 SuperMini.** It shows prayer times (even offline), clock, weather, news and Gemini AI answers on a 0.96" OLED, rings alarms and timers, and takes commands from your phone through ntfy. Arduino C++ / PlatformIO. Open source, about the price of a few snacks.

![ESP32-C3](https://img.shields.io/badge/ESP32--C3-SuperMini-blue) ![PlatformIO](https://img.shields.io/badge/PlatformIO-Arduino-orange) ![Gemini](https://img.shields.io/badge/Google-Gemini%20AI-4285F4) ![OTA](https://img.shields.io/badge/OTA-wireless%20updates-green)

> Keywords: ESP32-C3 project, ESP32 OLED desk clock, prayer times ESP32, Islamic prayer time reminder, Gemini AI on ESP32, ntfy phone commands, PlatformIO, SSD1306, U8g2, DIY IoT gadget, ESP32 OTA update.

## Contents
[Features](#features) · [Phone dashboard](#phone-dashboard) · [Phone commands](#phone-commands) · [Hardware](#hardware) · [Wiring](#wiring) · [Quick start](#quick-start) · [Wireless updates](#wireless-ota-updates) · [Security](#security) · [FAQ](#faq)

## Features
- **Prayer times:** online, plus an offline calculation that works with no internet. Alerts 10 minutes before and at the time, prayer log and streak.
- **Clock and info:** weather, news headlines, world clock, moon phase, countdowns.
- **Gemini AI:** ask a question from your phone and read the short answer on the OLED. Automatic retry on the next model if one is busy.
- **Alarms, timers, reminders:** loud buzzer ringing screen, touch to stop.
- **Smart reminders:** water and eye-rest breaks, rain alert, morning summary, internet watchdog ("NO INTERNET" alert).
- **Privacy:** touch-pattern lock hides notification text while locked.
- **Animated face** with moods (happy, love, sleepy, calm, sad, hot, angry when the internet is down, and a wink).
- **Small games and tools:** Tasbeeh counter, Pomodoro, stopwatch, flappy, dice, coin, 8-ball.
- **Wireless (OTA) updates** after the first USB upload.

## Phone dashboard
A simple web page to control the Buddy from your phone: timers, alarms, lock, water reminders, messages and location.

![Dashboard](docs/dashboard.png)

Open `docs/index.html` from GitHub Pages (Settings, Pages, branch `main`, folder `/docs`). Your ntfy topic is typed into the page and stays in **your browser only**; it is never stored in this repository.

## Phone commands
Send these as a message to your private [ntfy](https://ntfy.sh) topic:

| Message | What it does |
|---|---|
| `ask: why is the sky blue` | Gemini answer on the OLED |
| `tr: hello` | Translate |
| `alarm: 6:30` or `alarm: 6:30 daily` | Set an alarm (max 4) |
| `timer: 10` / `timer: off` | Timer in minutes |
| `remind: 15:30 text` | Reminder with text |
| `alarm: off` | Clear all alarms and timer |
| `lock: on` / `lock: off` | Touch-pattern lock |
| `water: on` / `water: off` | Water and eye-rest reminders |
| `loc: 13.08, 80.27, Chennai` | Set location for weather and prayer times |
| any other text | Shown as a notification on the OLED |

## Hardware
| Part | Notes |
|---|---|
| ESP32-C3 SuperMini | main board |
| 0.96" OLED SSD1306 (I2C) | SDA GPIO8, SCL GPIO9 |
| Touch input | GPIO3 |
| Active buzzer | GPIO10 |
| LiPo battery + TP4056 charger + slide switch | portable power |

## Wiring
![Pin connections](docs/pins.png)

Connect the battery **last** (switch OFF), and unplug it while flashing over USB.

## Quick start
1. Install VS Code and the PlatformIO extension.
2. Copy `src/secrets.example.h` to `src/secrets.h` and fill in your Wi-Fi, ntfy topic and optional Gemini key.
3. Upload over USB with the `welcome` environment.
4. Install the ntfy app on your phone and subscribe to your topic.

## Wireless (OTA) updates
Define `OTA_PASS` in `secrets.h`, create `platformio_local.ini` with the same password (see `platformio.ini`), then:

```
pio run -e welcome_ota -t upload --upload-port <buddy IP>
```

## Security
- `src/secrets.h` and `platformio_local.ini` are git-ignored. Never commit passwords or API keys.
- Use a **new** Gemini key with a low limit, and a long random ntfy topic.
- Notification text passes through ntfy.sh. Do not forward banking or OTP apps.

## FAQ
**Does it work without internet?** The clock keeps running and prayer times are calculated offline. News, weather and AI need Wi-Fi.

**Why a phone hotspot?** The Buddy joins the 2.4 GHz hotspot of your phone, so it works anywhere.

**Why is there no RTC?** The ESP32 keeps time while powered and restores the last saved time after a reboot. A DS3231 module is a possible upgrade.

## Contributing
Issues and pull requests are welcome. If you build one, share a photo.
