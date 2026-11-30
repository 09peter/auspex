// Auspex firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.75.
// Hardware glue: panel, touch, PMIC, save, power states. The UI lives in ui.cpp.
#ifdef ARDUINO
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Preferences.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_sleep.h>
#include <lvgl.h>
#define XPOWERS_CHIP_AXP2101
#include <XPowersLib.h>

#include "board.h"
#include "ui.h"
#include "version.h"

// ---- power tuning knobs -------------------------------------------------------
static const uint32_t SAVER_AFTER_MS = 30UL * 1000;        // no tap: dim glance screen
static const uint32_t OFF_AFTER_MS = 3UL * 60 * 1000;      // no tap: panel off, CPU light-sleeps, tap wakes
static const uint32_t HARD_OFF_AFTER_MS = 60UL * 60 * 1000;  // no tap: save + full power-off (PWR to turn on)
static const uint32_t BATTERY_EVERY_MS = 30UL * 1000;
static const int CRITICAL_BATTERY = 3;                     // percent: save + power off
static const uint8_t BRIGHT_LEVELS[3] = {80, 150, 220};   // menu LOW / MID / HIGH, CO5300 0..255
static uint8_t bright_active = BRIGHT_LEVELS[2];         // screensaver runs at half of this
static const uint32_t CPU_ACTIVE_MHZ = 160;
static const uint32_t CPU_IDLE_MHZ = 80;
static const uint32_t CPU_ANIM_MHZ = 240;                  // only while the new-round transition plays
static const uint32_t SAVER_SLEEP_MS = 1000;               // light-sleep slice while the screensaver shows
static const uint32_t OFF_SLEEP_MS = 2000;                 // light-sleep slice while the panel is off

// ---- hardware objects ------------------------------------------------------------
static Arduino_DataBus *bus = nullptr;
static Arduino_CO5300 *gfx = nullptr;
static XPowersPMU pmu;
static bool pmu_ok = false;
static Preferences prefs;

enum class Power { Active, Saver, Off };
static Power power = Power::Active;
static bool swallow = false;  // the tap that woke the screen must not also press a button

// ---- touch (CST9217) -----------------------------------------------------------------
static bool touch_reg(uint16_t reg, uint8_t *data, uint8_t len) {
    Wire.beginTransmission((uint8_t)I2C_ADDR_TOUCH);
    Wire.write((uint8_t)(reg >> 8));
    Wire.write((uint8_t)(reg & 0xFF));
    if (Wire.endTransmission(true) != 0) return false;
    delayMicroseconds(500);
    if (Wire.requestFrom((uint8_t)I2C_ADDR_TOUCH, len) < len) return false;
    for (uint8_t i = 0; i < len; i++) data[i] = Wire.read();
    return true;
}

static bool touch_point(uint16_t *x, uint16_t *y) {
    uint8_t d[10];
    if (!touch_reg(0xD000, d, sizeof d) || d[6] != 0xAB) return false;
    if ((d[5] & 0x7F) == 0 || (d[0] & 0x0F) != 0x06) return false;
    uint16_t tx = ((uint16_t)d[1] << 4) | (d[3] >> 4);
    uint16_t ty = ((uint16_t)d[2] << 4) | (d[3] & 0x0F);
    if (tx > SCREEN_W - 1) tx = SCREEN_W - 1;
    if (ty > SCREEN_H - 1) ty = SCREEN_H - 1;
    if (TP_MIRROR_X) tx = SCREEN_W - 1 - tx;
    if (TP_MIRROR_Y) ty = SCREEN_H - 1 - ty;
    *x = tx;
    *y = ty;
    return true;
}

static void touch_begin() {
    pinMode(PIN_TP_RST, OUTPUT);
    digitalWrite(PIN_TP_RST, LOW);
    delay(10);
    digitalWrite(PIN_TP_RST, HIGH);
    delay(50);
    pinMode(PIN_TP_INT, INPUT_PULLUP);
}

// ---- LVGL glue ----------------------------------------------------------------------------
static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
    gfx->draw16bitRGBBitmap(a->x1, a->y1, (uint16_t *)px, lv_area_get_width(a), lv_area_get_height(a));
    lv_disp_flush_ready(drv);
}

static void rounder_cb(lv_disp_drv_t *, lv_area_t *a) {  // CO5300 wants even start, odd end
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

static void read_cb(lv_indev_drv_t *, lv_indev_data_t *data) {
    uint16_t x, y;
    bool down = power == Power::Active && touch_point(&x, &y);
    if (swallow) {
        if (!down) swallow = false;
        down = false;
    }
    data->state = down ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
    if (down) {
        data->point.x = x;
        data->point.y = y;
    }
}

static void lvgl_begin() {
    lv_init();
    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t disp_drv;
    static lv_indev_drv_t indev_drv;
    const size_t lines = 40, px = (size_t)SCREEN_W * lines;
    lv_color_t *b1 = (lv_color_t *)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    lv_color_t *b2 = (lv_color_t *)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    lv_disp_draw_buf_init(&draw_buf, b1, b2, px);
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = SCREEN_W;
    disp_drv.ver_res = SCREEN_H;
    disp_drv.flush_cb = flush_cb;
    disp_drv.rounder_cb = rounder_cb;
    disp_drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&disp_drv);
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = read_cb;
    lv_indev_drv_register(&indev_drv);
}

// ---- PMIC ------------------------------------------------------------------------------------
static void pmu_begin() {
    pmu_ok = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, PIN_I2C_SDA, PIN_I2C_SCL);
    if (!pmu_ok) {
        Serial.println("[pmu] AXP2101 not found");
        return;
    }
    pmu.enableBattDetection();
    pmu.enableBattVoltageMeasure();
    pmu.setPowerKeyPressOffTime(XPOWERS_POWEROFF_4S);  // hold PWR 4 s: hardware off, always works
    pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
    pmu.clearIrqStatus();
}

static bool pwr_pressed() {
    if (!pmu_ok) return false;
    int st = pmu.readRegister(XPOWERS_AXP2101_INTSTS2);  // read raw: a failed read must not look like a press
    if (st < 0 || !(st & (XPOWERS_AXP2101_PKEY_SHORT_IRQ >> 8))) return false;
    pmu.clearIrqStatus();
    return true;
}

static bool usb_present() { return pmu_ok ? pmu.isVbusIn() : true; }

static void power_off() {
    Serial.println("[pwr] power off");
    Serial.flush();
    if (gfx) gfx->displayOff();
    if (pmu_ok) pmu.shutdown();
}

// ---- new-round transition hooks --------------------------------------------------------------------
static void anim_blit(int x, int y, int w, int h, const uint16_t *px) {
    gfx->draw16bitRGBBitmap(x, y, (uint16_t *)px, w, h);
}
static void *anim_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static uint32_t anim_clock() { return millis(); }
static void anim_begin() { setCpuFrequencyMhz(CPU_ANIM_MHZ); }
static void anim_end(int frames, uint32_t ms) {
    setCpuFrequencyMhz(CPU_ACTIVE_MHZ);
    Serial.printf("[wipe] %d frames in %u ms (%.0f fps)\n", frames, (unsigned)ms, ms ? frames * 1000.0f / ms : 0.0f);
}

// ---- save ------------------------------------------------------------------------------------
static void save(const uint8_t *data, size_t len) { prefs.putBytes("game", data, len); }

static void settings_changed(const UiSettings &s) {
    bright_active = BRIGHT_LEVELS[s.brightness];
    if (gfx && power == Power::Active) gfx->setBrightness(bright_active);
    prefs.putBytes("settings", &s, sizeof s);
}

// ---- power states --------------------------------------------------------------------------------
static void set_power(Power p) {
    if (p == power) return;
    if (p == Power::Active) {
        setCpuFrequencyMhz(CPU_ACTIVE_MHZ);
        if (power == Power::Off) gfx->displayOn();
        gfx->setBrightness(bright_active);
        ui_screensaver(false);
        swallow = true;
        lv_disp_trig_activity(nullptr);
    } else if (p == Power::Saver) {
        ui_screensaver(true);
        gfx->setBrightness(bright_active / 2);
        setCpuFrequencyMhz(CPU_IDLE_MHZ);
    } else {
        gfx->setBrightness(0);
        gfx->displayOff();
        setCpuFrequencyMhz(CPU_IDLE_MHZ);
    }
    power = p;
}

static void light_sleep(uint32_t ms) {
    esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
    gpio_wakeup_enable((gpio_num_t)PIN_TP_INT, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_light_sleep_start();
    gpio_wakeup_disable((gpio_num_t)PIN_TP_INT);
}

void setup() {
    Serial.begin(115200);
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
    pmu_begin();
    Wire.beginTransmission(I2C_ADDR_IMU);  // IMU unused: make sure its sensors are off
    Wire.write(0x08);
    Wire.write(0x00);
    Wire.endTransmission();
    touch_begin();

    bus = new Arduino_ESP32QSPI(PIN_LCD_CS, PIN_LCD_SCLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3);
    gfx = new Arduino_CO5300(bus, PIN_LCD_RST, 0, SCREEN_W, SCREEN_H, LCD_COL_OFFSET, LCD_ROW_OFFSET, 0, 0);
    if (!gfx->begin(LCD_QSPI_HZ)) Serial.println("[lcd] begin failed");
    gfx->fillScreen(RGB565_BLACK);
    setCpuFrequencyMhz(CPU_ACTIVE_MHZ);

    lvgl_begin();
    prefs.begin("auspex", false);
    uint8_t saved[Game::SAVE_SIZE] = {0};
    size_t n = prefs.getBytes("game", saved, sizeof saved);
    UiPlatform plat = {anim_blit, anim_alloc, anim_clock, anim_begin, anim_end};
    ui_set_platform(plat);
    UiSettings st = UI_SETTINGS_DEFAULT;
    prefs.getBytes("settings", &st, sizeof st);
    bright_active = BRIGHT_LEVELS[st.brightness < 3 ? st.brightness : 2];
    gfx->setBrightness(bright_active);
    ui_init(n ? saved : nullptr, n, save, st, settings_changed);   // validates st
    Serial.println("[auspex] v" AUSPEX_VERSION " ready");
}

void loop() {
    static uint32_t next_battery = 0;
    uint32_t now = millis();

    if (now >= next_battery) {
        next_battery = now + BATTERY_EVERY_MS;
        if (pmu_ok && pmu.isBatteryConnect()) {
            int pct = pmu.getBatteryPercent();
            bool chg = pmu.isCharging();
            ui_set_battery(pct, chg);
            // gauge can read low right after boot: also require a low cell voltage and some uptime
            if (now > 60000 && pct >= 0 && pct <= CRITICAL_BATTERY && pmu.getBattVoltage() < 3400 && !usb_present())
                power_off();
        }
    }

    bool pwr = pwr_pressed();
    uint32_t idle = lv_disp_get_inactive_time(nullptr);

    if (power == Power::Active) {
        if (pwr) set_power(Power::Off);  // PWR short press: screen off now
        else if (idle >= SAVER_AFTER_MS) set_power(Power::Saver);
        lv_timer_handler();
        ui_tick(millis());
        delay(5);
        return;
    }

    // Saver / Off: a tap or PWR wakes; otherwise count down and sleep in slices.
    uint16_t x, y;
    if (pwr || digitalRead(PIN_TP_INT) == LOW || touch_point(&x, &y)) {
        set_power(Power::Active);
        lv_timer_handler();
        return;
    }
    if (idle >= HARD_OFF_AFTER_MS && !usb_present()) {
        power_off();
        return;
    }
    if (power == Power::Saver && idle >= OFF_AFTER_MS) set_power(Power::Off);
    if (power == Power::Saver) {
        ui_tick(millis());
        lv_timer_handler();
    }
    uint32_t slice = power == Power::Saver ? SAVER_SLEEP_MS : OFF_SLEEP_MS;
    if (usb_present()) delay(50);  // light sleep would drop the USB serial port; keep it simple on cable power
    else light_sleep(slice);
}
#endif  // ARDUINO
