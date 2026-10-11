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

char secret_sequence[6] = {0};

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

        // handle user input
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
                                // Send the challenge struct payload over TCP
                                game_packet_header_t req;
                                req.opcode = CMD_CHALLENGE_REQ;
                                req.payload_len = 0;
                                send(active_game_sock, &req, sizeof(req), 0);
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
                

                // answer the challenge (Y/N)
                if (active_game_sock != -1 && current_state == STATE_IDLE) {
                    if (strcmp(input, "yes") == 0) {
                        game_packet_header_t res;
                        res.opcode = CMD_CHALLENGE_RES;
                        res.payload_len = 1; 
                        
                        // Send the header, then send the payload 'Y'
                        send(active_game_sock, &res, sizeof(res), 0);
                        send(active_game_sock, "Y", 1, 0);
                        
                        current_state = STATE_PLAYING_MASTER;
                        printf("Challenge accepted! You are the Mastermind.\nWait for the breaker to guess.\n> ");
                        fflush(stdout);
                        
                    } else if (strcmp(input, "no") == 0) {
                        game_packet_header_t res;
                        res.opcode = CMD_CHALLENGE_RES;
                        res.payload_len = 1; 
                        
                        send(active_game_sock, &res, sizeof(res), 0);
                        send(active_game_sock, "N", 1, 0);
                        
                        close(active_game_sock);
                        active_game_sock = -1;
                        printf("Challenge rejected.\n> ");
                        fflush(stdout);
                    }
                }
                else if (current_state == STATE_PLAYING_MASTER) {
                    if (strlen(secret_sequence) == 0) {
                        if (validate_sequence(input)) {
                            strcpy(secret_sequence, input);
                            printf("Secret sequence set! Waiting for feedback...\n> ");
                            fflush(stdout);
                        }
                        else {
                            printf("Invalid sequence. Please enter a valid 5-digit sequence.\n> ");
                            fflush(stdout);
                        }
                    }
                }
                else if (current_state == STATE_PLAYING_BREAKER) {
                    if (validate_sequence(input)) {
                        // Send the guess to the Mastermind
                        game_packet_header_t guess_pkt;
                        guess_pkt.opcode = CMD_GUESS;
                        guess_pkt.payload_len = 5; 
                        
                        send(active_game_sock, &guess_pkt, sizeof(guess_pkt), 0);
                        send(active_game_sock, input, 5, 0);
                        
                    }
                    else {
                        printf("Invalid guess. Please enter a valid 5-digit sequence.\n> ");
                        fflush(stdout);
                    }
                }
            }
        }

        //HANDLE INCOMING UDP DISCOVERY
        if (FD_ISSET(udp_sock, &read_fds)) {
            int old_count = peer_count;
            handle_incoming_udp(udp_sock, peers, &peer_count, 10);
            
            // Only redraw the UI if a NEW player joined and we aren't in a game
            if (old_count != peer_count && current_state == STATE_IDLE) {
                print_peers(peers, peer_count);
            }
        }

        //HANDLE INCOMING TCP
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
                    active_game_sock = incoming_sock;
                }
            }
        }

        // --- HANDLE INCOMING TCP GAME DATA ---
        if (active_game_sock != -1 && FD_ISSET(active_game_sock, &read_fds)) {
            // If recv() returns 0, the opponent disconnected. Reset to STATE_IDLE.
            game_packet_header_t header;
            int bytes_received = recv(active_game_sock, &header, sizeof(header), 0);

            if (bytes_received<=0) {
                printf("\n[Network] Opponent disconnected.\n> ");
                close(active_game_sock);
                active_game_sock = -1;
                current_state = STATE_IDLE;
            }
            else {
                //Read the payload
                char payload[256] = {0};
                if (header.payload_len>0) {
                    recv(active_game_sock, payload, header.payload_len, 0);
                }

                // route the packet based on opcode
                if (header.opcode == CMD_CHALLENGE_REQ) {
                    printf("\nIncoming challenge! Type 'yes' to accept or 'no' to reject.\n> ");
                    fflush(stdout);

                }
                else if (header.opcode == CMD_CHALLENGE_RES) {
                    if (payload[0] == 'Y') {
                        current_state = STATE_PLAYING_BREAKER;
                        printf("\nChallenge accepted! You are the Breaker.\nMake your guess first 5-digit guess:\n> ");
                        fflush(stdout);
                    }
                    else {
                        printf("\nChallenge rejected.\n> ");
                        close(active_game_sock);
                        active_game_sock = -1;
                        current_state = STATE_IDLE;
                        fflush(stdout);
                    }
                }
                else if (header.opcode == CMD_GUESS) {
                    payload[5] = '\0'; // Guarantee null-termination
                    printf("\nBreaker guessed: %s\n", payload);

                    char feedback[6];
                    get_feedback(secret_sequence, payload, feedback);
                    printf("Calculated feedback: %s\n> ", feedback);
                    fflush(stdout);

                    // send the feedback back to the breaker
                    game_packet_header_t fb_hdr;
                    fb_hdr.opcode = CMD_FEEDBACK;
                    fb_hdr.payload_len = 5;
                    send(active_game_sock, &fb_hdr, sizeof(fb_hdr), 0);
                    send(active_game_sock, feedback, 5, 0);

                    //If they got it right, end the game!
                    if (strcmp(feedback, "xxxxx") == 0) {
                        printf("\nThey broke the code! Game Over.\n> ");
                        fflush(stdout);
                        close(active_game_sock);
                        active_game_sock = -1;
                        current_state = STATE_IDLE;
                        secret_sequence[0] = '\0'; // Reset the secret for the next game
                    }

                }
                else if (header.opcode == CMD_FEEDBACK) {
                    payload[5] = '\0';
                    printf("\nFeedback: %s\n", payload);
                    
                    if (strcmp(payload, "xxxxx") == 0) {
                        printf("You cracked it! Game Over.\n> ");
                        close(active_game_sock);
                        active_game_sock = -1;
                        current_state = STATE_IDLE;
                    } else {
                        printf("Enter next guess:\n> ");
                    }
                    fflush(stdout);
                }
                else if (header.opcode == CMD_GAME_OVER || header.opcode == CMD_DISCONNECT){
                    printf("\nOpponent ended the game.\n> ");
                            fflush(stdout);
                            close(active_game_sock);
                            active_game_sock = -1;
                            current_state = STATE_IDLE;
                }
                else {
                    printf("\nInvalid header opcode.\n>");
                    fflush(stdout);
                }
            }
        }
    }

    // Cleanup resources before exiting
    if (active_game_sock != -1) close(active_game_sock);
    close(udp_sock);
    close(tcp_server_sock);
    close_logger();
    
    return 0;
}