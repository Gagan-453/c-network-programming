#ifndef LOGGER_H
#define LOGGER_H

#include <stdbool.h>

// Flag to track if --log is passed
extern bool logging_enabled;

// opens log.txt in append mode
void init_logger(bool enable, const char* prog_path);

// Logs an event with the exact timestamp format requested
void log_event(const char* format, ...);

// Closes the file cleanly at the end of the program
void close_logger(void);

#endif