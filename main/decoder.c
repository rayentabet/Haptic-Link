#include "decoder.h"
#include "button.h"
#include "morse.h"
#include <stdbool.h>
#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define UNIT_US ((int64_t)MORSE_UNIT_MS * 1000)
#define DEBOUNCE_US BUTTON_DEBOUNCE_US
// An intentional hold of at least 1.4 s inserts a space on release.
#define SPACE_HOLD_US (7 * UNIT_US)

static SemaphoreHandle_t text_mutex;
static char decoded_text[DECODED_TEXT_MAX + 1];
static size_t decoded_length;
static char submitted_message[DECODED_TEXT_MAX + 1];

// Only the decoder task owns this state, so it needs no additional lock.
typedef struct {
    bool raw_pressed;
    bool stable_pressed;
    bool armed; // Ignore a button already held at startup until it is released.
    int64_t raw_since;
    int64_t press_time;
    int64_t release_time;
    char symbols[6]; // Digits require at most five symbols, plus '\0'.
    size_t symbol_count;
    bool invalid;
} decoder_state_t;

// GPIO15 is debounced separately, but the same task handles both buttons.
typedef struct {
    bool raw_pressed;
    bool stable_pressed;
    bool armed;
    int64_t raw_since;
    int64_t press_time;
} edit_state_t;

static void append_text(char character)
{
    char snapshot[DECODED_TEXT_MAX + 1];
    xSemaphoreTake(text_mutex, portMAX_DELAY);
    // Long holds at startup or repeated long holds must not add empty words.
    if (character == ' ' && (decoded_length == 0 || decoded_text[decoded_length - 1] == ' ')) {
        xSemaphoreGive(text_mutex);
        return;
    }
    if (decoded_length == DECODED_TEXT_MAX) {
        // Bounded history: discard the oldest character when the buffer is full.
        memmove(decoded_text, decoded_text + 1, DECODED_TEXT_MAX - 1);
        --decoded_length;
    }
    decoded_text[decoded_length++] = character;
    decoded_text[decoded_length] = '\0';
    memcpy(snapshot, decoded_text, decoded_length + 1);
    xSemaphoreGive(text_mutex);
    ESP_LOGI("button", "Draft: \"%s\"", snapshot);
}

static void copy_snapshot(char *destination, size_t capacity, const char *source)
{
    if (capacity == 0) {
        return;
    }
    xSemaphoreTake(text_mutex, portMAX_DELAY);
    size_t length = strlen(source);
    if (length >= capacity) {
        length = capacity - 1;
    }
    memcpy(destination, source, length);
    destination[length] = '\0';
    xSemaphoreGive(text_mutex);
}

void decoder_copy_text(char *destination, size_t capacity)
{
    copy_snapshot(destination, capacity, decoded_text);
}

void decoder_copy_message(char *destination, size_t capacity)
{
    copy_snapshot(destination, capacity, submitted_message);
}

static void edit_text(bool submit)
{
    char snapshot[DECODED_TEXT_MAX + 1];
    xSemaphoreTake(text_mutex, portMAX_DELAY);
    if (submit) {
        // Trim the space gesture at the end; empty sends preserve the last message.
        size_t length = decoded_length;
        while (length > 0 && decoded_text[length - 1] == ' ') {
            --length;
        }
        if (length == 0) {
            xSemaphoreGive(text_mutex);
            ESP_LOGI("button", "Nothing to submit");
            return;
        }
        memcpy(submitted_message, decoded_text, length);
        submitted_message[length] = '\0';
        memcpy(snapshot, submitted_message, length + 1);
        decoded_length = 0;
        decoded_text[0] = '\0';
    } else {
        if (decoded_length > 0) {
            decoded_text[--decoded_length] = '\0';
        }
        memcpy(snapshot, decoded_text, decoded_length + 1);
    }
    xSemaphoreGive(text_mutex);
    ESP_LOGI("button", "%s: \"%s\"", submit ? "Submitted" : "Draft", snapshot);
}

static void finish_letter(decoder_state_t *state)
{
    if (state->symbol_count > 0 || state->invalid) {
        append_text(state->invalid ? '?' : morse_to_char(state->symbols));
        state->symbol_count = 0;
        state->symbols[0] = '\0';
        state->invalid = false;
    }
}

static void check_gaps(decoder_state_t *state, int64_t now)
{
    if (state->stable_pressed || state->release_time < 0) {
        return;
    }
    int64_t silence = now - state->release_time;
    if (silence >= 3 * UNIT_US) {
        finish_letter(state); // Idle ends letters only; it never inserts spaces.
    }
}

// Advance debounce and silence deadlines, using captured edge times rather than
// task wake times. Called before each queued edge and during idle timeouts.
static void advance_time(decoder_state_t *state, int64_t now)
{
    if (state->raw_pressed != state->stable_pressed &&
        now - state->raw_since >= DEBOUNCE_US) {
        int64_t transition = state->raw_since;
        if (state->raw_pressed) {
            check_gaps(state, transition); // Finish any gap BEFORE starting a press.
            state->press_time = transition;
        } else if (state->armed) {
            int64_t duration = transition - state->press_time;
            if (duration >= SPACE_HOLD_US) {
                // This hold is a command, not a Morse dash. Finish a pending
                // letter first, even if its normal silence timeout hasn't elapsed.
                finish_letter(state);
                append_text(' ');
            } else if (state->symbol_count < 5) {
                // 400 ms divides the ideal 200 ms dot and 600 ms dash.
                state->symbols[state->symbol_count++] = duration < 2 * UNIT_US ? '.' : '-';
                state->symbols[state->symbol_count] = '\0';
            } else {
                state->invalid = true; // More than five symbols cannot be A-Z/0-9.
            }
            state->release_time = transition;
        } else {
            state->armed = true;
        }
        state->stable_pressed = state->raw_pressed;
    }

    // A press waiting for debounce must not falsely extend the preceding silence.
    check_gaps(state, state->raw_pressed && !state->stable_pressed ? state->raw_since : now);
}

static void resynchronize(decoder_state_t *state)
{
    *state = (decoder_state_t) {
        .raw_pressed = button_is_pressed(BUTTON_MORSE),
        .raw_since = esp_timer_get_time(),
        .release_time = -1,
    };
    state->stable_pressed = state->raw_pressed;
    state->armed = !state->raw_pressed;
}

static void reset_edit(edit_state_t *state)
{
    *state = (edit_state_t) {
        .raw_pressed = button_is_pressed(BUTTON_EDIT),
        .raw_since = esp_timer_get_time(),
    };
    state->stable_pressed = state->raw_pressed;
    state->armed = !state->raw_pressed;
}

static void advance_edit(edit_state_t *edit, decoder_state_t *morse, int64_t now)
{
    if (edit->raw_pressed == edit->stable_pressed || now - edit->raw_since < DEBOUNCE_US) {
        return;
    }
    if (edit->raw_pressed) {
        edit->press_time = edit->raw_since;
    } else if (!edit->armed) {
        edit->armed = true;
    } else if (morse->raw_pressed || morse->stable_pressed) {
        // Avoid deleting/sending halfway through an actively held Morse symbol.
        ESP_LOGW("button", "Release the Morse button before editing/submitting");
    } else {
        finish_letter(morse);
        edit_text(edit->raw_since - edit->press_time >= SPACE_HOLD_US);
    }
    edit->stable_pressed = edit->raw_pressed;
}

static void decoder_task(void *arg)
{
    decoder_state_t state;
    edit_state_t edit;
    resynchronize(&state);
    reset_edit(&edit);
    // Round up to at least one scheduler tick; there is no busy-wait polling.
    const TickType_t timeout = pdMS_TO_TICKS(10) > 0 ? pdMS_TO_TICKS(10) : 1;
    for (;;) {
        button_event_t event;
        bool received = button_receive(&event, timeout);
        if (button_take_overflow()) {
            // Lost edges make durations unreliable. Drain stale events, abandon the
            // partial letter, and wait for a fresh press (or release if held).
            while (button_receive(&event, 0)) {}
            resynchronize(&state);
            reset_edit(&edit);
            ESP_LOGW("button", "Event queue overflow; partial letter discarded");
            continue;
        }
        if (received) {
            int64_t since = event.button == BUTTON_MORSE ? state.raw_since : edit.raw_since;
            if (event.time_us < since) {
                continue; // Ignore events captured before startup/recovery.
            }
            advance_time(&state, event.time_us);
            advance_edit(&edit, &state, event.time_us);
            if (event.button == BUTTON_MORSE && event.pressed != state.raw_pressed) {
                state.raw_pressed = event.pressed;
                state.raw_since = event.time_us; // Restart debounce on each change.
            } else if (event.button == BUTTON_EDIT && event.pressed != edit.raw_pressed) {
                edit.raw_pressed = event.pressed;
                edit.raw_since = event.time_us;
            }
        } else {
            // A bounce filter may suppress the FINAL edge of a transition.
            // Once the queue is empty, sample both pins to recover that state.
            int64_t now = esp_timer_get_time();
            bool morse_pressed = button_is_pressed(BUTTON_MORSE);
            bool edit_pressed = button_is_pressed(BUTTON_EDIT);
            if (morse_pressed != state.raw_pressed) {
                state.raw_pressed = morse_pressed;
                state.raw_since = now;
            }
            if (edit_pressed != edit.raw_pressed) {
                edit.raw_pressed = edit_pressed;
                edit.raw_since = now;
            }
            // Changes must still pass the existing 20 ms stable-state check.
            advance_time(&state, now);
            advance_edit(&edit, &state, now);
        }
    }
}

void decoder_start(void)
{
    text_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(text_mutex != NULL ? ESP_OK : ESP_ERR_NO_MEM);
    BaseType_t created = xTaskCreate(decoder_task, "button_decode", 3072, NULL, 3, NULL);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
