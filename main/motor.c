#include "motor.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"

#define MOTOR_GPIO GPIO_NUM_27
// Initial prototype setting, not a verified motor-specific PWM requirement.
// Lower switching frequency reduces gate charging and switching activity.
#define MOTOR_PWM_HZ 200
#define MOTOR_PWM_MODE LEDC_LOW_SPEED_MODE
#define MOTOR_PWM_TIMER LEDC_TIMER_0
#define MOTOR_PWM_CHANNEL LEDC_CHANNEL_0
// Initial motor setting: 230/256 is about 90% duty; validate startup on hardware.
// PWM duty is not a startup/stall current limit.
#define MOTOR_ON_DUTY 230

void motor_init(void)
{
    // Load LOW into the output latch before enabling the GPIO output.
    // The external 10 kohm gate pull-down holds the MOSFET off before firmware runs.
    ESP_ERROR_CHECK(gpio_set_level(MOTOR_GPIO, 0));
    gpio_config_t gpio = {
        .pin_bit_mask = 1ULL << MOTOR_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&gpio));

    // A timer sets the PWM period and duty resolution; it does not drive a pin.
    ledc_timer_config_t timer = {
        .speed_mode = MOTOR_PWM_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = MOTOR_PWM_TIMER,
        .freq_hz = MOTOR_PWM_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    // A channel connects that timer to GPIO27. Zero duty keeps the gate LOW.
    // Unspecified fields are zero, including output_invert (active HIGH).
    ledc_channel_config_t channel = {
        .gpio_num = MOTOR_GPIO,
        .speed_mode = MOTOR_PWM_MODE,
        .channel = MOTOR_PWM_CHANNEL,
        .timer_sel = MOTOR_PWM_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

void motor_set(bool enabled)
{
    if (!enabled) {
        // Stop PWM and immediately force its idle level LOW.
        ESP_ERROR_CHECK(ledc_stop(MOTOR_PWM_MODE, MOTOR_PWM_CHANNEL, 0));
        return;
    }

    // One task owns this channel, so the set/update pair cannot interleave.
    // update_duty also re-enables PWM after ledc_stop(). No fade service needed.
    ESP_ERROR_CHECK(ledc_set_duty(MOTOR_PWM_MODE, MOTOR_PWM_CHANNEL, MOTOR_ON_DUTY));
    ESP_ERROR_CHECK(ledc_update_duty(MOTOR_PWM_MODE, MOTOR_PWM_CHANNEL));
}
