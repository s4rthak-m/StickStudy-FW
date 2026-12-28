#include "pomodoro_app.h"
#include "hal.h"
#include "ui.h"

static const uint32_t ACTIVE_SCREEN_SLEEP_MS = 4000; // Auto-sleep screen after 4s while running

// Put screen & CPU into low-power sleep while timer/stopwatch keeps running in RAM
static void enterTimerScreenSleep(bool& screenAsleep) {
    if (screenAsleep) return;
    screenAsleep = true;
    gfx->fillScreen(COL_BLACK);
    halSetBrightness(0);
    setCpuFrequencyMhz(80);
}

// Wake screen cleanly without altering running timer state
static void wakeTimerScreen(bool& screenAsleep, uint32_t& lastInputMs, bool& redraw) {
    if (!screenAsleep) return;
    setCpuFrequencyMhz(240);
    halSetBrightness(cfg.brightness);
    screenAsleep = false;
    lastInputMs = millis();
    halResetIdleTimer();
    redraw = true;
}

// Poll ONLY the OK button (Btn A) while screen is asleep.
// Consumes the wake press so the timer/Pomodoro/stopwatch does NOT stop or pause.
static bool pollWakeButtonOnly() {
    if (digitalRead(PIN_BTN_A) == LOW) {
        delay(30);
        if (digitalRead(PIN_BTN_A) == LOW) {
            while (digitalRead(PIN_BTN_A) == LOW) delay(10);
            delay(25);
            return true;
        }
    }
    return false;
}

static void playDoneChime() {
    for (int i = 0; i < 3; i++) {
        halBeep(1900, 90);
        delay(70);
        halBeep(2300, 120);
        delay(140);
    }
}

// =============================================================================
// 1. Pomodoro Focus / Break Sprint Timer
// =============================================================================
static void runPomodoroMode() {
    static const uint8_t FOCUS_OPTS[4] = { 10, 15, 25, 45 };
    static const uint8_t BREAK_OPTS[3] = { 3, 5, 10 };

    bool isFocus = true;
    bool running = false;
    bool screenAsleep = false;
    uint32_t totalMs = (uint32_t)cfg.pomFocusMin * 60000UL;
    uint32_t remMs = totalMs;
    uint32_t endMs = 0;
    uint32_t lastInputMs = millis();
    uint32_t lastDrawMs = 0;
    bool redraw = true;

    while (true) {
        uint32_t now = millis();

        if (running) {
            if ((int32_t)(endMs - now) <= 0) {
                remMs = 0;
                running = false;
                g_sleepInhibit = false;
                wakeTimerScreen(screenAsleep, lastInputMs, redraw);
                playDoneChime();

                uiDrawMessage(isFocus ? "Focus Done!" : "Break Done!",
                              isFocus ? "Time for a short break" : "Ready for next focus",
                              "A:Switch  C:Exit", COL_GREEN);

                isFocus = !isFocus;
                totalMs = (uint32_t)(isFocus ? cfg.pomFocusMin : cfg.pomBreakMin) * 60000UL;
                remMs = totalMs;
                delay(1400);
                lastInputMs = millis();
                redraw = true;
            } else {
                remMs = endMs - now;
            }
        }

        // Auto-sleep display after 4s while running; timer keeps counting
        if (running && !screenAsleep && (now - lastInputMs) >= ACTIVE_SCREEN_SLEEP_MS) {
            enterTimerScreenSleep(screenAsleep);
        }

        if (screenAsleep) {
            if (pollWakeButtonOnly()) {
                wakeTimerScreen(screenAsleep, lastInputMs, redraw);
            }
            delay(40);
            continue;
        }

        if (redraw || (running && (now - lastDrawMs) >= 250)) {
            redraw = false;
            lastDrawMs = now;

            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            uint16_t sec    = uiSecondary();

            gfx->fillScreen(bgMain);
            uiDrawHeader(isFocus ? "Pomodoro: Focus" : "Pomodoro: Break");

            uint32_t totalSec = (remMs + 999) / 1000;
            uint32_t mm = totalSec / 60;
            uint32_t ss = totalSec % 60;

            char tb[12];
            snprintf(tb, sizeof(tb), "%02lu:%02lu", (unsigned long)mm, (unsigned long)ss);
            gfx->setTextSize(3);
            gfx->setTextColor(running ? (isFocus ? prim : COL_GREEN) : COL_YELLOW, bgMain);
            gfx->setCursor(35, 18);
            gfx->print(tb);

            // Progress bar
            gfx->drawRect(10, 46, 140, 8, sec);
            if (totalMs > 0) {
                uint32_t doneMs = (totalMs > remMs) ? (totalMs - remMs) : 0;
                int fillW = (int)((doneMs * 136UL) / totalMs);
                if (fillW > 136) fillW = 136;
                if (fillW > 0) gfx->fillRect(12, 48, fillW, 4, isFocus ? prim : COL_GREEN);
            }

            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(10, 58);
            if (running) {
                gfx->printf("Running... (Sleep %lus)",
                    (unsigned long)((ACTIVE_SCREEN_SLEEP_MS - min(now - lastInputMs, ACTIVE_SCREEN_SLEEP_MS)) / 1000 + 1));
            } else {
                gfx->printf("F:%um B:%um  (Paused)", cfg.pomFocusMin, cfg.pomBreakMin);
            }

            uiDrawFooter(running ? "A:Pause B:Rst H-C:Ex" : "A:Start B:Min C:Mode");
        }

        BtnEvent ev = halPollButtons();
        if (ev != BTN_NONE) lastInputMs = millis();

        if (ev == BTN_C_LONG) {
            g_sleepInhibit = false;
            return;
        } else if (ev == BTN_A_SHORT) {
            if (!running) {
                running = true;
                g_sleepInhibit = true;
                endMs = millis() + remMs;
                halBeep(1800, 20);
            } else {
                running = false;
                g_sleepInhibit = false;
                halBeep(1100, 20);
            }
            redraw = true;
        } else if (ev == BTN_B_SHORT) {
            if (running) {
                running = false;
                g_sleepInhibit = false;
                remMs = totalMs;
                halBeep(1300, 15);
            } else {
                if (isFocus) {
                    int n = 0;
                    for (int k = 0; k < 4; k++) if (FOCUS_OPTS[k] == cfg.pomFocusMin) { n = (k + 1) % 4; break; }
                    cfg.pomFocusMin = FOCUS_OPTS[n];
                    totalMs = (uint32_t)cfg.pomFocusMin * 60000UL;
                } else {
                    int n = 0;
                    for (int k = 0; k < 3; k++) if (BREAK_OPTS[k] == cfg.pomBreakMin) { n = (k + 1) % 3; break; }
                    cfg.pomBreakMin = BREAK_OPTS[n];
                    totalMs = (uint32_t)cfg.pomBreakMin * 60000UL;
                }
                remMs = totalMs;
                settingsSave();
                halBeep(1500, 12);
            }
            redraw = true;
        } else if (ev == BTN_C_SHORT && !running) {
            isFocus = !isFocus;
            totalMs = (uint32_t)(isFocus ? cfg.pomFocusMin : cfg.pomBreakMin) * 60000UL;
            remMs = totalMs;
            halBeep(1400, 12);
            redraw = true;
        }

        if (!running) halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// 2. Custom Countdown Timer
// =============================================================================
static void runCountdownTimerMode() {
    uint32_t setSec = 300; // Default 05:00
    uint32_t remMs = setSec * 1000UL;
    uint32_t endMs = 0;
    bool running = false;
    bool screenAsleep = false;
    uint32_t lastInputMs = millis();
    uint32_t lastDrawMs = 0;
    bool redraw = true;

    while (true) {
        uint32_t now = millis();

        if (running) {
            if ((int32_t)(endMs - now) <= 0) {
                remMs = 0;
                running = false;
                g_sleepInhibit = false;
                wakeTimerScreen(screenAsleep, lastInputMs, redraw);
                playDoneChime();
                uiDrawMessage("Timer Done!", "Countdown finished!", "Press any button", COL_GREEN);
                while (halPollButtons() == BTN_NONE) delay(20);
                remMs = setSec * 1000UL;
                lastInputMs = millis();
                redraw = true;
            } else {
                remMs = endMs - now;
            }
        }

        if (running && !screenAsleep && (now - lastInputMs) >= ACTIVE_SCREEN_SLEEP_MS) {
            enterTimerScreenSleep(screenAsleep);
        }

        if (screenAsleep) {
            if (pollWakeButtonOnly()) {
                wakeTimerScreen(screenAsleep, lastInputMs, redraw);
            }
            delay(40);
            continue;
        }

        if (redraw || (running && (now - lastDrawMs) >= 200)) {
            redraw = false;
            lastDrawMs = now;

            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();
            uint16_t sec    = uiSecondary();

            gfx->fillScreen(bgMain);
            uiDrawHeader("Countdown Timer");

            uint32_t totalSec = (remMs + 999) / 1000;
            uint32_t hh = totalSec / 3600;
            uint32_t mm = (totalSec % 3600) / 60;
            uint32_t ss = totalSec % 60;

            char tb[16];
            if (hh > 0) {
                snprintf(tb, sizeof(tb), "%lu:%02lu:%02lu", (unsigned long)hh, (unsigned long)mm, (unsigned long)ss);
                gfx->setTextSize(2);
                gfx->setCursor(26, 22);
            } else {
                snprintf(tb, sizeof(tb), "%02lu:%02lu", (unsigned long)mm, (unsigned long)ss);
                gfx->setTextSize(3);
                gfx->setCursor(35, 18);
            }
            gfx->setTextColor(running ? prim : COL_YELLOW, bgMain);
            gfx->print(tb);

            gfx->drawRect(10, 46, 140, 8, sec);
            uint32_t fullMs = setSec * 1000UL;
            if (fullMs > 0) {
                int fillW = (int)((remMs * 136UL) / fullMs);
                if (fillW > 136) fillW = 136;
                if (fillW > 0) gfx->fillRect(12, 48, fillW, 4, prim);
            }

            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(10, 58);
            if (running) {
                gfx->print("Auto-sleep in 4s (OK:Wake)");
            } else {
                gfx->print("B:+1m H-B:+10s C:-1m");
            }

            uiDrawFooter(running ? "A:Pause B:Rst H-C:Ex" : "A:Start B:+1m H-C:Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev != BTN_NONE) lastInputMs = millis();

        if (ev == BTN_C_LONG) {
            g_sleepInhibit = false;
            return;
        } else if (ev == BTN_A_SHORT) {
            if (!running) {
                if (remMs == 0) remMs = setSec * 1000UL;
                if (remMs > 0) {
                    running = true;
                    g_sleepInhibit = true;
                    endMs = millis() + remMs;
                    halBeep(1800, 20);
                }
            } else {
                running = false;
                g_sleepInhibit = false;
                halBeep(1100, 20);
            }
            redraw = true;
        } else if (ev == BTN_B_SHORT) {
            if (running) {
                running = false;
                g_sleepInhibit = false;
                remMs = setSec * 1000UL;
                halBeep(1300, 15);
            } else {
                if (setSec < 10800) setSec += 60;
                remMs = setSec * 1000UL;
                halBeep(1500, 10);
            }
            redraw = true;
        } else if (ev == BTN_B_LONG && !running) {
            if (setSec < 10800) setSec += 10;
            remMs = setSec * 1000UL;
            halBeep(1650, 10);
            redraw = true;
        } else if (ev == BTN_C_SHORT && !running) {
            if (setSec > 60) setSec -= 60;
            else if (setSec > 10) setSec -= 10;
            remMs = setSec * 1000UL;
            halBeep(1200, 10);
            redraw = true;
        }

        if (!running) halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// 3. Precision Stopwatch (with Lap Memory + 4s Auto-Sleep)
// =============================================================================
static void runStopwatchMode() {
    bool running = false;
    bool screenAsleep = false;
    uint32_t startMs = 0;
    uint32_t elapsedMs = 0;
    uint32_t lastLapMs = 0;
    uint8_t lapCount = 0;
    uint32_t lastInputMs = millis();
    uint32_t lastDrawMs = 0;
    bool redraw = true;

    while (true) {
        uint32_t now = millis();
        uint32_t shownMs = running ? (elapsedMs + (now - startMs)) : elapsedMs;

        if (running && !screenAsleep && (now - lastInputMs) >= ACTIVE_SCREEN_SLEEP_MS) {
            enterTimerScreenSleep(screenAsleep);
        }

        if (screenAsleep) {
            if (pollWakeButtonOnly()) {
                wakeTimerScreen(screenAsleep, lastInputMs, redraw);
            }
            delay(40);
            continue;
        }

        if (redraw || (running && (now - lastDrawMs) >= 60)) {
            redraw = false;
            lastDrawMs = now;

            uint16_t bgMain = uiBg();
            uint16_t prim   = uiPrimary();

            gfx->fillScreen(bgMain);
            uiDrawHeader("Stopwatch");

            uint32_t hh = shownMs / 3600000UL;
            uint32_t mm = (shownMs / 60000UL) % 60UL;
            uint32_t ss = (shownMs / 1000UL) % 60UL;
            uint32_t cs = (shownMs % 1000UL) / 10UL;

            char tb[16];
            if (hh > 0) {
                snprintf(tb, sizeof(tb), "%02lu:%02lu:%02lu", (unsigned long)hh, (unsigned long)mm, (unsigned long)ss);
            } else {
                snprintf(tb, sizeof(tb), "%02lu:%02lu.%02lu", (unsigned long)mm, (unsigned long)ss, (unsigned long)cs);
            }

            gfx->setTextSize(2);
            gfx->setTextColor(running ? prim : COL_YELLOW, bgMain);
            gfx->setCursor(16, 22);
            gfx->print(tb);

            gfx->setTextSize(1);
            gfx->setTextColor(COL_GRAY, bgMain);
            gfx->setCursor(14, 46);
            if (lapCount > 0) {
                uint32_t lm = (lastLapMs / 60000UL) % 60UL;
                uint32_t ls = (lastLapMs / 1000UL) % 60UL;
                uint32_t lc = (lastLapMs % 1000UL) / 10UL;
                gfx->printf("Lap #%u: %02lu:%02lu.%02lu", lapCount, (unsigned long)lm, (unsigned long)ls, (unsigned long)lc);
            } else {
                gfx->print(running ? "Sleeps in 4s (OK:Wake)" : "Press A to Start");
            }

            uiDrawFooter(running ? "A:Pause B:Lap H-C:Ex" : "A:Start B:Zero H-C:Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev != BTN_NONE) lastInputMs = millis();

        if (ev == BTN_C_LONG) {
            g_sleepInhibit = false;
            return;
        } else if (ev == BTN_A_SHORT) {
            if (!running) {
                running = true;
                g_sleepInhibit = true;
                startMs = millis();
                halBeep(1800, 20);
            } else {
                elapsedMs += (millis() - startMs);
                running = false;
                g_sleepInhibit = false;
                halBeep(1100, 20);
            }
            redraw = true;
        } else if (ev == BTN_B_SHORT) {
            if (running) {
                lastLapMs = elapsedMs + (millis() - startMs);
                lapCount++;
                halBeep(1600, 15);
            } else {
                elapsedMs = 0;
                lastLapMs = 0;
                lapCount = 0;
                halBeep(1300, 15);
            }
            redraw = true;
        }

        if (!running) halCheckIdleAndSleep();
        delay(12);
    }
}

// =============================================================================
// Main Entry: Pomodoro / Timer / Stopwatch Picker
// =============================================================================
void appPomodoroRun() {
    int sel = 0;
    const int COUNT = 3;
    bool redraw = true;

    while (true) {
        if (redraw) {
            redraw = false;
            uint16_t bgMain = uiBg();
            uint16_t cBg    = uiCardBg();
            uint16_t prim   = uiPrimary();

            gfx->fillScreen(bgMain);
            uiDrawHeader("Timers & Focus");

            char pTitle[26];
            snprintf(pTitle, sizeof(pTitle), "1. Pomodoro (%u/%um)", cfg.pomFocusMin, cfg.pomBreakMin);

            const char* titles[3] = {
                pTitle,
                "2. Countdown Timer",
                "3. Stopwatch"
            };
            const char* subs[3] = {
                "Focus/Break + 4s Sleep",
                "Custom Min/Sec + Sleep",
                "Count-Up & Lap + Sleep"
            };

            for (int i = 0; i < COUNT; i++) {
                int y = BODY_Y + 2 + i * 19;
                bool act = (i == sel);
                uint16_t bg = act ? prim : cBg;
                uint16_t fg = act ? uiContrastOn(bg) : uiText();
                gfx->fillRoundRect(4, y, SCREEN_W - 8, 17, 3, bg);
                gfx->setTextSize(1);
                gfx->setTextColor(fg, bg);
                gfx->setCursor(8, y + 2);
                gfx->print(titles[i]);
                gfx->setTextColor(act ? fg : COL_GRAY, bg);
                gfx->setCursor(14, y + 10);
                gfx->print(subs[i]);
            }

            uiDrawFooter("A:Open  B:Dn  H-C:Ex");
        }

        BtnEvent ev = halPollButtons();
        if (ev == BTN_B_SHORT) {
            sel = (sel + 1) % COUNT;
            redraw = true;
        } else if (ev == BTN_C_SHORT) {
            sel = (sel + COUNT - 1) % COUNT;
            redraw = true;
        } else if (ev == BTN_C_LONG) {
            return;
        } else if (ev == BTN_A_SHORT) {
            halBeep(1500, 18);
            if (sel == 0)      runPomodoroMode();
            else if (sel == 1) runCountdownTimerMode();
            else               runStopwatchMode();
            setCpuFrequencyMhz(240);
            halSetBrightness(cfg.brightness);
            g_sleepInhibit = false;
            redraw = true;
        }

        halCheckIdleAndSleep();
        delay(12);
    }
}
