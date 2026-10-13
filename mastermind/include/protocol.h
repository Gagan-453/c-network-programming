#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

// 4-byte Magic Packet for UDP Discovery
#define MAGIC_PACKET 0x47414D45 // "GAME"

// UDP Broadcast Payload
typedef struct __attribute__((packed)){
    uint32_t magic;
    uint16_t port;
    char name[32];
} udp_broadcast_t;

// TCP Communication Verbs (Opcodes)
typedef enum {
    CMD_CHALLENGE_REQ = 1, // challenger -> opponent, payload: challenger's name
    CMD_CHALLENGE_RES = 2, // opponent -> challenger, payload: 1 byte 'Y' (accept), 'N' (reject) or 'B' (busy)
    CMD_GAME_START    = 3, // mastermind -> codebreaker once the master sequence is set, no payload
    CMD_GUESS         = 4, // codebreaker -> mastermind, payload: 5 digits
    CMD_FEEDBACK      = 5, // mastermind -> codebreaker, payload: 5 chars of 'x', 'o', '-'
    CMD_GAME_OVER     = 6, // mastermind -> codebreaker, payload: the 5 digit master sequence
    CMD_DISCONNECT    = 7  // either player, no payload
} opcode_t;

// Standard TCP Packet Header (3 bytes, payload_len in network byte order)
typedef struct __attribute__((packed)){
    uint8_t opcode;
    uint16_t payload_len;
} game_packet_header_t;

// COST CUTTING STRUCTURES
#define CHUNK_DATA_SIZE 4 

typedef enum {
    UDP_TYPE_DATA = 1,
    UDP_TYPE_ACK  = 2
} udp_msg_type_t;

typedef struct __attribute__((packed)) {
    udp_msg_type_t type;  // Always UDP_TYPE_DATA
    uint16_t seq_num; // Sequence number of this chunk (0, 1, 2...)
    uint16_t total_chunks;// Total chunks expected for this message
    uint8_t data_len;// No. of bytes of data in this chunk
    char data[CHUNK_DATA_SIZE];
} udp_chunk_t;

typedef struct __attribute__((packed)) {
    udp_msg_type_t type; // Always UDP_TYPE_ACK
    uint16_t seq_num; // The sequence number being acknowledged
} udp_ack_t;

#endif