#ifndef NETWORK_H
#define NETWORK_H

#include <stdint.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <stdbool.h>

// Struct to keep track of discovered players on the LAN
typedef struct {
    int id; //id for UI selection
    char name[32]; // Player's name
    char ip_addr[INET_ADDRSTRLEN]; // String representation of the source IP
    uint16_t port; // port
    time_t last_seen; // Timestamp of the last received broadcast
} peer_t;

//flags
extern bool cost_cutting_mode;
extern bool logging_enabled;

// UDP Discovery Functions
int setup_udp_broadcast_socket(void);
void send_udp_broadcast(int udp_sock, uint16_t tcp_port, const char* name);
bool handle_incoming_udp(int udp_sock, peer_t* peers, int* peer_count, int max_peers, uint16_t self_port);
void cleanup_stale_peers(peer_t* peers, int* peer_count, int timeout_seconds);

//TCP Connection Functions
int setup_tcp_server_socket(uint16_t* port);
int connect_to_peer_tcp(const char* ip, uint16_t port);
void configure_game_socket(int sock);

// COST CUTTING FUNCTIONS
int setup_udp_game_socket(uint16_t port);
int send_reliable_udp(int sock, struct sockaddr_in* dest, const void* data, int len);
int recv_reliable_udp(int sock, struct sockaddr_in* src, void* buffer, int max_len);

void print_peers(const peer_t* peers, int peer_count, const char* status);
// Redraws only the list, without touching the line the user is typing on
void refresh_peers(const peer_t* peers, int peer_count, const char* status);

#endif