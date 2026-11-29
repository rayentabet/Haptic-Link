#include <stdio.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "motor.h"
#include "button.h"
#include "decoder.h"
#include "morse.h"

// Connect your computer to this network. Password: at least 8 characters.
#define WIFI_SSID "ESP32-Test"
#define WIFI_PASSWORD "esp32test"

// Up to four waiting messages, each containing at most 64 text characters.
#define MORSE_TEXT_MAX 64
#define PLAYBACK_QUEUE_LENGTH 4
_Static_assert(pdMS_TO_TICKS(MORSE_UNIT_MS) > 0, "Morse unit must be at least one tick");

typedef struct {
    char text[MORSE_TEXT_MAX + 1]; // Extra byte for the terminating '\0'.
} playback_request_t;

// Shared by the HTTP handler (producer) and playback task (consumer).
static QueueHandle_t playback_queue;

static void wait_units(unsigned units)
{
    // Sleep only this task. HTTP and future button processing can keep running.
    vTaskDelay(pdMS_TO_TICKS(MORSE_UNIT_MS) * units);
}

static void play_text(const char *text)
{
    bool played_letter = false;
    unsigned gap = 3;

    for (size_t i = 0; text[i] != '\0'; ++i) {
        if (text[i] == ' ') {
            gap = 7; // Multiple spaces still represent a single word gap.
            continue;
        }
        const char *code = char_to_morse(text[i]);
        if (code == NULL) {
            continue; // HTTP validation already rejects unsupported characters.
        }

        // Insert exactly one gap before the next letter, never 3 + 7 units.
        // Leading/trailing spaces don't create extra delays.
        if (played_letter) {
            wait_units(gap);
        }
        for (size_t j = 0; code[j] != '\0'; ++j) {
            if (j > 0) {
                wait_units(1); // Only between symbols within this letter.
            }
            motor_set(true);
            wait_units(code[j] == '.' ? 1 : 3);
            motor_set(false);
        }
        played_letter = true;
        gap = 3;
    }
    motor_set(false);
}

static void playback_task(void *arg)
{
    playback_request_t request;
    for (;;) {
        // Block without using CPU while idle. Receiving frees one queue slot.
        if (xQueueReceive(playback_queue, &request, portMAX_DELAY) == pdPASS) {
            // These logs confirm software progress, not measured motor motion.
            ESP_LOGI("playback", "Starting queued message");
            play_text(request.text);
            ESP_LOGI("playback", "Playback finished; output commanded LOW");
            // Separate consecutive requests by one word gap; motor stays OFF.
            wait_units(7);
        }
    }
}

// ESP-IDF embeds index.html as a null-terminated string in the firmware.
extern const char home_page[] asm("_binary_index_html_start");

// GET / returns the embedded page; the browser runs its JavaScript.
static esp_err_t get_home(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, home_page, HTTPD_RESP_USE_STRLEN);
}

// The laptop polls this route. Reading does not consume or modify the message.
static esp_err_t get_messages(httpd_req_t *req)
{
    char message[DECODED_TEXT_MAX + 1];
    decoder_copy_message(message, sizeof(message));
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, message, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t reject_request(httpd_req_t *req, const char *status, const char *message)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_send(req, message, HTTPD_RESP_USE_STRLEN);
    // Close the connection, including when a rejected body remains unread.
    return ESP_FAIL;
}

// POST /api/morse receives raw text, validates it, and queues a copy.
// This handler never waits for Morse playback to finish.
static esp_err_t post_morse(httpd_req_t *req)
{
    // Check the declared body length before writing into our fixed-size buffer.
    if (req->content_len == 0) {
        return reject_request(req, "400 Bad Request", "Text is required.");
    }
    if (req->content_len > MORSE_TEXT_MAX) {
        return reject_request(req, "413 Content Too Large", "Maximum text length is 64 characters.");
    }

    playback_request_t request = {0}; // Initialize all bytes that the queue will copy.
    size_t received = 0;
    // An HTTP body can arrive in several pieces; read all declared bytes.
    while (received < req->content_len) {
        int n = httpd_req_recv(req, request.text + received, req->content_len - received);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            return reject_request(req, "408 Request Timeout", "Timed out receiving text.");
        }
        if (n <= 0) {
            return ESP_FAIL;
        }
        received += n;
    }
    request.text[received] = '\0';

    // Check every received byte, including any embedded '\0'; reject unsupported input.
    bool has_character = false;
    for (size_t i = 0; i < received; ++i) {
        if (request.text[i] == ' ') {
            continue;
        }
        if (char_to_morse(request.text[i]) == NULL) {
            return reject_request(req, "400 Bad Request", "Use only letters, digits, and spaces.");
        }
        has_character = true;
    }
    if (!has_character) {
        return reject_request(req, "400 Bad Request", "Include at least one letter or digit.");
    }

    // Copy the request into the queue without waiting for a free slot.
    if (xQueueSend(playback_queue, &request, 0) != pdPASS) {
        return reject_request(req, "503 Service Unavailable", "Playback queue is full. Try again later.");
    }
    // 202 acknowledges queuing, not completed playback.
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, "Queued for playback.", HTTPD_RESP_USE_STRLEN);
}

void app_main(void)
{
    // Establish motor OFF before starting networking or accepting requests.
    motor_init();
    button_init();
    decoder_start();

    // FreeRTOS copies each complete request into the queue.
    playback_queue = xQueueCreate(PLAYBACK_QUEUE_LENGTH, sizeof(playback_request_t));
    ESP_ERROR_CHECK(playback_queue != NULL ? ESP_OK : ESP_ERR_NO_MEM);
    // ESP-IDF's stack size is in bytes. Priority 2 keeps playback a background job.
    BaseType_t created = xTaskCreate(playback_task, "playback", 3072, NULL, 2, NULL);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    // Wi-Fi uses nonvolatile storage (NVS). Recover if its format/space is invalid.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    // Set up the TCP/IP stack, system event loop, and SoftAP network interface.
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));

    // The ESP32 creates Wi-Fi and assigns IP addresses to connected devices.
    wifi_config_t wifi = { .ap = {
        .ssid = WIFI_SSID,
        .password = WIFI_PASSWORD,
        .channel = 1,
        .authmode = WIFI_AUTH_WPA2_PSK,
        .max_connection = 4,
    } };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi));
    ESP_ERROR_CHECK(esp_wifi_start());

    // The HTTP server runs its own task and calls the handler matching each route.
    // Only startup needs this handle; the running server manages its own lifetime.
    httpd_handle_t server;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    httpd_uri_t route = { .uri = "/", .method = HTTP_GET, .handler = get_home };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
    httpd_uri_t morse_route = { .uri = "/api/morse", .method = HTTP_POST, .handler = post_morse };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &morse_route));
    httpd_uri_t messages_route = { .uri = "/api/messages", .method = HTTP_GET, .handler = get_messages };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &messages_route));

    esp_netif_ip_info_t ip;
    ESP_ERROR_CHECK(esp_netif_get_ip_info(ap, &ip));
    printf("Connect to Wi-Fi: %s\n", WIFI_SSID);
    printf("Open http://" IPSTR " in your browser\n", IP2STR(&ip.ip));
}
