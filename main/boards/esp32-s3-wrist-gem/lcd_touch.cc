#include "config.h"
#include "application.h"
#include "lcd_touch.h"
#include "esp_lcd_touch_cst816s.h"
#include "esp_lvgl_port.h"
#include "esp_lcd_touch.h"
#include "idle_screen.h"

#if DISPLAY_TOUCH_AS_LISTEN_BUTTON
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <driver/i2c_master.h>

#define TOUCH_PRESSED           LV_INDEV_STATE_PRESSED
#define TOUCH_RELEASED          LV_INDEV_STATE_RELEASED

static const char *TAG = "TOUCH";

// ---- TEMP DIAGNOSTIC: I2C bus scan when CST816S init fails ----
// Runs in a background task (never blocks boot). Probes 0x03..0x77 twice
// (t+3s and t+63s) to see whether AXP2101 (0x34) ACKs (bus health) and
// whether CST816S (0x15) ever appears. Remove after diagnosis.
#define I2C_SCAN_DIAGNOSTIC 1

static void i2c_scan_task(void *arg)
{
    i2c_master_bus_handle_t bus = (i2c_master_bus_handle_t)arg;
    ESP_LOGW(TAG, "I2C line state: SDA(GPIO%d)=%d SCL(GPIO%d)=%d (expect 1=idle-high)",
             BOARD_SDA_PIN, gpio_get_level(BOARD_SDA_PIN),
             BOARD_SCL_PIN, gpio_get_level(BOARD_SCL_PIN));
    for (int round = 0; round < 2; round++) {
        if (round > 0) {
            vTaskDelay(pdMS_TO_TICKS(60000));
        }
        ESP_LOGW(TAG, "I2C scan round %d: probing 0x03..0x77 ...", round + 1);
        int ack_count = 0;
        for (uint16_t addr = 0x03; addr <= 0x77; addr++) {
            if (i2c_master_probe(bus, addr, 20) == ESP_OK) {
                ESP_LOGW(TAG, "I2C scan: ACK at 0x%02X", addr);
                ack_count++;
            }
        }
        ESP_LOGW(TAG, "I2C scan round %d done: %d device(s) ACK", round + 1, ack_count);
    }
    vTaskDelete(NULL);
}
// ---- end TEMP DIAGNOSTIC ----
static esp_lcd_touch_handle_t touch_handle;
static lv_indev_t *lvgl_touch_indev = NULL;
static int8_t lcd_touch_status;

void lvgl_touch_cb(lv_indev_t *indev_drv, lv_indev_data_t *data);

void SpiLcdDisplayEx::InitializeTouch(i2c_master_bus_handle_t i2c_bus) {
    
    lcd_touch_status = TOUCH_RELEASED;

    ESP_LOGD(TAG, "Install LCD touch driver");
    esp_lcd_panel_io_handle_t tp_io_handle = NULL;
    // Inline I2C config: the component ESP_LCD_TOUCH_IO_I2C_CST816S_CONFIG()
    // macro uses pre-6.0 designated-initializer order, which trips -Werror on
    // ESP-IDF 6 (esp_lcd_panel_io_i2c_config_t field order changed).
    esp_lcd_panel_io_i2c_config_t tp_io_config = {
        .dev_addr = ESP_LCD_TOUCH_IO_I2C_CST816S_ADDRESS,
        .scl_speed_hz = 100000,
        .control_phase_bytes = 1,
        .dc_bit_offset = 0,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 0,
        .flags = {
            .dc_low_on_data = 0,
            .disable_control_phase = 1,
        },
    };

    // Attach the TOUCH to the I2C bus
    // esp_lcd_new_panel_io_i2c_v2 was removed in ESP-IDF 6; the original
    // esp_lcd_new_panel_io_i2c now takes the i2c_master_bus_handle_t directly.
    if (esp_lcd_new_panel_io_i2c(i2c_bus, &tp_io_config, &tp_io_handle) != ESP_OK) {
        ESP_LOGD(TAG, "Failed");
        return;
    }

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = DISPLAY_WIDTH,
        .y_max = DISPLAY_HEIGHT,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = DISPLAY_TOUCH_INT,
        .levels = {
            .reset = 0,
            .interrupt = 0,
        },
        .flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };

    ESP_LOGI(TAG, "Initialize touch controller");
    if (esp_lcd_touch_new_i2c_cst816s(tp_io_handle, &tp_cfg, &touch_handle) != ESP_OK) {
        ESP_LOGE(TAG, "CST816S init failed");
#if I2C_SCAN_DIAGNOSTIC
        if (xTaskCreate(i2c_scan_task, "i2c_scan", 4096, i2c_bus, 3, NULL) != pdPASS) {
            ESP_LOGE(TAG, "I2C scan task spawn failed");
        }
#endif
        return;
    }
    
    /* Add touch input (for selected screen) */
    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = display_,
        .handle = touch_handle,
    };
    lvgl_touch_indev = lvgl_port_add_touch(&touch_cfg);
    lv_indev_set_read_cb(lvgl_touch_indev, lvgl_touch_cb);  // hook read

    // disable io log
    esp_log_level_set("lcd_panel.io.i2c", ESP_LOG_NONE);
    esp_log_level_set("CST816S", ESP_LOG_NONE);
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
}

#if IDLE_SCREEN_HOOK
void SpiLcdDisplayEx::IdleScrSetupUi() {
    ESP_LOGI(TAG, "IdleScrSetupUi()");

    _lcdScnIdle.ui_scnClock_screen_init(&idle_theme_);
}

void SpiLcdDisplayEx::OnClockTimer() {
    // ui_update() mutates LVGL labels (date/time/weekday). The LVGL render task
    // runs concurrently (and two infinite animations are active on this screen),
    // so every LVGL call must be serialized under the port lock. Short timeout:
    // if the render task is mid-frame, skip this tick — the clock display is
    // minute-granular, so a skipped tick is harmless.
    if (Lock(50)) {
        _lcdScnIdle.ui_update(); // update screen every 1s, called by Application::OnClockTimer()
        Unlock();
    }
}

void SpiLcdDisplayEx::SetTheme(Theme* theme) {
    LcdDisplay::SetTheme(theme);

    _lcdScnIdle.ui_updateTheme(&idle_theme_);
}

void SpiLcdDisplayEx::OnStateChanged() {
    auto& app = Application::GetInstance();
    auto device_state = app.GetDeviceState();
    // This is invoked from whatever task triggers a device-state change. Everything
    // below mutates the LVGL object tree and the animation list (show/hide of the
    // idle screen, lv_anim_start/lv_anim_del for the colon-blink and robot-bob
    // animations), so it MUST be serialized against the LVGL render task under the
    // port lock. An unguarded lv_anim_del() racing lv_timer_handler()'s animation-list
    // walk can corrupt the list and hang the render task. CONFIG_ESP_TASK_WDT_PANIC=y
    // (see config.json) makes the watchdog reboot the device instead of leaving it
    // frozen forever, but serialization is still required to avoid the hang itself.
    if (!Lock(1000)) {
        ESP_LOGW(TAG, "OnStateChanged: display lock timeout, skipping UI update");
        return;
    }
    switch (device_state) {
        case kDeviceStateIdle:
            ESP_LOGI(TAG, "hide xiaozhi");
            if (!lv_obj_has_flag(container_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_add_flag(container_, LV_OBJ_FLAG_HIDDEN);
            }
            // emoji_box_ (assistant robot symbol, screen-centered) is a screen-level
            // sibling of container_, created by SetupUI() AFTER the idle screen, so
            // it draws ON TOP of the idle clock. Hiding container_ alone is not enough
            // — the robot would still sit over the big time label. Hide it too while
            // idle; SetEmotion()/ShowEmotion() re-shows it during chat.
            if (emoji_box_ != nullptr && !lv_obj_has_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
            }
            _lcdScnIdle.ui_showScreen(true);
            break;

        default:
            ESP_LOGI(TAG, "show xiaozhi");
            if (lv_obj_has_flag(container_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_clear_flag(container_, LV_OBJ_FLAG_HIDDEN);
            }
            if (emoji_box_ != nullptr && lv_obj_has_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN)) {
                lv_obj_remove_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
            }
            _lcdScnIdle.ui_showScreen(false);
            break;
    }
    Unlock();
}
#endif // IDLE_SCREEN_HOOK

void SimuOnPressDown() {
    if (lcd_touch_status == TOUCH_PRESSED) {
        return;
    }

    ESP_LOGI(TAG, "PressDown");

    lcd_touch_status = TOUCH_PRESSED;
}

void SimuOnPressUp() {
    if (lcd_touch_status == TOUCH_RELEASED) {
        return;
    }
    ESP_LOGI(TAG, "PressUp");
    auto& app = Application::GetInstance();
    app.ToggleChatState();
    // if (app.GetDeviceState() == kDeviceStateSpeaking) {
    //     app.AbortSpeaking(kAbortReasonNone);
    // }
    lcd_touch_status = TOUCH_RELEASED;
}

// take from 'esp_lvgl_port_touch.c'
typedef struct {
    esp_lcd_touch_handle_t  handle;     /* LCD touch IO handle */
    lv_indev_t              *indev;     /* LVGL input device driver */
} lvgl_port_touch_ctx_t;

void lvgl_touch_cb(lv_indev_t *indev_drv, lv_indev_data_t *data)
{
    assert(indev_drv);
    lvgl_port_touch_ctx_t *touch_ctx = (lvgl_port_touch_ctx_t *)lv_indev_get_driver_data(indev_drv);
    assert(touch_ctx);
    assert(touch_ctx->handle);

    uint16_t touchpad_x[1] = {0};
    uint16_t touchpad_y[1] = {0};
    uint8_t touchpad_cnt = 0;

    /* Read data from touch controller into memory */
    esp_lcd_touch_read_data(touch_ctx->handle);

    /* Read data from touch controller */
    bool touchpad_pressed = esp_lcd_touch_get_coordinates(touch_ctx->handle, touchpad_x, touchpad_y, NULL, &touchpad_cnt, 1);

    if (touchpad_pressed && touchpad_cnt > 0) {
        data->point.x = touchpad_x[0];
        data->point.y = touchpad_y[0];
        data->state = LV_INDEV_STATE_PRESSED;
        SimuOnPressDown();
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
        SimuOnPressUp();
    }
}

#else // DISPLAY_TOUCH_AS_LISTEN_BUTTON ==0
void InitializeTouch() {
}
#endif // DISPLAY_TOUCH_AS_LISTEN_BUTTON