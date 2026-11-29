#include "button.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/queue.h"

static const gpio_num_t button_pins[BUTTON_COUNT] = {GPIO_NUM_33, GPIO_NUM_15};
#define BUTTON_QUEUE_LENGTH 32

static QueueHandle_t event_queue;
// Used only by the GPIO ISR service; each button has its own time limit.
static int64_t last_event_us[BUTTON_COUNT];
// Protect the overflow flag shared between the ISR and decoder task on two cores.
static portMUX_TYPE overflow_lock = portMUX_INITIALIZER_UNLOCKED;
static bool overflow;

static void button_isr(void *arg)
{
    button_id_t button = (button_id_t)(uintptr_t)arg;
    int64_t now = esp_timer_get_time();
    // Limit bounce/noise BEFORE it occupies queue slots. No delay inside the ISR.
    if (last_event_us[button] != 0 && now - last_event_us[button] < BUTTON_DEBOUNCE_US) {
        return;
    }
    last_event_us[button] = now;
    button_event_t event = {
        .button = button,
        .time_us = now,
        .pressed = gpio_get_level(button_pins[button]) == 0,
    };
    BaseType_t task_woken = pdFALSE;
    // ISR-safe send: copies the event and never waits for a free slot.
    if (xQueueSendFromISR(event_queue, &event, &task_woken) != pdPASS) {
        portENTER_CRITICAL_ISR(&overflow_lock);
        overflow = true;
        portEXIT_CRITICAL_ISR(&overflow_lock);
    }
    if (task_woken) {
        portYIELD_FROM_ISR(); // Let a waiting decoder task run promptly.
    }
}

void button_init(void)
{
    event_queue = xQueueCreate(BUTTON_QUEUE_LENGTH, sizeof(button_event_t));
    ESP_ERROR_CHECK(event_queue != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    gpio_config_t gpio = {
        .pin_bit_mask = (1ULL << GPIO_NUM_33) | (1ULL << GPIO_NUM_15),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, // Released HIGH; button connects to GND.
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE, // Enable only after the queue/handler exist.
    };
    ESP_ERROR_CHECK(gpio_config(&gpio));
    // Default interrupt allocation; no IRAM-only handler requirement.
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    for (button_id_t button = 0; button < BUTTON_COUNT; ++button) {
        ESP_ERROR_CHECK(gpio_isr_handler_add(button_pins[button], button_isr, (void *)(uintptr_t)button));
        ESP_ERROR_CHECK(gpio_set_intr_type(button_pins[button], GPIO_INTR_ANYEDGE));
        ESP_ERROR_CHECK(gpio_intr_enable(button_pins[button]));
    }
}

bool button_receive(button_event_t *event, TickType_t timeout)
{
    return xQueueReceive(event_queue, event, timeout) == pdPASS;
}

bool button_take_overflow(void)
{
    portENTER_CRITICAL(&overflow_lock);
    bool lost = overflow;
    overflow = false;
    portEXIT_CRITICAL(&overflow_lock);
    return lost;
}

bool button_is_pressed(button_id_t button)
{
    return gpio_get_level(button_pins[button]) == 0;
}
