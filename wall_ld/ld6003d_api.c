#include "ld6003d_api.h"
#include "ld6003d_drv.h"
#include "config.h"
#include "dbg_api.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define UDP_CHUNK 1024u
#define UDP_HEADER 12u
static uint32_t s_sequence, s_points, s_tracks, s_area[4], s_bad_payload, s_udp_errors;
static uint32_t s_last_target_ms, s_last_cloud_ms;
static bool s_have_target, s_have_cloud;
static int32_t s_sensitivity = -1, s_speed = -1, s_delay = -1;
static uint32_t s_sensitivity_reports, s_speed_reports;
static struct { float x, y, z; int32_t doppler, id; } s_target[4];
static uint8_t s_start_step;
static uint32_t s_next_start;

static uint32_t u32le(const uint8_t *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static float f32le(const uint8_t *p)
{ uint32_t v = u32le(p); float f; memcpy(&f, &v, 4); return f; }
static void put32(uint8_t *p, uint32_t v)
{ for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8u * i)); }
static void put16(uint8_t *p, uint16_t v)
{ p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* Each datagram holds one independently identifiable frame fragment. */
static void forward_frame(const uint8_t *frame, size_t len, uint32_t now)
{
    uint8_t packet[UDP_HEADER + UDP_CHUNK];
    uint32_t seq = s_sequence++;
    memcpy(packet, "LD6F", 4); put32(packet + 4, seq); put16(packet + 10, (uint16_t)len);
    for (size_t off = 0; off < len; off += UDP_CHUNK) {
        size_t n = len - off < UDP_CHUNK ? len - off : UDP_CHUNK;
        put16(packet + 8, (uint16_t)off); memcpy(packet + UDP_HEADER, frame + off, n);
        if (dbg_send_sensor_data(now, packet, (uint16_t)(UDP_HEADER + n)) < 0) ++s_udp_errors;
    }
}

static void on_frame(const uint8_t *frame, size_t len)
{
    uint16_t type = (uint16_t)(((uint16_t)frame[5] << 8) | frame[6]);
    uint16_t n = (uint16_t)(((uint16_t)frame[3] << 8) | frame[4]);
    const uint8_t *p = frame + 8;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (type == 0x0a04 || type == 0x0a08) {
        if (n < 4) { ++s_bad_payload; return; }
        uint32_t count = u32le(p);
        if (count > (n - 4u) / 20u || 4u + count * 20u != n || (type == 0x0a04 && count > 4)) {
            ++s_bad_payload; return;
        }
        if (type == 0x0a08) { s_points = count; s_last_cloud_ms = now; s_have_cloud = true; }
        else {
            s_tracks = count; s_last_target_ms = now; s_have_target = true;
            for (uint32_t i = 0; i < count; ++i) {
                const uint8_t *t = p + 4u + i * 20u;
                s_target[i].x = f32le(t); s_target[i].y = f32le(t + 4); s_target[i].z = f32le(t + 8);
                uint32_t v = u32le(t + 12), id = u32le(t + 16);
                memcpy(&s_target[i].doppler, &v, 4); memcpy(&s_target[i].id, &id, 4);
            }
        }
    } else if (type == 0x0a0a) {
        if (n != 16) { ++s_bad_payload; return; }
        for (size_t i = 0; i < 4; ++i) s_area[i] = u32le(p + i * 4);
    } else if (type == 0x0a0d || type == 0x0a0e || type == 0x0a0f) {
        if (n != 1 && n != 4) { ++s_bad_payload; return; }
        uint32_t value = n == 1 ? p[0] : u32le(p);
        if (value <= INT32_MAX) {
            if (type == 0x0a0d) s_delay = (int32_t)value;
            else if (type == 0x0a0e) { s_sensitivity = (int32_t)value; ++s_sensitivity_reports; }
            else { s_speed = (int32_t)value; ++s_speed_reports; }
        }
    }
    /* Keep exact TF frames, including reports not decoded here, for the bridge. */
    forward_frame(frame, len, now);
}

bool ld6003d_api_init(void)
{
    const ld6003d_uart_cfg_t cfg = {LD6003D_UART_INST, LD6003D_UART_FUNC,
                                     LD6003D_UART_RX_PIN, LD6003D_UART_TX_PIN, LD6003D_BAUDRATE};
    if (!ld6003d_drv_init(&cfg, on_frame)) return false;
    ld6003d_drv_handshake();
    s_start_step = 0; s_next_start = to_ms_since_boot(get_absolute_time()) + 150;
    return true;
}

void ld6003d_api_poll(void)
{
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (s_start_step < 3 && (int32_t)(now - s_next_start) >= 0) {
        static const uint32_t cmds[] = {0x02, 0x06, 0x08};
        ld6003d_drv_control(cmds[s_start_step++]); s_next_start = now + 50;
    }
}

void ld6003d_api_request_areas(void)
{
    static bool requested;
    static uint32_t last;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (!requested || now - last >= 8000u) {
        ld6003d_drv_control(0x02);
        requested = true; last = now;
    }
}

void ld6003d_api_get_settings(ld6003d_settings_t *out)
{
    if (!out) return;
    *out = (ld6003d_settings_t){s_sensitivity, s_speed, s_sensitivity_reports, s_speed_reports};
}

static void append(char *s, size_t cap, size_t *pos, const char *fmt, ...)
{
    if (*pos >= cap) return;
    va_list ap; va_start(ap, fmt); int n = vsnprintf(s + *pos, cap - *pos, fmt, ap); va_end(ap);
    if (n > 0) *pos += (size_t)n < cap - *pos ? (size_t)n : cap - *pos - 1;
}
int ld6003d_api_print_state(char *msg, size_t cap)
{
    if (!msg || !cap) return 0;
    size_t pos = 0; msg[0] = 0;
    ld6003d_diagnostics_t d; ld6003d_drv_get_diagnostics(&d);
    uint32_t now = to_ms_since_boot(get_absolute_time());
    append(msg, cap, &pos, "LD6003D frames=%lu invalid=%lu dropped=%lu bad_payload=%lu udp_errors=%lu\r\n",
           (unsigned long)d.frames, (unsigned long)d.invalid_frames, (unsigned long)d.rx_dropped,
           (unsigned long)s_bad_payload, (unsigned long)s_udp_errors);
    append(msg, cap, &pos, "targets=%lu age_ms=%ld points=%lu age_ms=%ld area=%lu,%lu,%lu,%lu\r\n",
           (unsigned long)s_tracks, s_have_target ? (long)(now-s_last_target_ms) : -1L,
           (unsigned long)s_points, s_have_cloud ? (long)(now-s_last_cloud_ms) : -1L,
           (unsigned long)s_area[0], (unsigned long)s_area[1], (unsigned long)s_area[2], (unsigned long)s_area[3]);
    append(msg, cap, &pos, "sensitivity=%ld speed=%ld delay_s=%ld (-1 means not received)\r\n",
           (long)s_sensitivity, (long)s_speed, (long)s_delay);
    for (uint32_t i=0;i<s_tracks;++i)
        append(msg, cap, &pos, "id=%ld x=%.2f y=%.2f z=%.2f m dop=%ld\r\n", (long)s_target[i].id,
               (double)s_target[i].x, (double)s_target[i].y, (double)s_target[i].z, (long)s_target[i].doppler);
    return (int)pos;
}
