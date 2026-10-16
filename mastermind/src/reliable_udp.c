#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "protocol.h"
#include "network.h"
#include "logger.h"

#define MAX_SESSIONS 4 // open connections at the same time
#define MAX_MSG_LEN 256 // max bytes sent as one message
#define MAX_CHUNKS (MAX_MSG_LEN / CHUNK_DATA_SIZE)
#define DATA_PACKET_LEN 20
#define ACK_PACKET_LEN 13
#define HEARTBEAT_PACKET_LEN 9
#define RETRANSMIT_MS 100 // resend a chunk not ACKed within 0.1 s
#define HEARTBEAT_MS 1000 // send a heartbeat every second
#define DEAD_MS 5000 // nothing heard / no ACK for 5 s => peer is gone
#define RECENT_SESSIONS 8

// One reliable connection over UDP
typedef struct {
    bool used;
    int app_fd;// our end of a socketpair, the game holds the other end
    struct sockaddr_in peer;
    uint32_t id;
    long long last_heard;
    long long last_heartbeat;

    // sending side
    bool app_closed;// the game closed its socket, FIN sent
    uint16_t next_msg_id;
    bool sending; //a message is waiting for ACKs
    bool sending_fin;
    uint16_t out_id;
    int out_chunks;
    char out_data[MAX_MSG_LEN];
    int out_len;
    bool acked[MAX_CHUNKS];
    long long sent_at[MAX_CHUNKS];
    long long out_started;

    // receiving side
    uint16_t expected_id;
    int in_total;// 0 = no chunk of expected_id received yet
    int in_count;
    bool got[MAX_CHUNKS];
    uint8_t got_len[MAX_CHUNKS];
    char in_data[MAX_MSG_LEN];
} session_t;

static int game_sock = -1;
static session_t sessions[MAX_SESSIONS];
static uint32_t recent[RECENT_SESSIONS]; //recently closed connections
static int recent_next = 0;

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// Write / read 16 and 32 bit values in network byte order (big-endian)
static void put16(uint8_t* b, uint16_t v) { b[0] = (uint8_t)(v >> 8); b[1] = (uint8_t)v; }
static void put32(uint8_t* b, uint32_t v) { put16(b, (uint16_t)(v >> 16)); put16(b + 2, (uint16_t)v); }
static uint16_t get16(const uint8_t* b) { return (uint16_t)((b[0] << 8) | b[1]); }
static uint32_t get32(const uint8_t* b) { return ((uint32_t)get16(b) << 16) | get16(b + 2); }

// Makes chunk data readable in the log (the game header contains non-printable bytes)
static const char* printable(const char* data, int len) {
    static char out[MAX_MSG_LEN * 4 + 1];
    int k = 0;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c >= 32 && c < 127) {
            out[k++] = (char)c;
        } else {
            k += snprintf(out + k, sizeof(out) - k, "\\x%02x", c);
        }
    }
    out[k] = '\0';
    return out;
}

// Packs a data chunk into a buffer and sends it
static void send_chunk(session_t* s, int seq, const char* what) {
    udp_chunk_t c;
    memset(&c, 0, sizeof(c));
    c.type = UDP_TYPE_DATA;
    c.session_id = s->id;
    c.msg_id = s->out_id;
    c.seq_num = (uint16_t)seq;
    c.total_chunks = s->sending_fin ? 0 : (uint16_t)s->out_chunks;
    if (!s->sending_fin) {
        int left = s->out_len - seq * CHUNK_DATA_SIZE;
        c.data_len = (uint8_t)(left < CHUNK_DATA_SIZE ? left : CHUNK_DATA_SIZE);
        memcpy(c.data, s->out_data + seq * CHUNK_DATA_SIZE, c.data_len);
    }

    uint8_t buf[DATA_PACKET_LEN] = {0};
    put32(buf, UDP_GAME_MAGIC);
    buf[4] = c.type;
    put32(buf + 5, c.session_id);
    put16(buf + 9, c.msg_id);
    put16(buf + 11, c.seq_num);
    put16(buf + 13, c.total_chunks);
    buf[15] = c.data_len;
    memcpy(buf + 16, c.data, c.data_len);

    sendto(game_sock, buf, sizeof(buf), 0, (struct sockaddr*)&s->peer, sizeof(s->peer));
    s->sent_at[seq] = now_ms();
    if (s->sending_fin) {
        log_event("%s FIN (message %d) to %s", what, c.msg_id, inet_ntoa(s->peer.sin_addr));
    } else {
        log_event("%s chunk %d/%d of message %d to %s: \"%s\"", what, seq + 1, c.total_chunks, c.msg_id,
                  inet_ntoa(s->peer.sin_addr), printable(c.data, c.data_len));
    }
}

// Packs an ACK for one chunk and sends it
static void send_ack(const struct sockaddr_in* to, uint32_t id, uint16_t msg_id, uint16_t seq) {
    udp_ack_t a = { UDP_TYPE_ACK, id, msg_id, seq };
    uint8_t buf[ACK_PACKET_LEN];
    put32(buf, UDP_GAME_MAGIC);
    buf[4] = a.type;
    put32(buf + 5, a.session_id);
    put16(buf + 9, a.msg_id);
    put16(buf + 11, a.seq_num);
    sendto(game_sock, buf, sizeof(buf), 0, (const struct sockaddr*)to, sizeof(*to));
    log_event("Sent ACK for chunk %d of message %d to %s", seq + 1, msg_id, inet_ntoa(to->sin_addr));
}

// Sends a heartbeat so the other side knows we are still here
static void send_heartbeat(session_t* s) {
    udp_heartbeat_t h = { UDP_TYPE_HEARTBEAT, s->id };
    uint8_t buf[HEARTBEAT_PACKET_LEN];
    put32(buf, UDP_GAME_MAGIC);
    buf[4] = h.type;
    put32(buf + 5, h.session_id);
    sendto(game_sock, buf, sizeof(buf), 0, (struct sockaddr*)&s->peer, sizeof(s->peer));
    s->last_heartbeat = now_ms();
    log_event("Sent heartbeat to %s", inet_ntoa(s->peer.sin_addr));
}

// Finds the open connection with this id
static session_t* find_session(uint32_t id) {
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (sessions[i].used && sessions[i].id == id) {
            return &sessions[i];
        }
    }
    return NULL;
}

// True if a connection with this id was closed recently
static bool is_recent(uint32_t id) {
    for (int i = 0; i < RECENT_SESSIONS; i++) {
        if (recent[i] == id) {
            return true;
        }
    }
    return false;
}

// Creates a connection to 'peer'; returns the game's socket or -1
static int new_session(const struct sockaddr_in* peer, uint32_t id) {
    for (int i = 0; i < MAX_SESSIONS; i++) {
        session_t* s = &sessions[i];
        if (s->used) {
            continue;
        }
        // socketpair.. whatever the game send()s on fds[0] we read from fds[1] and send over UDP,
        // and every message received over UDP is written into fds[1] for the game to recv()
        int fds[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) < 0) {
            perror("socketpair failed");
            return -1;
        }
        memset(s, 0, sizeof(*s));
        s->used = true;
        s->app_fd = fds[1];
        fcntl(s->app_fd, F_SETFL, fcntl(s->app_fd, F_GETFL, 0) | O_NONBLOCK);
        s->peer = *peer;
        s->id = id;
        s->last_heard = now_ms();
        s->last_heartbeat = now_ms();
        log_event("UDP connection %08x opened with %s:%d", id, inet_ntoa(peer->sin_addr), ntohs(peer->sin_port));
        return fds[0];
    }
    return -1;
}

// Closes a connection; its id is remembered so late packets are not taken for a new challenge
static void end_session(session_t* s, const char* reason) {
    log_event("UDP connection %08x closed (%s)", s->id, reason);
    close(s->app_fd); // the game's recv() now returns 0, like a closed TCP socket
    recent[recent_next] = s->id;
    recent_next = (recent_next + 1) % RECENT_SESSIONS;
    s->used = false;
}

// Takes the next data the game wrote (or its close) and sends all its chunks at once
static void start_next_message(session_t* s) {
    int n = (int)recv(s->app_fd, s->out_data, MAX_MSG_LEN, 0);
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        return; // the game hasn't written anything new
    }
    if (n < 0) {
        n = 0;
    }
    s->out_id = s->next_msg_id++;
    s->out_len = n;
    s->sending_fin = (n == 0); 
    s->app_closed = s->sending_fin;
    s->out_chunks = (n == 0) ? 1 : (n + CHUNK_DATA_SIZE - 1) / CHUNK_DATA_SIZE;
    memset(s->acked, 0, sizeof(s->acked));
    s->sending = true;
    s->out_started = now_ms();
    if (n > 0) {
        log_event("Sending message %d (%d bytes in %d chunks): \"%s\"", s->out_id, n, s->out_chunks,
                  printable(s->out_data, n));
    }

    // every chunk is sent right away, without waiting for the ACK of the previous one
    for (int seq = 0; seq < s->out_chunks; seq++) {
        send_chunk(s, seq, "Sent");
    }
}

// Handles one datagram of an open connection
static void handle_packet(session_t* s, const uint8_t* buf, ssize_t n) {
    s->last_heard = now_ms();
    uint8_t type = buf[4];

    if (type == UDP_TYPE_HEARTBEAT) {
        log_event("Received heartbeat from %s", inet_ntoa(s->peer.sin_addr));
        return;
    }

    if (type == UDP_TYPE_ACK && n >= ACK_PACKET_LEN) {
        udp_ack_t a = { type, get32(buf + 5), get16(buf + 9), get16(buf + 11) };
        log_event("Received ACK for chunk %d of message %d", a.seq_num + 1, a.msg_id);
        if (s->sending && a.msg_id == s->out_id && a.seq_num < s->out_chunks && !s->acked[a.seq_num]) {
            s->acked[a.seq_num] = true;
            bool all_acked = true;
            for (int i = 0; i < s->out_chunks; i++) {
                all_acked = all_acked && s->acked[i];
            }
            if (all_acked) {
                s->sending = false; // the next message can be sent
                log_event("Message %d fully ACKed", s->out_id);
            }
        }
        return;
    }

    if (type != UDP_TYPE_DATA || n < DATA_PACKET_LEN) {
        return;
    }
    udp_chunk_t c;
    c.type = type;
    c.session_id = get32(buf + 5);
    c.msg_id = get16(buf + 9);
    c.seq_num = get16(buf + 11);
    c.total_chunks = get16(buf + 13);
    c.data_len = buf[15];
    if (c.data_len > CHUNK_DATA_SIZE) {
        return;
    }
    memcpy(c.data, buf + 16, c.data_len);
    log_event("Received chunk %d/%d of message %d: \"%s\"", c.seq_num + 1, c.total_chunks, c.msg_id,
              printable(c.data, c.data_len));

    // msg_id ahead of the expected one can't be stored yet: don't ACK it, it will be resent
    int16_t ahead = (int16_t)(c.msg_id - s->expected_id);
    if (ahead > 0) {
        return;
    }
    // every chunk is ACKed, also duplicates (our earlier ACK may have been lost)
    send_ack(&s->peer, s->id, c.msg_id, c.seq_num);
    if (ahead < 0) {
        return; // duplicate of a message already given to the game
    }

    if (c.total_chunks == 0) {
        // FIN: the other side closed; the game's recv() returns 0 once it has read everything
        log_event("Received FIN (message %d)", c.msg_id);
        s->expected_id++;
        shutdown(s->app_fd, SHUT_WR);
        return;
    }
    if (c.total_chunks > MAX_CHUNKS || c.seq_num >= c.total_chunks) {
        return;
    }
    if (s->in_total == 0) {
        s->in_total = c.total_chunks;
        s->in_count = 0;
        memset(s->got, 0, sizeof(s->got));
    }
    if (c.total_chunks != s->in_total || s->got[c.seq_num]) {
        return;
    }
    s->got[c.seq_num] = true;
    s->got_len[c.seq_num] = c.data_len;
    memcpy(s->in_data + c.seq_num * CHUNK_DATA_SIZE, c.data, c.data_len);
    s->in_count++;

    if (s->in_count == s->in_total) {
        // all chunks are here: put them together in sequence-number order and give the text to the game
        char message[MAX_MSG_LEN];
        int len = 0;
        for (int i = 0; i < s->in_total; i++) {
            memcpy(message + len, s->in_data + i * CHUNK_DATA_SIZE, s->got_len[i]);
            len += s->got_len[i];
        }
        send(s->app_fd, message, len, 0);
        log_event("Received message %d (%d chunks): \"%s\"", c.msg_id, s->in_total, printable(message, len));
        s->expected_id++;
        s->in_total = 0;
    }
}

int setup_udp_game_socket(uint16_t* port) {
    /* Creates the UDP socket used for all game messages with --cost-cutting.
       Bound to port 0 so the OS picks a free port, which is written to *port. */
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(*port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind failed");
        exit(EXIT_FAILURE);
    }
    socklen_t addr_len = sizeof(addr);
    if (getsockname(sock, (struct sockaddr*)&addr, &addr_len) < 0) {
        perror("getsockname failed");
        exit(EXIT_FAILURE);
    }
    *port = ntohs(addr.sin_port);

    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
    srandom((unsigned)time(NULL) ^ (unsigned)getpid());
    game_sock = sock;
    return sock;
}

int rudp_connect(const char* ip, uint16_t port) {
    /* Opens a connection to ip:port with a new random id. Returns the game's socket. */
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0) {
        return -1;
    }
    uint32_t id = 0;
    while (id == 0 || find_session(id) != NULL || is_recent(id)) {
        id = ((uint32_t)random() << 16) ^ (uint32_t)random();
    }
    return new_session(&addr, id);
}

int rudp_receive(struct sockaddr_in* src) {
    /* Reads every waiting datagram. The first chunk of an unknown connection is a new
       challenge: its game socket is returned (like accept()). Otherwise returns -1. */
    uint8_t buf[64];
    while (1) {
        socklen_t src_len = sizeof(*src);
        ssize_t n = recvfrom(game_sock, buf, sizeof(buf), 0, (struct sockaddr*)src, &src_len);
        if (n < 0) {
            return -1; // nothing left to read
        }
        if (n < HEARTBEAT_PACKET_LEN || get32(buf) != UDP_GAME_MAGIC) {
            continue; // not from our program
        }
        uint32_t id = get32(buf + 5);
        session_t* s = find_session(id);
        if (s != NULL) {
            handle_packet(s, buf, n);
            continue;
        }

        bool is_data = (buf[4] == UDP_TYPE_DATA && n >= DATA_PACKET_LEN);
        if (is_data && is_recent(id)) {
            send_ack(src, id, get16(buf + 9), get16(buf + 11)); // late chunk of a closed connection
        } else if (is_data && get16(buf + 9) == 0 && get16(buf + 13) > 0) {
            int fd = new_session(src, id);
            if (fd >= 0) {
                handle_packet(find_session(id), buf, n);
                return fd;
            }
        }
    }
}

void rudp_tick(void) {
    /* Called every loop: sends new data from the game, retransmits chunks not ACKed
       within 0.1 s, sends heartbeats and closes connections that are finished or dead. */
    long long now = now_ms();
    for (int i = 0; i < MAX_SESSIONS; i++) {
        session_t* s = &sessions[i];
        if (!s->used) {
            continue;
        }
        if (!s->sending && !s->app_closed) {
            start_next_message(s);
        }
        if (s->sending) {
            if (now - s->out_started > DEAD_MS) {
                end_session(s, "no ACK for 5 seconds");
                continue;
            }
            for (int seq = 0; seq < s->out_chunks; seq++) {
                if (!s->acked[seq] && now - s->sent_at[seq] >= RETRANSMIT_MS) {
                    send_chunk(s, seq, "Retransmitted");
                }
            }
        } else if (s->app_closed) {
            end_session(s, "finished"); // our FIN was ACKed
            continue;
        }
        if (now - s->last_heard > DEAD_MS) {
            end_session(s, "nothing received for 5 seconds");
            continue;
        }
        if (now - s->last_heartbeat >= HEARTBEAT_MS) {
            send_heartbeat(s);
        }
    }
}

bool rudp_pending(void) {
    /* True while some connection has chunks waiting for an ACK */
    for (int i = 0; i < MAX_SESSIONS; i++) {
        if (sessions[i].used && sessions[i].sending) {
            return true;
        }
    }
    return false;
}
