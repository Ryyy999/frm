#include "core/powerSave.h"
#include <interface.h>
#include "core/display.h"

#define JOY_X 35
#define JOY_Y 34
#define JOY_SW 33
#define JOY_INV_H 0
#define JOY_INV_V 0

// Tuning joystick
#define JOY_ENTER      1400   // jarak dari tengah untuk mulai dihitung
#define JOY_EXIT       800    // masih dianggap ditahan selama di atas ini
#define JOY_DEADZONE   350    // di dalam zona ini titik tengah ikut menyesuaikan
#define JOY_DEBOUNCE   120    // ms arah harus stabil
#define JOY_REPEAT_MS  1000   // ms jeda ulang saat ditahan
#define JOY_BOOT_WAIT  1500   // ms diabaikan setelah boot, lalu kalibrasi

static int joyCenterX = 2048;
static int joyCenterY = 2048;

static int readAvg(int pin) {
    long sum = 0;
    for (int i = 0; i < 16; i++) sum += analogRead(pin);
    return (int)(sum / 16);
}

/***************************************************************************************
** Function name: _setup_gpio()
** Location: main.cpp
** Description:   initial setup for the device
***************************************************************************************/
void _setup_gpio() {
    pinMode(JOY_X, INPUT);
    pinMode(JOY_Y, INPUT);
    pinMode(JOY_SW, INPUT_PULLUP);

    bruceConfig.colorInverted = 0;
    bruceConfigPins.rotation = 0; // portrait mode for Phantom
}

/***************************************************************************************
** Function name: _post_setup_gpio()
** Location: main.cpp
** Description:   second stage gpio setup to make a few functions work
***************************************************************************************/
void _post_setup_gpio() { pinMode(TFT_BL, OUTPUT); }

/***************************************************************************************
** Function name: getBattery()
** location: display.cpp
** Description:   Delivers the battery value from 1-100
***************************************************************************************/
int getBattery() { return 0; }

/*********************************************************************
** Function: setBrightness
** location: settings.cpp
** set brightness value
**********************************************************************/
void _setBrightness(uint8_t brightval) {
    if (brightval > 100) brightval = 100;

    // 0 = backlight mati total (buat sleep / screen off)
    if (brightval == 0) {
        analogWrite(TFT_BL, 0);
        return;
    }

    // 1..100% dipetakan ke duty 25..255 supaya 1% tetap kelihatan
    const uint8_t MIN_DUTY = 25;
    uint8_t duty = MIN_DUTY + ((255 - MIN_DUTY) * brightval) / 100;
    analogWrite(TFT_BL, duty);
}

/*********************************************************************
** Function: InputHandler
** Handles the variables PrevPress, NextPress, SelPress, AnyKeyPress and EscPress
**********************************************************************/
void InputHandler(void) {
    static unsigned long swStart = 0;
    static bool swHeld = false;
    static bool swLongDone = false;
    unsigned long now = millis();

    // SW: tekan pendek = enter, tahan 2 detik = back
    bool sw = (digitalRead(JOY_SW) == LOW);
    if (sw && !swHeld) {
        swHeld = true;
        swStart = now;
        swLongDone = false;
        return;
    }
    if (sw && swHeld) {
        if (!swLongDone && now - swStart >= 2000) {
            swLongDone = true;
            if (!wakeUpScreen()) { AnyKeyPress = true; EscPress = true; }
        }
        return;
    }
    if (!sw && swHeld) {
        swHeld = false;
        if (!swLongDone && now - swStart >= 40) {
            if (!wakeUpScreen()) { AnyKeyPress = true; SelPress = true; }
        }
        return;
    }

    // Tunggu ADC stabil setelah boot, lalu kalibrasi titik tengah sekali
    static bool calibrated = false;
    if (!calibrated) {
        if (now < JOY_BOOT_WAIT) return;
        long sx = 0, sy = 0;
        for (int i = 0; i < 32; i++) {
            sx += analogRead(JOY_X);
            sy += analogRead(JOY_Y);
            delay(2);
        }
        joyCenterX = (int)(sx / 32);
        joyCenterY = (int)(sy / 32);
        calibrated = true;
        return;
    }

    // Joystick: dorong = langsung hitung, ditahan = ulang tiap JOY_REPEAT_MS
    // Arah fisik: 0=netral, 1=kiri(x-), 2=kanan(x+), 3=atas(y-), 4=bawah(y+)
    static int activeDir = 0;
    static int pendingDir = 0;
    static unsigned long pendingT = 0;
    static unsigned long lastMoveT = 0;

    int rx = readAvg(JOY_X);
    int ry = readAvg(JOY_Y);
    int dx = rx - joyCenterX;
    int dy = ry - joyCenterY;
    int ax = abs(dx);
    int ay = abs(dy);

    // Titik tengah ikut menyesuaikan pelan-pelan saat stick diam di tengah
    if (ax < JOY_DEADZONE && ay < JOY_DEADZONE && activeDir == 0) {
        joyCenterX += (rx - joyCenterX) / 16;
        joyCenterY += (ry - joyCenterY) / 16;
    }

    int cand = 0;
    if (activeDir != 0) {
        int s;
        bool dominant;
        switch (activeDir) {
            case 1:  s = -dx; dominant = (ax >= ay); break;
            case 2:  s =  dx; dominant = (ax >= ay); break;
            case 3:  s = -dy; dominant = (ay >  ax); break;
            default: s =  dy; dominant = (ay >  ax); break;
        }
        if (s > JOY_EXIT && dominant) cand = activeDir;
    }
    if (cand == 0) {
        if (ax >= ay) {
            if (dx < -JOY_ENTER)      cand = 1;
            else if (dx > JOY_ENTER)  cand = 2;
        } else {
            if (dy < -JOY_ENTER)      cand = 3;
            else if (dy > JOY_ENTER)  cand = 4;
        }
    }

    // Debounce: arah harus stabil dulu
    if (cand != pendingDir) {
        pendingDir = cand;
        pendingT = now;
    }
    if (now - pendingT < JOY_DEBOUNCE) return;

    if (pendingDir == 0) {
        activeDir = 0;
        return;
    }

    bool fire = false;
    if (pendingDir != activeDir) {
        fire = true;
        activeDir = pendingDir;
        lastMoveT = now;
    } else if (now - lastMoveT >= JOY_REPEAT_MS) {
        fire = true;
        lastMoveT = now;
    }
    if (!fire) return;

    int d = activeDir;
    if (JOY_INV_H) { if (d == 1) d = 2; else if (d == 2) d = 1; }
    if (JOY_INV_V) { if (d == 3) d = 4; else if (d == 4) d = 3; }
    bool left  = (d == 1);
    bool right = (d == 2);
    bool up    = (d == 3);
    bool down  = (d == 4);

    bool inMainMenu = (menuOptionType == MENU_TYPE_MAIN);
    if (!inMainMenu) { bool t = left; left = right; right = t; }
    if (inMainMenu) { up = false; down = false; }

    if (!left && !right && !up && !down) return;

    if (!wakeUpScreen()) {
        AnyKeyPress = true;
        if (left)  PrevPress = true;
        if (right) NextPress = true;
        if (up)    UpPress   = true;
        if (down)  DownPress = true;
    }
}
/*********************************************************************
** Function: powerOff
** location: mykeyboard.cpp
** Turns off the device (or try to)
**********************************************************************/
void powerOff() {}

/*********************************************************************
** Function: checkReboot
** location: mykeyboard.cpp
** Btn logic to turn off the device (name is odd btw)
**********************************************************************/
void checkReboot() {}
