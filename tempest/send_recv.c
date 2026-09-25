#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#include <sys/time.h>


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

    while ((bytes_read = recv(sockfd, chunk, chunksize, 0)) > 0) {
        char *temp = realloc(full_buffer, total_received+bytes_read+1);
        full_buffer = temp;
        mem_cpy(full_buffer+total_received, chunk, bytes_read); // append the chunk to main buffer
        total_received+=bytes_read;
    }
    full_buffer[total_received] = '\0';
    
    return (bytes_read==-1) ? -1 : 0;
    
}