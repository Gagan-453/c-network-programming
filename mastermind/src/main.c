#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <sys/select.h>
#include <time.h>
#include <arpa/inet.h>

#include "network.h"
#include "game.h"
#include "logger.h"
#include "protocol.h"

// Define basic states for the game loop
typedef enum {
    STATE_IDLE,
    STATE_WAITING_FOR_ACCEPT,
    STATE_PLAYING_MASTER,
    STATE_PLAYING_BREAKER
} game_state_t;

int main(int argc, char* argv[]) {
    bool use_log = false;
    bool cost_cutting = false;
    
    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--log") == 0) {
            use_log = true;
        }
        if (strcmp(argv[i], "--cost-cutting") == 0) {
            cost_cutting = true;
        }
    }
    
    if (use_log) {
        init_logger(true);
    }

    // Initialize player identity and ports
    char player_name[32];
    uint16_t tcp_port = 8080; 
    
    printf("Enter your player name: ");
    fgets(player_name, sizeof(player_name), stdin);
    player_name[strcspn(player_name, "\n")] = '\0'; 

    // Initialize networking sockets
    int udp_sock = setup_udp_broadcast_socket();
    int tcp_server_sock = setup_tcp_server_socket(tcp_port);

    // Initialize peer tracking and game state
    peer_t peers[10];
    int peer_count = 0;
    time_t last_broadcast_time = 0;
    
    game_state_t current_state = STATE_IDLE;
    int active_game_sock = -1; // Holds the TCP socket when a game is active

    printf("Mastermind Node Started! Listening on TCP %d\n", tcp_port);

    while (1) {
        fd_set read_fds;
        FD_ZERO(&read_fds);

        // Add standard input and active sockets to the read set
        FD_SET(STDIN_FILENO, &read_fds);
        FD_SET(udp_sock, &read_fds);
        FD_SET(tcp_server_sock, &read_fds);
        
        int max_fd = (udp_sock > tcp_server_sock) ? udp_sock : tcp_server_sock;

        // If we are currently in a game, we must also monitor the active game connection
        if (active_game_sock != -1) {
            FD_SET(active_game_sock, &read_fds);
            if (active_game_sock > max_fd) {
                max_fd = active_game_sock;
            }
        }

        // Set a 1-second timeout to ensure background tasks (like broadcasts) run reliably
        struct timeval timeout;
        timeout.tv_sec = 1;
        timeout.tv_usec = 0;

        int activity = select(max_fd + 1, &read_fds, NULL, NULL, &timeout);

        if (activity < 0) {
            perror("select error");
            break;
        }

        // --- BACKGROUND TIMERS ---
        time_t current_time = time(NULL);
        if (current_time - last_broadcast_time >= 2) {
            // Shout presence to the network
            send_udp_broadcast(udp_sock, tcp_port, player_name);
            
            // Remove players who haven't broadcasted in 5 seconds
            int old_count = peer_count;
            cleanup_stale_peers(peers, &peer_count, 5);
            
            // Only redraw the UI if someone was removed and we aren't in a game
            if (old_count != peer_count && current_state == STATE_IDLE) {
                print_peers(peers, peer_count);
            }
            last_broadcast_time = current_time;
        }

        // --- HANDLE USER INPUT ---
        if (FD_ISSET(STDIN_FILENO, &read_fds)) {
            char input[256];
            if (fgets(input, sizeof(input), stdin) != NULL) {
                input[strcspn(input, "\n")] = '\0';
                
                if (current_state == STATE_IDLE) {
                    int target_id;
                    if (sscanf(input, "challenge %d", &target_id) == 1) {
                        // Locate the target peer by ID
                        int peer_idx = -1;
                        for (int i = 0; i < peer_count; i++) {
                            if (peers[i].id == target_id) {
                                peer_idx = i;
                                break;
                            }
                        }

                        if (peer_idx != -1) {
                            log_event("Initiating challenge to %s", peers[peer_idx].name);
                            active_game_sock = connect_to_peer_tcp(peers[peer_idx].ip_addr, peers[peer_idx].port);
                            
                            if (active_game_sock >= 0) {
                                printf("Connected! Sending challenge request...\n");
                                // TODO: Send the challenge struct payload over TCP here
                                current_state = STATE_WAITING_FOR_ACCEPT;
                            }
                        } else {
                            printf("Invalid Player ID.\n> ");
                            fflush(stdout);
                        }
                    } else if (strcmp(input, "exit") == 0) {
                        break;
                    }
                }
                // TODO: Handle user input during active game states (typing 'yes'/'no' or guessing)
            }
        }

        // --- HANDLE INCOMING UDP DISCOVERY ---
        if (FD_ISSET(udp_sock, &read_fds)) {
            int old_count = peer_count;
            handle_incoming_udp(udp_sock, peers, &peer_count, 10);
            
            // Only redraw the UI if a NEW player joined and we aren't in a game
            if (old_count != peer_count && current_state == STATE_IDLE) {
                print_peers(peers, peer_count);
            }
        }

        // --- HANDLE INCOMING TCP CONNECTIONS ---
        if (FD_ISSET(tcp_server_sock, &read_fds)) {
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr);
            int incoming_sock = accept(tcp_server_sock, (struct sockaddr*)&client_addr, &client_len);
            
            if (incoming_sock >= 0) {
                if (current_state != STATE_IDLE) {
                    // Reject connection if already busy playing a game
                    printf("Rejected incoming connection from %s (Already in game)\n", inet_ntoa(client_addr.sin_addr));
                    close(incoming_sock);
                } else {
                    printf("\nIncoming challenge from %s! (Type 'yes' or 'no')\n> ", inet_ntoa(client_addr.sin_addr));
                    fflush(stdout);
                    active_game_sock = incoming_sock;
                    // TODO: Receive challenge packet and transition state
                }
            }
        }

        // --- HANDLE INCOMING TCP GAME DATA ---
        if (active_game_sock != -1 && FD_ISSET(active_game_sock, &read_fds)) {
            // TODO: call recv() on active_game_sock to process game packets
            // If recv() returns 0, the opponent disconnected. Reset to STATE_IDLE.
        }
    }

    // Cleanup resources before exiting
    if (active_game_sock != -1) close(active_game_sock);
    close(udp_sock);
    close(tcp_server_sock);
    close_logger();
    
    return 0;
}