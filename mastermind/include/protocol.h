#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

// 4-byte Magic Packet for UDP Discovery
#define MAGIC_PACKET 0x47414D45 // "GAME"

// UDP Broadcast Payload
typedef struct {
    int magic;
    int port;
    char name[32];
} udp_broadcast_t;

// TCP Communication Verbs (Opcodes)
typedef enum {
    CMD_CHALLENGE_REQ = 0x01,
    CMD_CHALLENGE_RES = 0x02,
    CMD_GAME_START    = 0x03,
    CMD_GUESS         = 0x04,
    CMD_FEEDBACK      = 0x05,
    CMD_GAME_OVER     = 0x06,
    CMD_DISCONNECT    = 0x07
} tcp_opcode_t;

// Standard TCP Packet Header
typedef struct {
    tcp_opcode_t opcode;
    int payload_len;
} tcp_header_t;

#endif