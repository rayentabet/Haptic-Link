#pragma once
#include <stddef.h>

#define DECODED_TEXT_MAX 128

// Call once, after button_init(). Starts the button-processing task.
void decoder_start(void);

// Copy a null-terminated snapshot for HTTP without exposing the shared buffer.
void decoder_copy_text(char *destination, size_t capacity);

// Latest text explicitly submitted by a long GPIO15 press; initially empty.
void decoder_copy_message(char *destination, size_t capacity);
