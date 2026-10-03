#ifndef GAME_H
#define GAME_H

#include <stdbool.h>

// Validates that a sequence is exactly 5 characters and all digits
bool validate_sequence(const char* seq);

// Validates that feedback is exactly 5 characters and only contains x, o, -
bool validate_feedback(const char* fb);

// Calculates the mastermind feedback based on master sequence and the guess.
// The resulting string is placed into the 'feedback' buffer.
void get_feedback(const char* master, const char* guess, char* feedback);

#endif