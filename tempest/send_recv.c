#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#include <sys/time.h>
#include <string.h>
#include <poll.h>

static struct timeval deadline; // when the whole request must be finished

// starts the countdown for the whole request
void start_timeout(int seconds) {
    gettimeofday(&deadline, NULL);
    deadline.tv_sec += seconds;
}

// milliseconds left until the deadline (0 if it has passed)
static int remaining_ms(void) {
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (deadline.tv_sec - now.tv_sec) * 1000 + (deadline.tv_usec - now.tv_usec) / 1000;
    return ms > 0 ? (int)ms : 0;
}


// loop and send till requested bytes are fully sent
int send_all(int sockfd, const char *buf, size_t len) {
    size_t total = 0;
    int n;

    while (total<len) {
        n = send(sockfd, buf+total, len-total, 0);
        if (n==-1) return -1;
        total+=n; // number of bytes sent
    }
    return 0;
}

int recv_all(int sockfd, char** response) {
    size_t chunksize = 4096;
    char chunk[chunksize];
    char *full_buffer = NULL;
    size_t total_received = 0;
    ssize_t bytes_read = 0;

    struct pollfd pfd = { sockfd, POLLIN, 0 };
    while (1) {
        // wait for data, but only for what is left of the 10 seconds
        if (poll(&pfd, 1, remaining_ms()) <= 0) {
            bytes_read = -1; // timed out
            break;
        }
        bytes_read = recv(sockfd, chunk, chunksize, 0);
        if (bytes_read <= 0) break;

        char *temp = realloc(full_buffer, total_received+bytes_read+1);
        full_buffer = temp;
        memcpy(full_buffer+total_received, chunk, bytes_read); // append the chunk to main buffer
        total_received+=bytes_read;
    }
    if (full_buffer == NULL) full_buffer = calloc(1, 1); // nothing was received
    full_buffer[total_received] = '\0';
    
    *response = full_buffer;
    return (bytes_read==-1) ? -1 : 0;
    
}