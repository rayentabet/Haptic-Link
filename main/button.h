#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"

#define BUTTON_DEBOUNCE_US 20000 // 20 ms, shared by capture and decoding.

typedef enum {
    BUTTON_MORSE, // GPIO33: dots, dashes, and spaces.
    BUTTON_EDIT,  // GPIO15: short backspace, long submit.
    BUTTON_COUNT,
} button_id_t;

typedef struct {
    button_id_t button;
    int64_t time_us; // Microseconds since boot, captured in the interrupt.
    bool pressed;   // Both buttons are active LOW, wired to GND.
} button_event_t;

// Call once during startup. Creates the event queue and enables both-edge interrupts.
void button_init(void);

// For the decoder task: wait up to timeout ticks for the next raw edge.
bool button_receive(button_event_t *event, TickType_t timeout);

// Reports and clears lost-edge status. The decoder must discard its partial letter
// and resynchronize if true; timestamps are unreliable after an event is lost.
bool button_take_overflow(void);

// Read the current physical state for debounce and recovery after lost events.
bool button_is_pressed(button_id_t button);
