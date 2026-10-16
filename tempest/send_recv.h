#ifndef SEND_RECV_H
#define SEND_RECV_H

#include <stddef.h>

int send_all(int sockfd, const char *buf, size_t len);
int recv_all(int sockfd, char** response);
void start_timeout(int seconds);

#endif 