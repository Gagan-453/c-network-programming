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

// True if the feedback has the same number of x and o as the correct feedback for this guess
bool feedback_matches(const char* master, const char* guess, const char* fb);

#define MAX_ATTEMPTS 12

// Each player's own copy of the board
typedef struct {
    char attempts[MAX_ATTEMPTS][6];
    char feedback[MAX_ATTEMPTS][6];
    int num_attempts;
    int num_feedback;
    char master[6]; // empty until known
} board_t;

void reset_board(board_t* board);
void render_board(const board_t* board, const char* title);

#endif