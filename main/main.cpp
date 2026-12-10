/**
---------------------------------------------------------------------
Expedition UDP receiver & LVGL Display for ESP32-S3 (ESP-IDF)
---------------------------------------------------------------------

manual compiling:
 - open IDF 6.1.1 shell/console
 - cd into directory for navDisplay
 - idf.py build
 - ninja -C build -j 1 (to see all build errors)
 - idf.py menuconfig to change configurations (RAM, etc)

make sure to have in sdkconfig
 CONFIG_LV_FONT_MONTSERRAT_40 = y
 CONFIG_LV_FONT_MONTSERRAT_14 = y


1) Hardware / BSP Layer (port_bsp, lvgl_bsp): Encapsulates pinouts, bus timing, SPI/I2C init, and the RTOS lock mechanism.

2) Data / Telemetry Layer (udp_task, channel_t): Thread-safe parser and ring buffer / atomic storage that knows nothing about the display.

3) Presentation Layer (page1.cpp, display_pages.h): Pure UI layout and setters (page1_set_twa), unaware of where data originates.

4) Application / Orchestrator (app_main, ui_task): Pulls from the data store and pushes to UI setters under the LVGL mutex.
---------------------------------------------------------------------
*/

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "driver/gpio.h"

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
#include "user_config.h"

// Custom Application UI
#include "display_pages.h"


// --- Configuration ---
//#define UI_DEMO 1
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
#define CH_BRG 55
#define CH_COG 50
#define CH_VMC 92
#define CH_OPT_VMC 101
#define CH_OPT_HDG 102
#define CH_OPT_TWA 103

#define PIN_KEY GPIO_NUM_18 // KEY button, active low
#define N_PAGES 2

static lv_obj_t *s_pages[N_PAGES];
static int s_page = 0;
static const char *TAG = "expedition_app";
static EventGroupHandle_t wifi_events;
#define CONNECTED_BIT BIT0

DisplayPort RlcdPort(12, 11, 5, 40, 41, LCD_WIDTH, LCD_HEIGHT);

// Loop runs every 200 ms -> 75 passes = 1 sample/15 sec -> 
// 40 bars = 40 x 15s = 600 sec or 10 min of history
static constexpr int SAMPLE_EVERY = 75;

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
// Header / Lift calc => Good (positive) / Bad (negative)
// -----------------------------------------------------------------
static inline double wrap360(double deg)
{
    deg = fmod(deg, 360.0);
    if (deg < 0.0)
        deg += 360.0;
    return deg;
}

// Wrap any angle into (-180, 180]
static inline double norm180(double deg)
{
    deg = fmod(deg + 180.0, 360.0);
    if (deg < 0.0)
        deg += 360.0;
    return deg - 180.0;
}

// + = good (lifted), - = bad (headed)
static double lift_header(double twd, double hdg, double mrk_brg, double opt_hdg)
{
    double opt_twa = fabs(norm180(twd - opt_hdg));

    /* Bearing error you'd have if the mark sat dead on the wind axis
       while you sailed the polar angle (upwind: opt_twa, downwind: 180 - opt_twa) */
    double baseline = (opt_twa <= 90.0) ? opt_twa : 180.0 - opt_twa;

    double err_cur = fabs(norm180(mrk_brg - hdg)); /* actual HDG to mark */

    return baseline - err_cur; /* + lifted, - headed */
}

// Value pushed into the bar chart: lift/header in degrees, clamped to +/-20
static int8_t chart_value(double twd, double hdg, double mrk_brg, double opt_hdg)
{
    double v = lift_header(twd, hdg, mrk_brg, opt_hdg);

    if (v > CHART_LIMIT_DEG)
        v = CHART_LIMIT_DEG;
    if (v < -CHART_LIMIT_DEG)
        v = -CHART_LIMIT_DEG;

    return (int8_t)lround(v);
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
            if (s_page == 0)
            {
                page1_set_wifi(false);
            }
            if (s_page == 1)
            {
                page2_set_wifi(false);
            }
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
// Wi-Fi Status Check
// -----------------------------------------------------------------
bool expedition_wifi_up(void)
{
    if (wifi_events == NULL)
    {
        return false;
    }
    EventBits_t bits = xEventGroupGetBits(wifi_events);
    return (bits & CONNECTED_BIT) != 0;
}

// -----------------------------------------------------------------
// display page selection
// -----------------------------------------------------------------
static void show_page(int idx)
{
    s_page = idx;
    if (Lvgl_lock(-1))
    {
        lv_screen_load(s_pages[idx]);
        Lvgl_unlock();
    }
}

// Polls KEY every 50 ms; a press must hold for 40 ms (debounce)
static void button_task(void *arg)
{
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << PIN_KEY;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&cfg);

    int stable = 1, count = 0; // 1 = released
    for (;;)
    {
        int level = gpio_get_level(PIN_KEY);
        if (level != stable)
        {
            if (++count >= 4)
            {
                stable = level;
                count = 0;
                if (stable == 0)
                    show_page((s_page + 1) % N_PAGES); // on press
            }
        }
        else
        {
            count = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// -----------------------------------------------------------------
// Display Update Task
// -----------------------------------------------------------------
static void ui_task(void *arg)
{
    static int8_t history[40];
    int n = 0;
    double twa, hdg, vmc, o_twa, o_hdg, o_vmc, twd, brg;

    for (;;)
    {
        bool ok_twd = expedition_get(CH_TWD, &twd, NULL);
        bool ok_brg = expedition_get(CH_BRG, &brg, NULL);
        bool ok_twa = expedition_get(CH_TWA, &twa, NULL);
        bool ok_hdg = expedition_get(CH_HDG, &hdg, NULL);
        bool ok_vmc = expedition_get(CH_VMC, &vmc, NULL);
        bool ok_otwa = expedition_get(CH_OPT_TWA, &o_twa, NULL);
        bool ok_ohdg = expedition_get(CH_OPT_HDG, &o_hdg, NULL);
        bool ok_ovmc = expedition_get(CH_OPT_VMC, &o_vmc, NULL);
        bool wifi = expedition_wifi_up();

        if (++n >= SAMPLE_EVERY)
        {
            n = 0;
            memmove(&history[0], &history[1], sizeof(history) - 1);

            if (ok_twd && ok_hdg && ok_brg && ok_ohdg)
                history[39] = chart_value(twd, hdg, brg, o_hdg);
            else
                history[39] = history[38]; // reuse last value
        }

        if (Lvgl_lock(-1))
        {
            // Page 1 (opt values + chart)
            page1_set_wifi(wifi);
            if (ok_otwa)
                page1_set_twa((int)lround(o_twa));
            if (ok_ovmc)
                page1_set_vmc((float)o_vmc);
            if (ok_ohdg)
                page1_set_hdg(wrap360(o_hdg));
            page1_set_bars(history);

            // Page 2 (actual + opt values)
            page2_set_wifi(wifi);
            if (ok_twa)
                page2_set_twa((int)lround(twa));
            if (ok_hdg)
                page2_set_hdg(wrap360(hdg));
            if (ok_vmc)
                page2_set_vmc((float)vmc);
            if (ok_otwa)
                page2_set_opt_twa((int)lround(o_twa));
            if (ok_ohdg)
                page2_set_opt_hdg(wrap360(o_hdg));
            if (ok_ovmc)
                page2_set_opt_vmc((float)o_vmc);
            Lvgl_unlock();
        }
        vTaskDelay(pdMS_TO_TICKS(200));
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
        s_pages[0] = page1_create();
        s_pages[1] = page2_create();
        page1_set_wifi(false);
        page2_set_wifi(false);
        lv_screen_load(s_pages[0]);
        Lvgl_unlock();
    }

    // 3. Connect to Wi-Fi
    wifi_connect();

    // 4. Start Expedition UDP Receiver Task
    xTaskCreate(udp_task, "udp_rx", 4096, NULL, 5, NULL);

    // 5. Start Display Update Task
    xTaskCreate(ui_task, "ui", 4096, NULL, 4, NULL);

    // 6. Listen to botton press
    xTaskCreate(button_task, "btn", 3072, NULL, 3, NULL);

    #ifdef UI_DEMO
        if (UI_DEMO==1)
            page1_demo_start();
        else
            page2_demo_start();
    #endif
}