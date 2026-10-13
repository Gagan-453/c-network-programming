#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <sys/time.h>
#include <stdbool.h>
#include <string.h>
#include "logger.h"

bool logging_enabled = false;

static FILE* log_file = NULL; // file pointer

void init_logger(bool enable, const char* prog_path) {
    logging_enabled = enable;
    if (logging_enabled) {
        // log.txt goes in the same directory as the program
        char path[1024] = "log.txt";
        const char* slash = strrchr(prog_path, '/');
        if (slash != NULL) {
            snprintf(path, sizeof(path), "%.*s/log.txt", (int)(slash - prog_path), prog_path);
        }
        log_file = fopen(path, "a");
        if (!log_file) {
            perror("Failed to open log.txt");
            logging_enabled = false; // Disable logging if file can't be opened
        } else {
            log_event("=== Mastermind Application Started ===");
        }
    }
}

void log_event(const char* format, ...) {
    if (!logging_enabled || !log_file) {
        return;
    }

    char time_buffer[30];
    struct timeval tv;
    time_t curtime;
    gettimeofday(&tv, NULL);
    curtime = tv.tv_sec;
    strftime(time_buffer, 30, "%Y-%m-%d %H:%M:%S", localtime(&curtime));

    fprintf(log_file, "[%s.%06ld] [LOG] ", time_buffer, (long)tv.tv_usec);

    // Handle the custom format arguments (like %s, %d)
    va_list args;
    va_start(args, format);
    vfprintf(log_file, format, args);
    va_end(args);

    // Add a newline at the end of the message
    fprintf(log_file, "\n");
    fflush(log_file); // Ensure the log is written immediately
}

void close_logger(void) {
    if (log_file != NULL) {
        log_event("=== Mastermind Application Closed ===");
        fclose(log_file);
        log_file = NULL;
    }
}