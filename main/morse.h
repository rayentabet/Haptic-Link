#pragma once

// Shared by motor playback and button decoding: dot 200 ms, dash 600 ms.
#define MORSE_UNIT_MS 200

const char *char_to_morse(char character); // NULL for unsupported input/spaces.
char morse_to_char(const char *code);     // '?' for an invalid sequence.
