#ifndef _LCD_TOUCH_H

#include <lvgl.h>
#include "lcd_display.h"
#include "idle_screen.h"

// SPI LCD 触摸屏
class SpiLcdDisplayEx : public SpiLcdDisplay {
public:
    SpiLcdDisplayEx(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                  int width, int height, int offset_x, int offset_y,
                  bool mirror_x, bool mirror_y, bool swap_xy) :
                  SpiLcdDisplay(panel_io, panel,
                  width, height, offset_x, offset_y,
                  mirror_x, mirror_y, swap_xy) {
        // xiaozhi 2.6.x creates UI widgets (status_bar_, container_, ...)
        // lazily in SetupUI(), which Application::Initialize() calls AFTER
        // the board constructor. Never touch LVGL objects here; only init
        // the plain-struct idle theme.
        idle_theme_.background = lv_color_white();
        idle_theme_.text = lv_color_black();
        idle_theme_.chat_background = lv_color_hex(0xE0E0E0);
        idle_theme_.user_bubble = lv_color_hex(0x95EC69);
        idle_theme_.assistant_bubble = lv_color_white();
        idle_theme_.system_bubble = lv_color_hex(0xE0E0E0);
        idle_theme_.system_text = lv_color_hex(0x666666);
        idle_theme_.border = lv_color_hex(0xE0E0E0);
        idle_theme_.low_battery = lv_color_black();
    }

    void InitializeTouch(i2c_master_bus_handle_t i2c_bus);

    // 2.6.x: status_bar_ is created in SetupUI(); apply our padding there.
    void SetupUI() override {
        SpiLcdDisplay::SetupUI();
        DisplayLockGuard lock(this);
        if (status_bar_ != nullptr) {
            lv_obj_set_style_pad_left(status_bar_, 20, 0);
            lv_obj_set_style_pad_right(status_bar_, 20, 0);
        }
    }

    #if IDLE_SCREEN_HOOK
    virtual void SetTheme(Theme* theme) override;
    virtual void OnStateChanged() override;
    virtual void OnClockTimer() override;
    void IdleScrSetupUi();
    #endif // IDLE_SCREEN_HOOK

private:
    #if IDLE_SCREEN_HOOK
    IdleScreen _lcdScnIdle;
    ThemeColors idle_theme_;
    #endif // IDLE_SCREEN_HOOK
};

#endif // _LCD_TOUCH_H
