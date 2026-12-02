#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Observed TinyFrame format: BE ID/LEN/TYPE, XOR-complement checksums. */
#define LD6003D_MAX_PAYLOAD 4096u
#define LD6003D_MAX_FRAME (8u + LD6003D_MAX_PAYLOAD + 1u)
typedef struct {
    uint8_t data[LD6003D_MAX_FRAME];
    size_t used;
    uint32_t valid_frames;
    uint32_t invalid_frames;
} ld6003d_parser_t;
void ld6003d_parser_init(ld6003d_parser_t *p);
/* True when a complete validated frame is in p->data; consume before next byte. */
bool ld6003d_parser_feed(ld6003d_parser_t *p, uint8_t byte, size_t *frame_len);
size_t ld6003d_make_frame(uint8_t *out, size_t capacity, uint16_t id,
                          uint16_t type, const uint8_t *payload, uint16_t len);
