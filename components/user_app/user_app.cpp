#include <stdio.h>
#include <freertos/FreeRTOS.h>
#include <esp_log.h>

#include "user_app.h"
#include "gui_guider.h"

static lv_ui init_ui;

void Lvgl_LoopTask(void *arg) {
    for(;;) {
        lv_obj_set_hidden(init_ui.screen_img_1, false);
        lv_obj_set_hidden(init_ui.screen_img_2, true);
        vTaskDelay(pdMS_TO_TICKS(1500));
        lv_obj_set_hidden(init_ui.screen_img_2, false);
        lv_obj_set_hidden(init_ui.screen_img_1, true);
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}


void UserApp_AppInit() {
    
}

void UserApp_UiInit() {
    setup_ui(&init_ui);
}

void UserApp_TaskInit() {
    xTaskCreatePinnedToCore(Lvgl_LoopTask, "Lvgl_LoopTask", 4 * 1024, NULL, 2, NULL,1);
}
