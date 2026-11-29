#include "morse.h"
#include <stddef.h>
#include <string.h>

// International Morse code for letters and digits; spaces are playback gaps.
static const struct {
    char character;
    const char *code;
} morse_table[] = {
    {'A', ".-"},   {'B', "-..."}, {'C', "-.-."}, {'D', "-.."},
    {'E', "."},    {'F', "..-."}, {'G', "--."},  {'H', "...."},
    {'I', ".."},   {'J', ".---"}, {'K', "-.-"},  {'L', ".-.."},
    {'M', "--"},   {'N', "-."},   {'O', "---"},  {'P', ".--."},
    {'Q', "--.-"}, {'R', ".-."},  {'S', "..."},  {'T', "-"},
    {'U', "..-"},  {'V', "...-"}, {'W', ".--"},  {'X', "-..-"},
    {'Y', "-.--"}, {'Z', "--.."},
    {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"},
    {'4', "....-"}, {'5', "....."}, {'6', "-...."}, {'7', "--..."},
    {'8', "---.."}, {'9', "----."},
};

// Returns a read-only Morse string, or NULL for spaces/unsupported characters.
const char *char_to_morse(char character)
{
    if (character >= 'a' && character <= 'z') {
        character = character - 'a' + 'A';
    }

    // Total table bytes / bytes per entry = number of entries.
    for (size_t i = 0; i < sizeof(morse_table) / sizeof(morse_table[0]); ++i) {
        if (morse_table[i].character == character) {
            return morse_table[i].code;
        }
    }
    return NULL;
}

char morse_to_char(const char *code)
{
    for (size_t i = 0; i < sizeof(morse_table) / sizeof(morse_table[0]); ++i) {
        if (strcmp(morse_table[i].code, code) == 0) {
            return morse_table[i].character;
        }
    }
    return '?';
}
