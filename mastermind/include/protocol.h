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
    CMD_CHALLENGE_REQ = 0x01,
    CMD_CHALLENGE_RES = 0x02,
    CMD_GAME_START    = 0x03,
    CMD_GUESS         = 0x04,
    CMD_FEEDBACK      = 0x05,
    CMD_GAME_OVER     = 0x06,
    CMD_DISCONNECT    = 0x07
} opcode_t;

// Standard TCP Packet Header
typedef struct __attribute__((packed)){
    opcode_t opcode;
    uint16_t payload_len;
} game_packet_header_t;

// COST CUTTING STRUCTURES
#define CHUNK_DATA_SIZE 4 

typedef enum {
    UDP_TYPE_DATA = 0x01,
    UDP_TYPE_ACK  = 0x02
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