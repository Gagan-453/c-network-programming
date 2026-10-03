#include <stdbool.h>
#include <string.h>
#include <ctype.h>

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