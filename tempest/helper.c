#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// function to add %20 to spaces in a string
char* url_encode(const char *str) {
    if (!str) return NULL;

    int spaces = 0; // number of sapces
    for (int i = 0; str[i] != '\0'; i++) {
        if (str[i] == ' ') {
            spaces++;
        }
    }
    char *encoded = malloc(strlen(str) + (spaces * 2) + 1);
    if (!encoded) return NULL;

    int j=0;
    for (int i = 0; str[i] != '\0'; i++) {
        if (str[i] == ' ') {
            encoded[j++] = '%';
            encoded[j++] = '2';
            encoded[j++] = '0';
        } else {
            encoded[j++] = str[i];
        }
    }
    encoded[j] = '\0';
    return encoded;
}

// function to add > in front of request and < for response if --raw flag is given
char* format_response(const char *str) {
    return NULL;
}