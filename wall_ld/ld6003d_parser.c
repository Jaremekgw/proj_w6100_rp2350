#include "ld6003d_parser.h"
#include <string.h>

static uint8_t checksum(const uint8_t *data, size_t len)
{
    uint8_t v = 0xff;
    for (size_t i = 0; i < len; ++i) v ^= data[i];
    return v;
}

void ld6003d_parser_init(ld6003d_parser_t *p) { memset(p, 0, sizeof(*p)); }

static void resync(ld6003d_parser_t *p)
{
    size_t i = 1;
    while (i < p->used && p->data[i] != 1) ++i;
    p->used -= i;
    memmove(p->data, p->data + i, p->used);
}

bool ld6003d_parser_feed(ld6003d_parser_t *p, uint8_t byte, size_t *frame_len)
{
    if (!p->used && byte != 1) return false;
    if (p->used >= sizeof(p->data)) { ++p->invalid_frames; p->used = 0; return false; }
    p->data[p->used++] = byte;
    while (p->used >= 8) {
        size_t len = ((size_t)p->data[3] << 8) | p->data[4];
        if (len > LD6003D_MAX_PAYLOAD || checksum(p->data, 8) != 0) {
            ++p->invalid_frames; resync(p); continue;
        }
        size_t total = 8 + len + (len ? 1u : 0u);
        if (p->used < total) break;
        if (len && checksum(p->data + 8, len + 1) != 0) {
            ++p->invalid_frames; resync(p); continue;
        }
        /* In the normal path exactly one frame has been consumed. */
        if (p->used != total) { ++p->invalid_frames; resync(p); continue; }
        ++p->valid_frames;
        p->used = 0;
        if (frame_len) *frame_len = total;
        return true;
    }
    return false;
}

size_t ld6003d_make_frame(uint8_t *out, size_t capacity, uint16_t id,
                          uint16_t type, const uint8_t *payload, uint16_t len)
{
    size_t n = 8u + len + (len ? 1u : 0u);
    if (!out || capacity < n || (len && !payload)) return 0;
    out[0] = 1; out[1] = (uint8_t)(id >> 8); out[2] = (uint8_t)id;
    out[3] = (uint8_t)(len >> 8); out[4] = (uint8_t)len;
    out[5] = (uint8_t)(type >> 8); out[6] = (uint8_t)type;
    out[7] = checksum(out, 7);
    if (len) { memcpy(out + 8, payload, len); out[8 + len] = checksum(payload, len); }
    return n;
}
