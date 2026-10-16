#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <net/if.h>
#include <ifaddrs.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include "protocol.h"
#include "network.h"
#include "logger.h"

#define UDP_BROADCAST_PORT 9000
#define MAX_INTERFACES 16
#define MAX_LISTED_PEERS 10

static int next_peer_id = 1;
bool cost_cutting_mode = false;

// Local IPv4 addresses (to recognise our own broadcasts) and the broadcast address of every interface
static struct in_addr local_ips[MAX_INTERFACES];
static int local_ip_count = 0;
static struct in_addr broadcast_ips[MAX_INTERFACES];
static int broadcast_ip_count = 0;

static void load_interfaces(void) {
    struct ifaddrs* ifaddr;
    local_ip_count = 0;
    broadcast_ip_count = 0;
    if (getifaddrs(&ifaddr) < 0) {
        return;
    }
    for (struct ifaddrs* ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr == NULL || ifa->ifa_addr->sa_family != AF_INET || !(ifa->ifa_flags & IFF_UP)) {
            continue;
        }
        if (local_ip_count < MAX_INTERFACES) {
            local_ips[local_ip_count++] = ((struct sockaddr_in*)(void*)ifa->ifa_addr)->sin_addr;
        }
        if ((ifa->ifa_flags & IFF_BROADCAST) && !(ifa->ifa_flags & IFF_LOOPBACK) &&
            ifa->ifa_broadaddr != NULL && broadcast_ip_count < MAX_INTERFACES) {
            broadcast_ips[broadcast_ip_count++] = ((struct sockaddr_in*)(void*)ifa->ifa_broadaddr)->sin_addr;
        }
    }
    freeifaddrs(ifaddr);
}

static bool is_local_ip(struct in_addr addr) {
    for (int i = 0; i < local_ip_count; i++) {
        if (local_ips[i].s_addr == addr.s_addr) {
            return true;
        }
    }
    return false;
}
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

    #ifdef SO_REUSEPORT
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEPORT, &enable, sizeof(enable)) < 0) {
        perror("setsockopt SO_REUSEPORT failed");
        exit(EXIT_FAILURE);
    }
    #endif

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
   broadcast_msg.magic = htonl(cost_cutting_mode ? MAGIC_PACKET_CC : MAGIC_PACKET);
   broadcast_msg.port = htons(listen_port);
   strncpy(broadcast_msg.name, name, sizeof(broadcast_msg.name) - 1);
   broadcast_msg.name[sizeof(broadcast_msg.name) - 1] = '\0';

   struct sockaddr_in send_addr;
   memset(&send_addr, 0, sizeof(send_addr));
   send_addr.sin_family = AF_INET;
   send_addr.sin_port = htons(UDP_BROADCAST_PORT);
   send_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);

   if (sendto(udp_sock, &broadcast_msg, sizeof(broadcast_msg), 0, (struct sockaddr*)&send_addr, sizeof(send_addr)) < 0) {
       log_event("sendto failed: %s", strerror(errno));
       //exit(EXIT_FAILURE);
   } else {
       log_event("Sent UDP broadcast to 255.255.255.255: name=%s port=%d", name, listen_port);
   }

   // 255.255.255.255 only goes out of the default interface on macOS, so also send to each interface's broadcast address
   load_interfaces();
   for (int i = 0; i < broadcast_ip_count; i++) {
       send_addr.sin_addr = broadcast_ips[i];
       if (sendto(udp_sock, &broadcast_msg, sizeof(broadcast_msg), 0, (struct sockaddr*)&send_addr, sizeof(send_addr)) < 0) {
           log_event("sendto %s failed: %s", inet_ntoa(broadcast_ips[i]), strerror(errno));
       } else {
           log_event("Sent UDP broadcast to %s: name=%s port=%d", inet_ntoa(broadcast_ips[i]), name, listen_port);
       }
   }
}

bool handle_incoming_udp(int udp_sock, peer_t* peers, int* peer_count, int max_peers, uint16_t self_port) {
    /*select() will tell our main() loop whenever data arrives on udp_sock. When that happens, main() calls this function.*/
    struct sockaddr_in src_addr;
    socklen_t addrlen = sizeof(src_addr);
    udp_broadcast_t recv_msg;
    ssize_t bytes = recvfrom(udp_sock, &recv_msg, sizeof(recv_msg), 0, (struct sockaddr*) &src_addr, &addrlen);
    if (bytes < 0) {
        perror("recvfrom failed");
        return false;
    }

    // Check if the received message has the correct magic number
    if (bytes != sizeof(recv_msg) || ntohl(recv_msg.magic) != (cost_cutting_mode ? MAGIC_PACKET_CC : MAGIC_PACKET)) {
        log_event("Ignored UDP packet from %s (not from this program)", inet_ntoa(src_addr.sin_addr));
        return false;
    }
    recv_msg.name[sizeof(recv_msg.name) - 1] = '\0';

    char* sender_ip = inet_ntoa(src_addr.sin_addr);  // Transforms a 32-bit in_addr structure into a human-readable IP addres
    uint16_t sender_port = ntohs(recv_msg.port);

    // Ignore our own broadcast
    if (sender_port == self_port && is_local_ip(src_addr.sin_addr)) {
        return false;
    }
    log_event("Received UDP broadcast from %s: name=%s port=%d", sender_ip, recv_msg.name, sender_port);

    // Check if the peer is already in the list
    for (int i = 0; i < *peer_count; i++) {
        if (strcmp(peers[i].name, recv_msg.name) == 0 && strcmp(peers[i].ip_addr, sender_ip) == 0 && peers[i].port == sender_port) {
            peers[i].last_seen = time(NULL); // Update their timestamp
            return true;
        }
    }

    // add new peer if there's space
    if (*peer_count < max_peers) {
        peers[*peer_count].id = next_peer_id++;
        strncpy(peers[*peer_count].name, recv_msg.name, sizeof(peers[*peer_count].name) - 1);
        peers[*peer_count].name[sizeof(peers[*peer_count].name) - 1] = '\0';

        strncpy(peers[*peer_count].ip_addr, sender_ip, sizeof(peers[*peer_count].ip_addr) - 1);
        peers[*peer_count].ip_addr[sizeof(peers[*peer_count].ip_addr) - 1] = '\0';

        peers[*peer_count].port = sender_port;
        peers[*peer_count].last_seen = time(NULL);
        (*peer_count)++;
    }
    return true;
}

void cleanup_stale_peers(peer_t* peers, int* peer_count, int timeout_seconds) {
    time_t current_time = time(NULL);
    for (int i = 0; i < *peer_count; ) {
        if (difftime(current_time, peers[i].last_seen) > timeout_seconds) {
            // Remove stale peer by shifting the array
            log_event("Removed %s (no broadcast for %d seconds)", peers[i].name, timeout_seconds);
            for (int j = i; j < *peer_count - 1; j++) {
                peers[j] = peers[j + 1];
            }
            (*peer_count)--;
        } else {
            i++;
        }
    }
}

// Prints the player list. It always takes the same number of lines, so the "> " prompt
// under it is always on the same row of the screen
static void print_peer_list(const peer_t* peers, int peer_count, const char* status) {
    printf("Players Online:\033[K\n");

    // Formatted header to perfectly match the data row
    printf("%-8s %-12s %-15s %-7s %s\033[K\n", "ID", "Name", "IP Addr", "Port", "Last Seen");
    
    for (int i = 0; i < MAX_LISTED_PEERS; i++) {
        if (i >= peer_count) {
            printf("\033[K\n");
            continue;
        }
        printf("%-8d %-12s %-15s %-7d %d s. ago\033[K\n", 
            peers[i].id, 
            peers[i].name, 
            peers[i].ip_addr, 
            peers[i].port, 
            (int)difftime(time(NULL), peers[i].last_seen));
    }

    printf("----------------------------------------------------\033[K\n");
    printf("%s\033[K\n", status != NULL ? status : "");
}

void print_peers(const peer_t* peers, int peer_count, const char* status) {
    // Clear screen and move cursor to home
    printf("\033[2J\033[H"); 
    print_peer_list(peers, peer_count, status);
    printf("> ");
    
    // Force the "> " to render on the screen immediately
    fflush(stdout); 
}

void refresh_peers(const peer_t* peers, int peer_count, const char* status) {
    // Save the cursor (it is on the prompt line, after whatever the user is typing),
    // redraw the list from the top of the screen, then put the cursor back
    printf("\0337\033[H");
    print_peer_list(peers, peer_count, status);
    printf("\0338");
    fflush(stdout);
}

int setup_tcp_server_socket(uint16_t* port) {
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
    server_addr.sin_port = htons(*port); // 0 lets the OS pick a free port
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

    // Find out which port the OS gave us
    socklen_t addr_len = sizeof(server_addr);
    if (getsockname(sock, (struct sockaddr*)&server_addr, &addr_len) < 0) {
        perror("getsockname failed");
        exit(EXIT_FAILURE);
    }
    *port = ntohs(server_addr.sin_port);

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
    
    // Non-blocking connect with a 3 second timeout, so a firewall dropping packets can't freeze the game
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int result = connect(sock, (struct sockaddr*)&peer_addr, sizeof(peer_addr));
    if (result < 0 && errno == EINPROGRESS) {
        fd_set write_fds;
        FD_ZERO(&write_fds);
        FD_SET(sock, &write_fds);
        struct timeval timeout = {3, 0};
        if (select(sock + 1, NULL, &write_fds, NULL, &timeout) == 1) {
            int error = 0;
            socklen_t len = sizeof(error);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &len);
            errno = error;
            result = (error == 0) ? 0 : -1;
        } else {
            errno = ETIMEDOUT;
        }
    }
    if (result < 0) {
        perror("connect failed");
        log_event("TCP connect to %s:%d failed: %s", ip, port, strerror(errno));
        close(sock);
        return -1;
    }
    fcntl(sock, F_SETFL, flags);

    configure_game_socket(sock);
    log_event("TCP connected to %s:%d", ip, port);
    return sock;
}

void configure_game_socket(int sock) {
    int enable = 1;
    // Send small packets immediately
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &enable, sizeof(enable));

    // TCP keepalive: if the other machine goes away without closing the socket
    // (Wi-Fi lost, laptop sleeps), recv() fails after about 5 seconds
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &enable, sizeof(enable));
    int idle = 2, interval = 1, count = 3;
#if defined(TCP_KEEPIDLE)
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
#elif defined(TCP_KEEPALIVE)
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPALIVE, &idle, sizeof(idle));
#endif
#ifdef TCP_KEEPINTVL
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
#endif
#ifdef TCP_KEEPCNT
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
#endif
    (void)idle; (void)interval; (void)count;
}