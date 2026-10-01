#include <arpa/inet.h>
#include <sys/socket.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "protocol.h"
#include "network.h"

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

void handle_incoming_udp(int udp_sock, peer_t* peers, int* peer_count, int max_peers) {
    /*select() will tell our main() loop whenever data arrives on udp_sock. When that happens, main() calls this function.*/
    struct sockaddr_in src_addr;
    socklen_t addrlen = sizeof(src_addr);
    udp_broadcast_t recv_msg;
    if (recvfrom(udp_sock, &recv_msg, sizeof(recv_msg), 0, (struct sockaddr*) &src_addr, &addrlen) < 0) {
        perror("recvfrom failed");
        return;
    }

    // Check if the received message has the correct magic number
    if (ntohl(recv_msg.magic) != MAGIC_PACKET) {
        return;
    }

    char* sender_ip = inet_ntoa(src_addr.sin_addr);  // Transforms a 32-bit in_addr structure into a human-readable IP addres
    // Check if the peer is already in the list
    for (int i = 0; i < *peer_count; i++) {
        if (strcmp(peers[i].name, recv_msg.name) == 0 && strcmp(peers[i].ip_addr, sender_ip) == 0) {
            peers[i].last_seen = time(NULL); // Update their timestamp
            return;
        }
    }

    // add new peer if there's space
    if (*peer_count < max_peers) {
        peers[*peer_count].id = *peer_count + 1;
        strncpy(peers[*peer_count].name, recv_msg.name, sizeof(peers[*peer_count].name) - 1);
        peers[*peer_count].name[sizeof(peers[*peer_count].name) - 1] = '\0';

        strncpy(peers[*peer_count].ip_addr, sender_ip, sizeof(peers[*peer_count].ip_addr) - 1);
        peers[*peer_count].ip_addr[sizeof(peers[*peer_count].ip_addr) - 1] = '\0';

        peers[*peer_count].port = ntohs(recv_msg.port);
        peers[*peer_count].last_seen = time(NULL);
        (*peer_count)++;
    }
}

void cleanup_stale_peers(peer_t* peers, int* peer_count, int timeout_seconds) {
    time_t current_time = time(NULL);
    for (int i = 0; i < *peer_count; ) {
        if (difftime(current_time, peers[i].last_seen) > timeout_seconds) {
            // Remove stale peer by shifting the array
            for (int j = i; j < *peer_count - 1; j++) {
                peers[j] = peers[j + 1];
            }
            (*peer_count)--;
        } else {
            i++;
        }
    }
}

void print_peers(const peer_t* peers, int peer_count) {
    // Clear screen and move cursor to home
    printf("\033[2J\033[H"); 
    printf("Players Online:\n");

    // Formatted header to perfectly match the data row
    printf("%-8s %-12s %-15s %-7s %s\n", "ID", "Name", "IP Addr", "Port", "Last Seen");
    
    for (int i = 0; i < peer_count; i++) {
        printf("%-8d %-12s %-15s %-7d %d s. ago\n", 
            peers[i].id, 
            peers[i].name, 
            peers[i].ip_addr, 
            peers[i].port, 
            (int)difftime(time(NULL), peers[i].last_seen));
    }

    printf("____________________________________________________\n");
    printf("> ");
    
    // Force the "> " to render on the screen immediately
    fflush(stdout); 
}

int setup_tcp_server_socket(uint16_t port) {
    /* When the game starts, it needs to open a TCP socket and wait for someone to challenge it*/
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }

    int enable = 1;
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)) < 0) {
        perror("setsockopt SO_REUSEADDR failed");
        exit(EXIT_FAILURE);
    }

    // struct used to define an IP address and Port
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind failed");
        exit(EXIT_FAILURE);
    }

    // Tell the OS to listen for incoming connections.
    // 5 is the maximum number of queued connections (backlog)
    if (listen(sock, 5) < 0) {
        perror("listen failed");
        exit(EXIT_FAILURE);
    }

    return sock;

}

int connect_to_peer_tcp(const char* ip, uint16_t port) {
    /* Client function to connect to a peer */
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        return -1;
    }

    struct sockaddr_in peer_addr;
    memset(&peer_addr, 0, sizeof(peer_addr));
    peer_addr.sin_family = AF_INET;
    peer_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &peer_addr.sin_addr) <= 0) {
        perror("inet_pton failed");
        close(sock);
        return -1;
    }
    
    if (connect(sock, (struct sockaddr*)&peer_addr, sizeof(peer_addr)) < 0) {
        perror("connect failed");
        close(sock);
        return -1;
    }

    return sock;
}