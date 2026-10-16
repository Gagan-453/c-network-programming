#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <signal.h>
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
    STATE_CHALLENGE_RECEIVED,
    STATE_PLAYING_MASTER,
    STATE_PLAYING_BREAKER,
    STATE_GAME_OVER
} game_state_t;

// Game state shared by both players
char opponent_name[32] = {0};
board_t board;
bool game_started = false;      // codebreaker: master sequence has been set
bool awaiting_feedback = false; // an attempt has been made and its feedback hasn't arrived yet

// Draws the board and tells the player what to do next
void show_board(game_state_t state) {
    char title[96];
    bool is_master = state == STATE_PLAYING_MASTER || strlen(secret_sequence) > 0;
    snprintf(title, sizeof(title), "Mastermind vs %s (you are the %s)", opponent_name,
             is_master ? "mastermind" : "codebreaker");
    render_board(&board, title);

    if (state == STATE_PLAYING_MASTER) {
        if (strlen(secret_sequence) == 0) {
            printf("Enter the master sequence (5 digits):\n> ");
        } else if (awaiting_feedback) {
            printf("%s's attempt %d: %s\nEnter the feedback (5 characters of x, o, -):\n> ",
                   opponent_name, board.num_attempts, board.attempts[board.num_attempts - 1]);
        } else {
            printf("Waiting for %s's attempt...\n", opponent_name);
        }
    } else if (state == STATE_PLAYING_BREAKER) {
        if (!game_started) {
            printf("Waiting for %s to set the master sequence...\n", opponent_name);
        } else if (awaiting_feedback) {
            printf("Waiting for feedback...\n");
        } else if (board.num_attempts < MAX_ATTEMPTS &&
                   (board.num_feedback == 0 || strcmp(board.feedback[board.num_feedback - 1], "xxxxx") != 0)) {
            printf("Enter attempt %d of %d:\n> ", board.num_attempts + 1, MAX_ATTEMPTS);
        }
    }
    fflush(stdout);
}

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
    cost_cutting_mode = cost_cutting;

    if (use_log) {
        init_logger(true, argv[0]);
    }

    // Writing to a socket the opponent has closed must not kill the program
    signal(SIGPIPE, SIG_IGN);
    // No stdio buffering on stdin, so select() always sees the lines that are left
    setvbuf(stdin, NULL, _IONBF, 0);

    // Initialize player identity and ports
    char player_name[32] = {0};
    //uint16_t tcp_port = 8080; 

    while (strlen(player_name) == 0) {
        printf("Enter your player name: ");
        fflush(stdout);
        if (fgets(player_name, sizeof(player_name), stdin) == NULL) {
            return 0;
        }
        if (strchr(player_name, '\n') == NULL) {
            int c;
            while ((c = getchar()) != '\n' && c != EOF); // name too long, drop the rest of the line
        }
        player_name[strcspn(player_name, "\r\n")] = '\0';
    }
    log_event("Player name: %s", player_name);

    uint16_t tcp_port = 0;

    // Initialize networking sockets
    int udp_sock = setup_udp_broadcast_socket();
    // with --cost-cutting this is the UDP socket used for all game messages instead
    int tcp_server_sock = cost_cutting ? setup_udp_game_socket(&tcp_port) : setup_tcp_server_socket(&tcp_port);

    // Initialize peer tracking and game state
    peer_t peers[10];
    int peer_count = 0;
    time_t last_broadcast_time = 0;
    time_t last_redraw_time = 0;
    char status[128] = "";

    game_state_t current_state = STATE_IDLE;
    int active_game_sock = -1; // Holds the TCP socket when a game is active

    printf("Mastermind Node Started! Listening on %s %d\n", cost_cutting ? "UDP" : "TCP", tcp_port);
    log_event("Listening on %s port %d", cost_cutting ? "UDP" : "TCP", tcp_port);
    print_peers(peers, peer_count, status);

    while (1) {
        if (cost_cutting) {
            // send what the game wrote, retransmit unACKed chunks, heartbeats, detect dead connections
            rudp_tick();
        }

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
        if (cost_cutting && rudp_pending()) {
            // chunks are waiting for an ACK: wake up often enough to retransmit after 0.1 s
            timeout.tv_sec = 0;
            timeout.tv_usec = 10000;
        }

        int activity = select(max_fd + 1, &read_fds, NULL, NULL, &timeout);

        if (activity < 0) {
            perror("select error");
            break;
        }

        // --- BACKGROUND TIMERS ---
        time_t current_time = time(NULL);
        if (current_time - last_broadcast_time >= 2 &&
            (current_state == STATE_IDLE || current_state == STATE_WAITING_FOR_ACCEPT || current_state == STATE_CHALLENGE_RECEIVED)) {
            // Shout presence to the network (not during a game)
            send_udp_broadcast(udp_sock, tcp_port, player_name);
            last_broadcast_time = current_time;
        }

        // Remove players who haven't broadcasted in 5 seconds
        int old_count = peer_count;
        cleanup_stale_peers(peers, &peer_count, 5);

        // Only redraw the UI if someone was removed and we aren't in a game
        if (old_count != peer_count && current_state == STATE_IDLE) {
            refresh_peers(peers, peer_count, status);
        }

        // Update "Last Seen" every second
        if (current_state == STATE_IDLE && current_time != last_redraw_time) {
            refresh_peers(peers, peer_count, status);
            last_redraw_time = current_time;
        }

        // handle user input
        if (FD_ISSET(STDIN_FILENO, &read_fds)) {
            char input[256];
            if (fgets(input, sizeof(input), stdin) != NULL) {
                input[strcspn(input, "\r\n")] = '\0';
                log_event("User input: %s", input);

                if (current_state == STATE_IDLE) {
                    status[0] = '\0';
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
                            if (cost_cutting) {
                                // opens a reliable UDP connection, used exactly like the TCP socket
                                active_game_sock = rudp_connect(peers[peer_idx].ip_addr, peers[peer_idx].port);
                            } else {
                                active_game_sock = connect_to_peer_tcp(peers[peer_idx].ip_addr, peers[peer_idx].port);
                            }

                            if (active_game_sock >= 0) {
                                printf("Connected! Sending challenge request...\n");
                                // Send the challenge struct payload over TCP
                                strcpy(opponent_name, peers[peer_idx].name);
                                game_packet_header_t req;
                                req.opcode = CMD_CHALLENGE_REQ;
                                req.payload_len = htons(strlen(player_name));
                                send(active_game_sock, &req, sizeof(req), 0);
                                send(active_game_sock, player_name, strlen(player_name), 0);
                                log_event("Sent CHALLENGE_REQ to %s", opponent_name);
                                current_state = STATE_WAITING_FOR_ACCEPT;
                                printf("Waiting for %s to accept...\n", opponent_name);
                                fflush(stdout);
                            }
                            else {
                                snprintf(status, sizeof(status), "Could not connect to %s.", peers[peer_idx].name);
                                print_peers(peers, peer_count, status);
                            }
                        } else {
                            snprintf(status, sizeof(status), "Invalid Player ID.");
                            print_peers(peers, peer_count, status);
                        }
                    } else if (strcmp(input, "exit") == 0) {
                        break;
                    } else if (strlen(input) == 0) {
                        print_peers(peers, peer_count, status);
                    } else {
                        snprintf(status, sizeof(status), "Unknown command. Use 'challenge <ID>' or 'exit'.");
                        print_peers(peers, peer_count, status);
                    }
                }


                // answer the challenge (Y/N)
                else if (current_state == STATE_CHALLENGE_RECEIVED) {
                    if (strlen(opponent_name) == 0) {
                        // the challenge request hasn't arrived yet
                    }
                    else if (strcmp(input, "yes") == 0) {
                        game_packet_header_t res;
                        res.opcode = CMD_CHALLENGE_RES;
                        res.payload_len = htons(1);

                        // Send the header, then send the payload 'Y'
                        send(active_game_sock, &res, sizeof(res), 0);
                        send(active_game_sock, "Y", 1, 0);
                        log_event("Sent CHALLENGE_RES: Y");

                        current_state = STATE_PLAYING_BREAKER;
                        reset_board(&board);
                        game_started = false;
                        awaiting_feedback = false;
                        show_board(current_state);

                    } else if (strcmp(input, "no") == 0) {
                        game_packet_header_t res;
                        res.opcode = CMD_CHALLENGE_RES;
                        res.payload_len = htons(1);

                        send(active_game_sock, &res, sizeof(res), 0);
                        send(active_game_sock, "N", 1, 0);
                        log_event("Sent CHALLENGE_RES: N");

                        close(active_game_sock);
                        active_game_sock = -1;
                        current_state = STATE_IDLE;
                        snprintf(status, sizeof(status), "Challenge rejected.");
                        opponent_name[0] = '\0';
                        print_peers(peers, peer_count, status);
                    } else {
                        printf("Type 'yes' to accept or 'no' to reject.\n> ");
                        fflush(stdout);
                    }
                }
                else if (current_state == STATE_PLAYING_MASTER) {
                    if (strlen(secret_sequence) == 0) {
                        if (validate_sequence(input)) {
                            strcpy(secret_sequence, input);
                            strcpy(board.master, secret_sequence);

                            // Tell the breaker he can start guessing
                            game_packet_header_t start_pkt;
                            start_pkt.opcode = CMD_GAME_START;
                            start_pkt.payload_len = htons(0);
                            send(active_game_sock, &start_pkt, sizeof(start_pkt), 0);
                            log_event("Sent GAME_START");
                            show_board(current_state);
                        }
                        else {
                            printf("Invalid sequence. Please enter a valid 5-digit sequence.\n> ");
                            fflush(stdout);
                        }
                    }
                    else if (awaiting_feedback) {
                        char* guess = board.attempts[board.num_attempts - 1];
                        if (!validate_feedback(input)) {
                            printf("Invalid feedback. Please enter exactly 5 characters, each one of x, o, -.\n> ");
                            fflush(stdout);
                        }
                        else if (!feedback_matches(secret_sequence, guess, input)) {
                            printf("That is not the correct feedback for %s. Please try again.\n> ", guess);
                            fflush(stdout);
                        }
                        else {
                            // send the feedback back to the breaker
                            game_packet_header_t fb_hdr;
                            fb_hdr.opcode = CMD_FEEDBACK;
                            fb_hdr.payload_len = htons(5);
                            send(active_game_sock, &fb_hdr, sizeof(fb_hdr), 0);
                            send(active_game_sock, input, 5, 0);
                            log_event("Sent FEEDBACK: %s", input);

                            strcpy(board.feedback[board.num_feedback], input);
                            board.num_feedback++;
                            awaiting_feedback = false;

                            //If they got it right, end the game!
                            if (strcmp(input, "xxxxx") == 0 || board.num_feedback == MAX_ATTEMPTS) {
                                game_packet_header_t over_hdr;
                                over_hdr.opcode = CMD_GAME_OVER;
                                over_hdr.payload_len = htons(5);
                                send(active_game_sock, &over_hdr, sizeof(over_hdr), 0);
                                send(active_game_sock, secret_sequence, 5, 0);
                                log_event("Sent GAME_OVER: %s", secret_sequence);

                                close(active_game_sock);
                                active_game_sock = -1;
                                current_state = STATE_GAME_OVER;
                                show_board(current_state);
                                if (strcmp(input, "xxxxx") == 0) {
                                    printf("They broke the code in %d attempts! Game Over.\n", board.num_feedback);
                                } else {
                                    printf("They ran out of attempts. You win! Game Over.\n");
                                }
                                printf("Press enter to go home.\n");
                                fflush(stdout);
                            }
                            else {
                                show_board(current_state);
                            }
                        }
                    }
                    else {
                        printf("Wait for %s's attempt.\n", opponent_name);
                        fflush(stdout);
                    }
                }
                else if (current_state == STATE_PLAYING_BREAKER) {
                    if (!game_started || awaiting_feedback || board.num_attempts == MAX_ATTEMPTS) {
                        printf("Please wait for %s.\n", opponent_name);
                        fflush(stdout);
                    }
                    else if (validate_sequence(input)) {
                        // Send the guess to the Mastermind
                        game_packet_header_t guess_pkt;
                        guess_pkt.opcode = CMD_GUESS;
                        guess_pkt.payload_len = htons(5);

                        send(active_game_sock, &guess_pkt, sizeof(guess_pkt), 0);
                        send(active_game_sock, input, 5, 0);
                        log_event("Sent GUESS: %s", input);

                        strcpy(board.attempts[board.num_attempts], input);
                        board.num_attempts++;
                        awaiting_feedback = true;
                        show_board(current_state);
                    }
                    else {
                        printf("Invalid guess. Please enter a valid 5-digit sequence.\n> ");
                        fflush(stdout);
                    }
                }
                else if (current_state == STATE_GAME_OVER) {
                    // Pressing enter takes the player back to the homepage
                    current_state = STATE_IDLE;
                    secret_sequence[0] = '\0'; // Reset the secret for the next game
                    opponent_name[0] = '\0';
                    status[0] = '\0';
                    print_peers(peers, peer_count, status);
                }
            }
            else {
                break; // stdin closed
            }
        }

        //HANDLE INCOMING UDP DISCOVERY
        if (FD_ISSET(udp_sock, &read_fds)) {
            int old_count = peer_count;
            handle_incoming_udp(udp_sock, peers, &peer_count, 10, tcp_port);
            
            // Only redraw the UI if a NEW player joined and we aren't in a game
            if (old_count != peer_count && current_state == STATE_IDLE) {
                refresh_peers(peers, peer_count, status);
            }
        }

        //HANDLE INCOMING TCP
        if (FD_ISSET(tcp_server_sock, &read_fds)) {
            struct sockaddr_in client_addr;
            socklen_t client_len = sizeof(client_addr);
            int incoming_sock;
            if (cost_cutting) {
                // handles waiting UDP packets; returns a socket only for a new incoming challenge
                incoming_sock = rudp_receive(&client_addr);
            } else {
                incoming_sock = accept(tcp_server_sock, (struct sockaddr*)&client_addr, &client_len);
            }

            if (incoming_sock >= 0) {
                log_event("Incoming TCP connection from %s", inet_ntoa(client_addr.sin_addr));
                if (current_state != STATE_IDLE) {
                    // Reject connection if already busy playing a game
                    game_packet_header_t res;
                    res.opcode = CMD_CHALLENGE_RES;
                    res.payload_len = htons(1);
                    send(incoming_sock, &res, sizeof(res), 0);
                    send(incoming_sock, "B", 1, 0);
                    log_event("Rejected incoming connection from %s (Already in game)", inet_ntoa(client_addr.sin_addr));

                    // Wait (max 1 s) for the other side to close, so our reply isn't lost
                    // (TCP only: with --cost-cutting rudp_tick() still sends the reply after close)
                    if (!cost_cutting) {
                        shutdown(incoming_sock, SHUT_WR);
                        struct timeval wait = {1, 0};
                        setsockopt(incoming_sock, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
                        char junk[64];
                        while (recv(incoming_sock, junk, sizeof(junk), 0) > 0);
                    }
                    close(incoming_sock);
                } else {
                    if (!cost_cutting) {
                        configure_game_socket(incoming_sock);
                    }
                    active_game_sock = incoming_sock;
                    current_state = STATE_CHALLENGE_RECEIVED;
                    opponent_name[0] = '\0';
                }
            }
        }

        // --- HANDLE INCOMING TCP GAME DATA ---
        if (active_game_sock != -1 && FD_ISSET(active_game_sock, &read_fds)) {
            // If recv() returns 0, the opponent disconnected. Reset to STATE_IDLE.
            game_packet_header_t header;
            int bytes_received = recv(active_game_sock, &header, sizeof(header), MSG_WAITALL);
            header.payload_len = ntohs(header.payload_len);

            //Read the payload
            char payload[256] = {0};
            if (bytes_received == sizeof(header) && header.payload_len > 0) {
                if (header.payload_len >= sizeof(payload) ||
                    recv(active_game_sock, payload, header.payload_len, MSG_WAITALL) != header.payload_len) {
                    bytes_received = 0;
                }
            }

            if (bytes_received != sizeof(header)) {
                log_event("Opponent disconnected");
                close(active_game_sock);
                active_game_sock = -1;
                if (strlen(opponent_name) == 0) {
                    // connection closed before any challenge was made
                    current_state = STATE_IDLE;
                    print_peers(peers, peer_count, status);
                }
                else {
                    printf("\n%s disconnected. Press enter to go home.\n", opponent_name);
                    fflush(stdout);
                    current_state = STATE_GAME_OVER;
                }
            }
            else {
                log_event("Received opcode %d, payload \"%s\"", header.opcode, payload);

                // route the packet based on opcode
                if (header.opcode == CMD_CHALLENGE_REQ) {
                    if (current_state == STATE_CHALLENGE_RECEIVED) {
                        strncpy(opponent_name, payload, sizeof(opponent_name) - 1);
                        opponent_name[sizeof(opponent_name) - 1] = '\0';
                        if (strlen(opponent_name) == 0) {
                            strcpy(opponent_name, "Unknown");
                        }
                        printf("\nIncoming challenge from %s! Type 'yes' to accept or 'no' to reject.\n> ", opponent_name);
                        fflush(stdout);
                    }

                }
                else if (header.opcode == CMD_CHALLENGE_RES) {
                    if (current_state != STATE_WAITING_FOR_ACCEPT) {
                        // ignore
                    }
                    else if (payload[0] == 'Y') {
                        current_state = STATE_PLAYING_MASTER;
                        secret_sequence[0] = '\0';
                        reset_board(&board);
                        awaiting_feedback = false;
                        show_board(current_state);
                    }
                    else {
                        snprintf(status, sizeof(status), payload[0] == 'B' ? "%s is busy in another game." : "%s rejected the challenge.", opponent_name);
                        close(active_game_sock);
                        active_game_sock = -1;
                        current_state = STATE_IDLE;
                        opponent_name[0] = '\0';
                        print_peers(peers, peer_count, status);
                    }
                }
                else if (header.opcode == CMD_GAME_START) {
                    if (current_state == STATE_PLAYING_BREAKER) {
                        game_started = true;
                        show_board(current_state);
                    }
                }
                else if (header.opcode == CMD_GUESS) {
                    payload[5] = '\0'; // Guarantee null-termination

                    if (current_state == STATE_PLAYING_MASTER && strlen(secret_sequence) > 0 && !awaiting_feedback &&
                        board.num_attempts < MAX_ATTEMPTS && validate_sequence(payload)) {
                        strcpy(board.attempts[board.num_attempts], payload);
                        board.num_attempts++;
                        awaiting_feedback = true;
                        show_board(current_state);
                    }

                }
                else if (header.opcode == CMD_FEEDBACK) {
                    payload[5] = '\0';

                    if (current_state == STATE_PLAYING_BREAKER && awaiting_feedback && validate_feedback(payload)) {
                        strcpy(board.feedback[board.num_feedback], payload);
                        board.num_feedback++;
                        awaiting_feedback = false;
                        show_board(current_state);
                    }
                }
                else if (header.opcode == CMD_GAME_OVER) {
                    payload[5] = '\0';
                    if (current_state == STATE_PLAYING_BREAKER && validate_sequence(payload)) {
                        strcpy(board.master, payload);
                        close(active_game_sock);
                        active_game_sock = -1;
                        current_state = STATE_GAME_OVER;
                        show_board(current_state);
                        if (board.num_feedback > 0 && strcmp(board.feedback[board.num_feedback - 1], "xxxxx") == 0) {
                            printf("You cracked it in %d attempts! Game Over.\n", board.num_feedback);
                        } else {
                            printf("You ran out of attempts. The master sequence was %s. Game Over.\n", payload);
                        }
                        printf("Press enter to go home.\n");
                        fflush(stdout);
                    }
                }
                else if (header.opcode == CMD_DISCONNECT){
                    printf("\n%s disconnected. Press enter to go home.\n", opponent_name);
                            fflush(stdout);
                            close(active_game_sock);
                            active_game_sock = -1;
                            current_state = STATE_GAME_OVER;
                }
                else {
                    log_event("Invalid header opcode %d", header.opcode);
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

// LEFT TO DO: Cost-cutting mode
