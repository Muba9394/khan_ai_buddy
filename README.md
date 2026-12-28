# Khan's AI Buddy

A DIY desk gadget on an **ESP32-C3 SuperMini** with a 0.96" OLED, one touch pad and a buzzer. Written in Arduino C++ with PlatformIO.

## Features
- Prayer times (online + offline calculation), alerts 10 min before and at the time, prayer log and streak
- Clock, weather, news, Gemini AI notes, world clock, moon, countdowns
- Phone commands through [ntfy](https://ntfy.sh): `ask:`, `tr:`, `loc:`, `alarm: 6:30`, `timer: 10`, `remind: 15:30 text`, `lock: on`, `water: off`
- Touch pattern lock (notification text hidden while locked), internet watchdog, water / eye-rest / stand-up reminders, rain alert
- Games and tools: Tasbeeh, Pomodoro, stopwatch, flappy, dice, coin, 8-ball
- Wireless (OTA) updates

## Hardware
OLED SSD1306 (SDA GPIO8, SCL GPIO9), touch input GPIO3, active buzzer GPIO10, LiPo + TP4056 + slide switch.

## Setup
1. Install VS Code + PlatformIO.
2. Copy `src/secrets.example.h` to `src/secrets.h` and fill it in.
3. Upload over USB: environment `welcome`.
4. Optional OTA: define `OTA_PASS` in `secrets.h`, create `platformio_local.ini` with the same password (see `platformio.ini`), then run `pio run -e welcome_ota -t upload --upload-port <buddy IP>`.

## Security
`src/secrets.h` and `platformio_local.ini` are git-ignored. Use new API keys with low limits and never commit passwords.
