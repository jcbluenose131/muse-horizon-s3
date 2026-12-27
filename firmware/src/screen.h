/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/* Horizon T-Display-S3 */
#include "esp_lcd_io_i80.h"
#include "driver/gpio.h"

#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
/* Switched 3.3 V rail enable (powers peripherals on VCC3V3). */
#define PWR_EN_GPIO GPIO_NUM_15

#define LCD_W 320
#define LCD_H 170
#define LCD_BL GPIO_NUM_38
#define LCD_RD GPIO_NUM_9
#define LCD_RST GPIO_NUM_5
#define DRAW_BUF_LINES 10
#define TALK_GPIO GPIO_NUM_14
#define AUX_GPIO GPIO_NUM_0
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t done;
static bool ready(esp_lcd_panel_io_handle_t h,esp_lcd_panel_io_event_data_t *e,void *u){
 BaseType_t wake=pdFALSE;
 xSemaphoreGiveFromISR(done,&wake);
 return wake;
}
static esp_err_t init(void)
{
    const gpio_config_t pins = {
        .pin_bit_mask = (1ULL << PWR_EN_GPIO) | (1ULL << LCD_RD),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&pins), TAG, "LCD pins");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_RD, 1), TAG, "RD");
    ESP_RETURN_ON_ERROR(gpio_set_level(PWR_EN_GPIO, 1), TAG, "LCD power");
    vTaskDelay(pdMS_TO_TICKS(20));
    /* LCD backlight on GPIO38: keep off until panel is initialized. */
    const gpio_config_t bl_cfg = {
        .pin_bit_mask = 1ULL << LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
    };
    if (gpio_config(&bl_cfg) != ESP_OK) {
        return ESP_FAIL;
    }
    gpio_set_level(LCD_BL, 0);

    const esp_lcd_i80_bus_config_t cfg = {
        .dc_gpio_num = 7, .wr_gpio_num = 8, .clk_src = LCD_CLK_SRC_DEFAULT,
        .data_gpio_nums = {39,40,41,42,45,46,47,48}, .bus_width = 8,
        .max_transfer_bytes = LCD_W * DRAW_BUF_LINES * 2,
    };
    esp_lcd_i80_bus_handle_t bus = NULL;
    if (esp_lcd_new_i80_bus(&cfg, &bus) != ESP_OK) return ESP_FAIL;
    esp_lcd_panel_io_handle_t io = NULL;
    const esp_lcd_panel_io_i80_config_t io_cfg = {
        .cs_gpio_num = 6, .pclk_hz = 16000000, .trans_queue_depth = 2,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8, .dc_levels = { .dc_data_level = 1 },
    };
    if (esp_lcd_new_panel_io_i80(bus, &io_cfg, &io) != ESP_OK) return ESP_FAIL;

    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    if (esp_lcd_new_panel_st7789(io, &panel_cfg, &s_panel) != ESP_OK) {
        
        return ESP_FAIL;
    }

    if (esp_lcd_panel_reset(s_panel) != ESP_OK ||
        esp_lcd_panel_init(s_panel) != ESP_OK ||
        esp_lcd_panel_invert_color(s_panel, true) != ESP_OK ||
        esp_lcd_panel_swap_xy(s_panel, true) != ESP_OK ||
        esp_lcd_panel_mirror(s_panel, true, false) != ESP_OK ||
        esp_lcd_panel_set_gap(s_panel, 0, 35) != ESP_OK ||
        esp_lcd_panel_disp_on_off(s_panel, true) != ESP_OK) return ESP_FAIL;

    done=xSemaphoreCreateBinary();
    esp_lcd_panel_io_callbacks_t cb={.on_color_trans_done=ready};
    return esp_lcd_panel_io_register_event_callbacks(io,&cb,NULL);
}
#include "desk.h"
static void paint(void){
 for(int y=0;y<170;y+=10){
  for(int j=0;j<10;j++)for(int x=0;x<320;x++){
   int c=rgb(x,y+j);pix[j][x]=__builtin_bswap16(((c>>8)&0xf800)|((c>>5)&0x7e0)|((c>>3)&31));}
  ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(s_panel,0,y,320,y+10,&pix[0][0]));
  if(!xSemaphoreTake(done,pdMS_TO_TICKS(500))) abort();
 }
 gpio_set_level(38,1);
}
