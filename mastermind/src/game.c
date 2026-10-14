#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include "game.h"

bool validate_sequence(const char* seq) {
    /* Validates that a user's guess is exactly 5 characters long and consists entirely of numerical digits (0-9). Returns true if valid.*/
    if (strlen(seq) != 5) {
        return false;
    }
    for (int i = 0; i < 5; i++) {
        if (!isdigit((unsigned char)seq[i])) {
            return false;
        }
    }
    return true;
}

bool validate_feedback(const char* fb) {
    /*Ensures that incoming network feedback is exactly 5 characters long and contains only the valid game characters:
     'x' (correct position), 'o' (wrong position), or '-' (incorrect digit).*/
    if (strlen(fb) != 5) {
        return false;
    }
    for (int i = 0; i < 5; i++) {
        if (fb[i] != 'x' && fb[i] != 'o' && fb[i] != '-') {
            return false;
        }
    }
    return true;
}

void get_feedback(const char* master, const char* guess, char* feedback) {
    /*Compares a 5-digit guess against the master sequence. 
    Uses a two-pass algorithm to calculate exact matches ('x') and wrong-position matches ('o') while preventing duplicate counting. 
    The result is written out-of-order into the provided feedback buffer.*/
    bool master_used[5] = {false};
    bool guess_used[5] = {false};
    
    int x_count = 0;
    int o_count = 0;

    for (int i=0; i<5; i++) {
        if (guess[i] == master[i]) {
            x_count++;
            master_used[i] = true;
            guess_used[i] = true;
        }
    }

    for (int i=0; i<5; i++) {
        if (guess_used[i]) continue;
        
        for (int j=0; j<5; j++) { 
            if (!master_used[j] && guess[i] == master[j]) {
                o_count++;
                master_used[j] = true;
                break;
            }
        }
    }

    // Build the string
    int pos = 0;
    for (int i=0; i<x_count; i++) {
        feedback[pos++] = 'x'; 
    }
    for (int i=0; i<o_count; i++) {
        feedback[pos++] = 'o';
    }
    while (pos < 5) {
        feedback[pos++] = '-'; 
    }
    feedback[5] = '\0';
}

bool feedback_matches(const char* master, const char* guess, const char* fb) {
    char correct[6];
    get_feedback(master, guess, correct);
    int x_diff = 0;
    int o_diff = 0;
    for (int i=0; i<5; i++) {
        x_diff += (correct[i] == 'x') - (fb[i] == 'x');
        o_diff += (correct[i] == 'o') - (fb[i] == 'o');
    }
    return x_diff == 0 && o_diff == 0;
}

void reset_board(board_t* board) {
    memset(board, 0, sizeof(*board));
}

void render_board(const board_t* board, const char* title) {
    // Clear screen and move cursor to home
    printf("\033[2J\033[H");
    printf("%s\n\n", title);

    for (int i=0; i<MAX_ATTEMPTS; i++) {
        printf("%s  ", i < board->num_attempts ? board->attempts[i] : "*****");
        if (i < board->num_feedback) {
            // o yellow, x green, - red
            for (int j=0; j<5; j++) {
                char c = board->feedback[i][j];
                const char* color = (c == 'x') ? "\033[32m" : (c == 'o') ? "\033[33m" : "\033[31m";
                printf("%s%c\033[0m", color, c);
            }
        } else {
            printf("*****");
        }
        printf("\n");
    }
    printf("-----\n");
    printf("%s\n\n", board->master[0] ? board->master : "*****");
}
