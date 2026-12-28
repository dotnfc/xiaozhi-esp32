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
        DisplayLockGuard lock(this);
        lv_obj_set_style_pad_left(status_bar_, 20, 0);
        lv_obj_set_style_pad_right(status_bar_, 20, 0);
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
