#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>

int connect_to_server(const char *hostname, const char *port) {
    struct addrinfo hints, *res;
    int sockfd;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC; // IPv4 or IPv6
    hints.ai_socktype = SOCK_STREAM; //TCP

    if (getaddrinfo(hostname, port, &hints, &res) != 0) {
        return -1;
    }

    sockfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sockfd == -1) return -1;

    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;

    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
    setsockopt(sockfd, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout));

    if (connect(sockfd, res->ai_addr, res->ai_addrlen) == -1) {
        close(sockfd);
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res);
    return sockfd;

}

int main(int argc, char *argv[]) {
    int flag_raw = 0;

    if (argc<2) {
        printf("tempest: missing arguments\n");
        return 1;
    }
    if (argc>3) {
        printf("tempest: too many arguments\n");
        return 1;
    }
    else if (argc == 3) {
        if (strcmp(argv[2], "--raw")!=0) {
            printf("tempest: too many arguments\n");
            return 1;
        }
        else flag_raw = 1;
    }
    char *city = argv[1];
    return 0;
}