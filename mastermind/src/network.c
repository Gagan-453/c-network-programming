#include <arpa/inet.h>
#include <sys/socket.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "protocol.h"

#define UDP_BROADCAST_PORT 9000
int setup_udp_broadcast_socket(void) {
    /* Initialize the UDP socket for shouting presence to the network and listening*/
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {    
        perror("socket");
        exit(EXIT_FAILURE);
    }

    int enable = 1;
    // Enable Broadcasting
    if (setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &enable, sizeof(enable)) < 0) {
        perror("setsockopt SO_BROADCAST failed");
        exit(EXIT_FAILURE);
    }

    // Enable Address Reusing (Prevents "Port in use" errors during testing)
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)) < 0) {
        perror("setsockopt SO_REUSEADDR failed");
        exit(EXIT_FAILURE);
    }

    //struct used to define an IP address and Port
    struct sockaddr_in recv_addr;

    memset(&recv_addr, 0, sizeof(recv_addr)); 

    // Configure the address family, port, and IP
    recv_addr.sin_family = AF_INET;
    recv_addr.sin_port = htons(UDP_BROADCAST_PORT); // Internet expects numbers in Big-endian. htons() takes care of this for us.
    recv_addr.sin_addr.s_addr = htonl(INADDR_ANY); // like htons() but for 32-bit numbers. INADDR_ANY means "any IP address on this machine"

    if (bind(sock, (struct sockaddr*)&recv_addr, sizeof(recv_addr)) < 0) {
        perror("bind failed");
        exit(EXIT_FAILURE);
    }
    return sock;
}


void send_udp_broadcast(int udp_sock, uint16_t listen_port, const char* name) {
    /* This is called every 2 seconds
        It grabs name and port, adds magic_packet identifier and sends a UDP broadcast to the network
    */
   udp_broadcast_t broadcast_msg;
   broadcast_msg.magic = htonl(MAGIC_PACKET);
   broadcast_msg.port = htons(listen_port);
   strncpy(broadcast_msg.name, name, sizeof(broadcast_msg.name) - 1);
   broadcast_msg.name[sizeof(broadcast_msg.name) - 1] = '\0';

   struct sockaddr_in send_addr;
   memset(&send_addr, 0, sizeof(send_addr));
   send_addr.sin_family = AF_INET;
   send_addr.sin_port = htons(UDP_BROADCAST_PORT);
   send_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);

   if (sendto(udp_sock, &broadcast_msg, sizeof(broadcast_msg), 0, (struct sockaddr*)&send_addr, sizeof(send_addr)) < 0) {
       perror("sendto failed");
       //exit(EXIT_FAILURE);
   }
}