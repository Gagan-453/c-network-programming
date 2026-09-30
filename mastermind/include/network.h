#ifndef NETWORK_H
#define NETWORK_H

#include <stdint.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>

// Struct to keep track of discovered players on the LAN
typedef struct {
    int id; //id for UI selection
    char name[32]; // Player's name
    char ip_addr[INET_ADDRSTRLEN]; // String representation of the source IP
    uint16_t port; // port
    time_t last_seen; // Timestamp of the last received broadcast
} peer_t;

// --- UDP Discovery Functions ---
int setup_udp_broadcast_socket(void);
void send_udp_broadcast(int udp_sock, uint16_t tcp_port, const char* name);
void handle_incoming_udp(int udp_sock, peer_t* peers, int* peer_count, int max_peers);
void cleanup_stale_peers(peer_t* peers, int* peer_count, int timeout_seconds);
void print_peers(const peer_t* peers, int peer_count);

// --- TCP Connection Functions ---
int setup_tcp_server_socket(uint16_t port);

#endif