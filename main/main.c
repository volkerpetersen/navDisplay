// Expedition UDP receiver for ESP32-S3 (ESP-IDF)
// Based on: https://developer.espressif.com/workshops/esp-idf-setup/

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"

#define WIFI_SSID      "your_wifi_name"
#define WIFI_PASSWORD  "your_wifi_password"
#define UDP_PORT       55055
#define RX_BUF_SIZE    1500    // larger datagrams would be truncated
#define RX_TIMEOUT_S   5       // log a warning if nothing arrives for this long
#define MAX_CHANNELS   256

static const char *TAG = "expedition";
static EventGroupHandle_t wifi_events;
#define CONNECTED_BIT BIT0

// ---------------------------------------------------------------------------
// Latest values (boat 0 only)
// ---------------------------------------------------------------------------
typedef struct {
    double  value;
    int64_t updated_us;     // esp_timer_get_time() at last update
    bool    valid;
} channel_t;

static channel_t    s_channels[MAX_CHANNELS];
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    int id;
    const char *name;
} channel_name_t;

static const channel_name_t k_names[] = {
    {1, "Bsp"},  {2, "Awa"},  {3, "Aws"},  {4, "Twa"},  {5, "Tws"},  {6, "Twd"},
    {11, "Current set"},  {12, "Current drift"},  {13, "Heading"},  {18, "Heel"},
    {48, "Latitude"},  {49, "Longitude"},  {50, "CoG"},  {51, "SoG"},
    // add your three VMC channel IDs here once you know them
};

static const char *channel_name(int id)
{
    for (size_t i = 0; i < sizeof(k_names) / sizeof(k_names[0]); i++) {
        if (k_names[i].id == id) return k_names[i].name;
    }
    return "unknown";
}

// Thread-safe read for other tasks (for example the display task).
// Returns false if the channel has never been received.
bool expedition_get(int channel, double *value, int64_t *age_ms)
{
    if (channel < 0 || channel >= MAX_CHANNELS) return false;

    channel_t c;
    portENTER_CRITICAL(&s_lock);
    c = s_channels[channel];
    portEXIT_CRITICAL(&s_lock);

    if (!c.valid) return false;
    if (value)  *value  = c.value;
    if (age_ms) *age_ms = (esp_timer_get_time() - c.updated_us) / 1000;
    return true;
}

static void store_value(int channel, double value)
{
    bool first;
    portENTER_CRITICAL(&s_lock);
    first = !s_channels[channel].valid;
    s_channels[channel].value      = value;
    s_channels[channel].updated_us = esp_timer_get_time();
    s_channels[channel].valid      = true;
    portEXIT_CRITICAL(&s_lock);

    // Log outside the critical section. This also reveals unknown channel IDs.
    if (first) {
        ESP_LOGI(TAG, "First value for channel %d (%s): %.10g",
                 channel, channel_name(channel), value);
    }
}

// ---------------------------------------------------------------------------
// Expedition protocol decoder
// Format: #boat,channel,value,channel,value,...*XX   (XX = hex XOR checksum)
// ---------------------------------------------------------------------------
static void parse_line(char *line)
{
    if (line[0] != '#') return;

    // Checksum: XOR of all characters from '#' up to (not including) '*'.
    char *star = strchr(line, '*');
    if (!star || !isxdigit((unsigned char)star[1]) ||
        !isxdigit((unsigned char)star[2]) || star[3] != '\0') {
        ESP_LOGD(TAG, "Missing or malformed checksum: %s", line);
        return;
    }

    uint8_t expected = (uint8_t)strtoul(star + 1, NULL, 16);
    uint8_t actual = 0;
    for (const char *p = line; p < star; p++) actual ^= (uint8_t)*p;

    if (actual != expected) {
        ESP_LOGW(TAG, "Checksum mismatch (got %02X, expected %02X)", actual, expected);
        return;
    }
    *star = '\0';

    char *save = NULL;
    char *tok = strtok_r(line + 1, ",", &save);
    if (!tok) return;

    char *end;
    long boat = strtol(tok, &end, 10);
    if (end == tok || *end != '\0') return;   // "#E,..." "#G,..." etc. are not boat data
    if (boat != 0) return;                    // only boat 0 is stored

    for (;;) {
        char *ch_tok = strtok_r(NULL, ",", &save);
        if (!ch_tok) break;                   // normal end of line
        char *val_tok = strtok_r(NULL, ",", &save);
        if (!val_tok) {
            ESP_LOGW(TAG, "Channel %s has no value", ch_tok);
            return;
        }

        long channel = strtol(ch_tok, &end, 10);
        if (end == ch_tok || *end != '\0' || channel < 0 || channel >= MAX_CHANNELS) {
            ESP_LOGW(TAG, "Bad channel field: %s", ch_tok);
            return;
        }

        double value = strtod(val_tok, &end);
        if (end == val_tok || *end != '\0' || !isfinite(value)) {
            ESP_LOGW(TAG, "Bad value field: %s", val_tok);
            return;
        }

        store_value((int)channel, value);
    }
}

// A datagram may contain more than one line.
static void handle_datagram(char *data)
{
    char *save = NULL;
    for (char *line = strtok_r(data, "\r\n", &save);
         line != NULL;
         line = strtok_r(NULL, "\r\n", &save)) {
        parse_line(line);
    }
}

// ---------------------------------------------------------------------------
// UDP receive task
// ---------------------------------------------------------------------------
static int open_udp_socket(void)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket() failed: errno %d", errno);
        return -1;
    }

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(UDP_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind() failed: errno %d", errno);
        close(sock);
        return -1;
    }

    struct timeval tv = { .tv_sec = RX_TIMEOUT_S, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return sock;
}

static void udp_task(void *arg)
{
    static char buf[RX_BUF_SIZE + 1];

    for (;;) {                                   // a task must never return
        int sock = open_udp_socket();
        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }
        ESP_LOGI(TAG, "Listening on UDP port %d", UDP_PORT);

        for (;;) {
            int len = recvfrom(sock, buf, RX_BUF_SIZE, 0, NULL, NULL);
            if (len < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    ESP_LOGW(TAG, "No UDP data for %d s", RX_TIMEOUT_S);
                    continue;
                }
                ESP_LOGE(TAG, "recvfrom() failed: errno %d", errno);
                break;                           // reopen the socket
            }
            buf[len] = '\0';
            handle_datagram(buf);
        }

        close(sock);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

// ---------------------------------------------------------------------------
// Wi-Fi
// ---------------------------------------------------------------------------
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGW(TAG, "Wi-Fi disconnected (reason %d); retrying", e->reason);
        xEventGroupClearBits(wifi_events, CONNECTED_BIT);
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Connected; IP address: " IPSTR " (use this in Expedition)",
                 IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_events, CONNECTED_BIT);
    }
}

void wifi_connect(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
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

    wifi_config_t wifi_config = {
        .sta = {
            // Refuse to fall back to open networks. Remove this line if your
            // network really has no password.
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    strlcpy((char *)wifi_config.sta.ssid, WIFI_SSID, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, WIFI_PASSWORD, sizeof(wifi_config.sta.password));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    // No modem sleep: lower latency for incoming UDP, at the cost of more power.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    // Wait here until the board gets an IP address.
    xEventGroupWaitBits(wifi_events, CONNECTED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);
}

// ---------------------------------------------------------------------------
void app_main(void)
{
    wifi_connect();
    xTaskCreate(udp_task, "udp_rx", 6144, NULL, 5, NULL);

    // Placeholder for your display code: read the latest values once per second.
    for (;;) {
        double bsp, twd;
        int64_t age_ms;
        if (expedition_get(1, &bsp, &age_ms) && expedition_get(6, &twd, NULL)) {
            ESP_LOGI(TAG, "Bsp %.2f  Twd %.1f  (age %lld ms)", bsp, twd, (long long)age_ms);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}