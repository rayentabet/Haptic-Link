#pragma once
#include <stdbool.h>

// Configure GPIO27 and LEDC with the motor OFF. Call once during startup.
void motor_init(void);

// Only the playback task may call this after motor_init(). false forces LOW.
void motor_set(bool enabled);
