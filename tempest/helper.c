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
char* format_response(const char *request,const char *str) {
    char *output_string = malloc((strlen(request) * 3) + (strlen(str) * 3) + 1);
    if (!output_string) return NULL;

    char *out = output_string;
    const char *in = request;
    while (*in) {
        *out++ = '>';
        *out++ = ' ';
        while (*in && *in != '\n') {
            *out++ = *in++;
        }
        if (*in == '\n') {
            *out++ = *in++;
        }
    }

    const char *body_start = strstr(str, "\r\n\r\n");
    if (body_start) {
        body_start += 4; // Move past the "\r\n\r\n" to the start of the body
    } else {
        body_start = str + strlen(str);
    }

    in = str;
    while (in < body_start) {
        *out++ = '<';
        *out++ = ' ';
        while (in < body_start && *in != '\n') {
            *out++ = *in++;
        }
        if (in < body_start && *in == '\n') {
            *out++ = *in++;
        }
    }
    while (*in) {
        *out++ = *in++;
    }

    *out = '\0';
    return output_string;

}