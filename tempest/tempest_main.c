#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>
#include "helper.h"
#include "send_recv.h"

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
    char *encoded_city = url_encode(city);

    start_timeout(10); // the 10 seconds start before connect()
    int sockfd = connect_to_server("wttr.is", "80");
    if (sockfd == -1) {
        printf("tempest: connection failed\n");
        free(encoded_city);
        return 1;
    }

    char request[512];

    snprintf(request, sizeof(request), 
            "GET /%s?0T HTTP/1.1\r\n"
            "Host: wttr.is\r\n"
            "User-Agent: curl/8.5.0\r\n"
            "Connection: close\r\n"
            "\r\n", encoded_city
    );

    free(encoded_city);

    if (send_all(sockfd, request, strlen(request)) == -1) {
        fprintf(stderr, "tempest: failed to send request\n");
        close(sockfd);
        return 1;
    }

    char *response;
    if (recv_all(sockfd, &response) == -1) {
        fprintf(stderr, "tempest: request timed out or failed\n");
        free(response);
        close(sockfd);
        return 1;
    }

    close(sockfd);

    // check for 404 error in response
    int invalid_location = (strncmp(response, "HTTP/1.1 404", 12) == 0);
    if (invalid_location && !flag_raw) {
        printf("tempest: invalid location\n");
        free(response);
        return 1;
    }

    //skip headers and print the body of the response
    char *body = strstr(response, "\r\n\r\n");
    if (body) {
        body += 4; // Move past the "\r\n\r\n"
    } 
    else {
        body = response;
    }

    char *formatted_response = format_response(request, response);

    if (flag_raw) {
        printf("%s", formatted_response);
    }
    else {
        printf("%s", body);
    }
    free(response);
    return invalid_location; // 1 for an invalid location, also with --raw
}