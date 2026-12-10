/**
---------------------------------------------------------------------
Expedition UDP receiver & LVGL Display for ESP32-S3 (ESP-IDF)
---------------------------------------------------------------------

make sure to have in sdkconfig
 CONFIG_LV_FONT_MONTSERRAT_40 = y
 CONFIG_LV_FONT_MONTSERRAT_14 = y

 run in idf console at your current project directory
 ninja -C build -j 1
 to see all build errors

 run idf.py menuconfig to change configurations (RAM, etc)


1) Hardware / BSP Layer (port_bsp, lvgl_bsp): Encapsulates pinouts, bus timing, SPI/I2C init, and the RTOS lock mechanism.

2) Data / Telemetry Layer (udp_task, channel_t): Thread-safe parser and ring buffer / atomic storage that knows nothing about the display.

3) Presentation Layer (page1.cpp, display_pages.h): Pure UI layout and setters (page1_set_twa), unaware of where data originates.

4) Application / Orchestrator (app_main, display_update_task): Pulls from the data store and pushes to UI setters under the LVGL mutex.
---------------------------------------------------------------------
*/

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"

// Display & LVGL Port Drivers
#include "display_bsp.h"
#include "lvgl_bsp.h"

// Custom Application UI
#include "display_pages.h"
#include "user_config.h"

// --- Configuration ---
#define WIFI_SSID "navDisplay"
#define WIFI_PASSWORD "zigzag.269"
#define UDP_PORT 55055
#define RX_BUF_SIZE 1500
#define RX_TIMEOUT_S 5
#define MAX_CHANNELS 128 // Increased to support channel IDs up to 103

// Expedition Channel IDs
#define CH_BSP 1
#define CH_TWA 4
#define CH_TWD 6
#define CH_HDG 13
#define CH_COG 50
#define CH_OPT_VMC 101
#define CH_OPT_HDG 102
#define CH_OPT_TWA 103

static const char *TAG = "expedition_app";
static EventGroupHandle_t wifi_events;
#define CONNECTED_BIT BIT0

DisplayPort RlcdPort(12, 11, 5, 40, 41, LCD_WIDTH, LCD_HEIGHT);

// -----------------------------------------------------------------
// Display Flush Callback for LVGL v9
// -----------------------------------------------------------------
static void Lvgl_FlushCallback(lv_display_t *drv, const lv_area_t *area, uint8_t *color_map)
{
    uint16_t *buffer = (uint16_t *)color_map;
    for (int y = area->y1; y <= area->y2; y++)
    {
        for (int x = area->x1; x <= area->x2; x++)
        {
            uint8_t color = (*buffer < 0x7fff) ? ColorBlack : ColorWhite;
            RlcdPort.RLCD_SetPixel(x, y, color);
            buffer++;
        }
    }
    RlcdPort.RLCD_Display();
    lv_disp_flush_ready(drv);
}

// -----------------------------------------------------------------
// Channel Storage
// -----------------------------------------------------------------
typedef struct
{
    double value;
    int64_t updated_us;
    bool valid;
} channel_t;

static channel_t s_channels[MAX_CHANNELS];
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

bool expedition_get(int channel, double *value, int64_t *age_ms)
{
    if (channel < 0 || channel >= MAX_CHANNELS)
        return false;

    channel_t c;
    portENTER_CRITICAL(&s_lock);
    c = s_channels[channel];
    portEXIT_CRITICAL(&s_lock);

    if (!c.valid)
        return false;
    if (value)
        *value = c.value;
    if (age_ms)
        *age_ms = (esp_timer_get_time() - c.updated_us) / 1000;
    return true;
}

static void store_value(int channel, double value)
{
    if (channel < 0 || channel >= MAX_CHANNELS)
        return;

    portENTER_CRITICAL(&s_lock);
    s_channels[channel].value = value;
    s_channels[channel].updated_us = esp_timer_get_time();
    s_channels[channel].valid = true;
    portEXIT_CRITICAL(&s_lock);
}

// -----------------------------------------------------------------
// Expedition Protocol Parser
// -----------------------------------------------------------------
static void parse_line(char *line)
{
    if (line[0] != '#')
        return;

    char *star = strchr(line, '*');
    if (!star || !isxdigit((unsigned char)star[1]) ||
        !isxdigit((unsigned char)star[2]) || star[3] != '\0')
    {
        return;
    }

    uint8_t expected = (uint8_t)strtoul(star + 1, NULL, 16);
    uint8_t actual = 0;
    for (const char *p = line; p < star; p++)
        actual ^= (uint8_t)*p;

    if (actual != expected)
    {
        ESP_LOGW(TAG, "Checksum mismatch (got %02X, expected %02X)", actual, expected);
        return;
    }
    *star = '\0';

    char *save = NULL;
    char *tok = strtok_r(line + 1, ",", &save);
    if (!tok)
        return;

    char *end;
    long boat = strtol(tok, &end, 10);
    if (end == tok || *end != '\0' || boat != 0)
        return; // boat 0 only

    for (;;)
    {
        char *ch_tok = strtok_r(NULL, ",", &save);
        if (!ch_tok)
            break;
        char *val_tok = strtok_r(NULL, ",", &save);
        if (!val_tok)
            return;

        long channel = strtol(ch_tok, &end, 10);
        if (end == ch_tok || *end != '\0' || channel < 0 || channel >= MAX_CHANNELS)
            return;

        double value = strtod(val_tok, &end);
        if (end == val_tok || *end != '\0' || !isfinite(value))
            return;

        store_value((int)channel, value);
    }
}

static void handle_datagram(char *data)
{
    char *save = NULL;
    for (char *line = strtok_r(data, "\r\n", &save);
         line != NULL;
         line = strtok_r(NULL, "\r\n", &save))
    {
        parse_line(line);
    }
}

// -----------------------------------------------------------------
// UDP Task
// -----------------------------------------------------------------
static void udp_task(void *arg)
{
    static char buf[RX_BUF_SIZE + 1];

    for (;;)
    {
        int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock < 0)
        {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(UDP_PORT);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0)
        {
            close(sock);
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        struct timeval tv = {.tv_sec = RX_TIMEOUT_S, .tv_usec = 0};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        ESP_LOGI(TAG, "Listening on UDP port %d", UDP_PORT);

        for (;;)
        {
            int len = recvfrom(sock, buf, RX_BUF_SIZE, 0, NULL, NULL);
            if (len < 0)
            {
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                    continue;
                break;
            }
            buf[len] = '\0';
            handle_datagram(buf);
        }

        close(sock);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

// -----------------------------------------------------------------
// Wi-Fi Setup & Event Handling
// -----------------------------------------------------------------
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        ESP_LOGW(TAG, "Wi-Fi disconnected; retrying...");
        xEventGroupClearBits(wifi_events, CONNECTED_BIT);

        if (Lvgl_lock(100))
        {
            page1_set_wifi(false);
            Lvgl_unlock();
        }

        esp_wifi_connect();
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Connected! IP: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_events, CONNECTED_BIT);

        if (Lvgl_lock(100))
        {
            page1_set_wifi(true);
            Lvgl_unlock();
        }
    }
}

static void wifi_connect(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_config));

    ESP_ERROR_CHECK(esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_config = {};
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    strlcpy((char *)wifi_config.sta.ssid, WIFI_SSID, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, WIFI_PASSWORD, sizeof(wifi_config.sta.password));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
}

// -----------------------------------------------------------------
// Display Update Task
// -----------------------------------------------------------------
static void display_update_task(void *arg)
{
    static int8_t bar_history[40] = {0};

    for (;;)
    {
        double opt_twa = 0, opt_vmc = 0, opt_hdg = 0, twa = 0;
        bool has_twa = expedition_get(CH_TWA, &twa, NULL);
        bool has_opt_twa = expedition_get(CH_OPT_TWA, &opt_twa, NULL);
        bool has_opt_vmc = expedition_get(CH_OPT_VMC, &opt_vmc, NULL);
        bool has_opt_hdg = expedition_get(CH_OPT_HDG, &opt_hdg, NULL);

        if (has_twa && has_opt_twa)
        {
            int8_t error = (int8_t)(twa - opt_twa);
            memmove(&bar_history[0], &bar_history[1], sizeof(int8_t) * 39);
            bar_history[39] = error;
        }

        if (Lvgl_lock(100))
        {
            if (has_opt_twa)
                page1_set_twa((int)round(opt_twa));
            if (has_opt_vmc)
                page1_set_vmc_x10((int)round(opt_vmc * 10.0));
            if (has_opt_hdg)
                page1_set_hdg((int)round(opt_hdg));
            page1_set_bars(bar_history);

            Lvgl_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(200)); // Refresh UI at 5 Hz
    }
}

// -----------------------------------------------------------------
// Main Entrypoint
// -----------------------------------------------------------------
extern "C" void app_main(void)
{
    // 1. Initialize Waveshare RLCD Hardware & LVGL Port
    RlcdPort.RLCD_Init();
    Lvgl_PortInit(400, 300, Lvgl_FlushCallback);

    // 2. Initialize and Load Custom UI
    if (Lvgl_lock(-1))
    {
        lv_screen_load(page1_create());
        page1_set_wifi(false);
        Lvgl_unlock();
    }

    // 3. Connect to Wi-Fi
    wifi_connect();

    // 4. Start Expedition UDP Receiver Task
    xTaskCreate(udp_task, "udp_rx", 4096, NULL, 5, NULL);

    // 5. Start Display Update Task
    xTaskCreate(display_update_task, "ui_update", 4096, NULL, 4, NULL);
}