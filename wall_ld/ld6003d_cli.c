#include "ld6003d_cli.h"
#include "ld6003d_api.h"
#include "ld6003d_drv.h"
#include "tcp_cli.h"
#include "wizchip_conf.h"
#include "pico/stdlib.h"
#include <stdio.h>
#include <string.h>

#define READ_TIMEOUT_MS 2000u

typedef struct {
    bool active;
    uint8_t socket;
    uint32_t start_ms, previous_reports;
} pending_read_t;

static pending_read_t s_sensitivity_read, s_speed_read;

void ld6003d_cli_reset(void)
{
    s_sensitivity_read.active = false;
    s_speed_read.active = false;
}

static void read_setting(pending_read_t *pending, uint8_t socket, uint32_t command,
                         uint32_t reports, const char *name)
{
    if (pending->active) {
        cli_flush(socket, "Read already pending.\r\n");
        return;
    }
    if (!ld6003d_drv_control(command)) {
        cli_flush(socket, "UART unavailable.\r\n");
        return;
    }
    pending->active = true;
    pending->socket = socket;
    pending->start_ms = to_ms_since_boot(get_absolute_time());
    pending->previous_reports = reports;
    char msg[64];
    snprintf(msg, sizeof(msg), "Reading radar %s...\r\n", name);
    cli_send(socket, msg); /* The reply or timeout supplies the prompt. */
}

static void poll_read(pending_read_t *pending, uint32_t reports, int32_t value,
                      const char *name, const char *const labels[3], uint32_t now)
{
    if (!pending->active) return;
    if (getSn_SR(pending->socket) != SOCK_ESTABLISHED) {
        pending->active = false;
        return;
    }
    char msg[96];
    if (reports != pending->previous_reports) {
        const char *label = value >= 0 && value < 3 ? labels[value] : "unknown";
        snprintf(msg, sizeof(msg), "Radar %s: %ld (%s)\r\n", name, (long)value, label);
    } else if (now - pending->start_ms >= READ_TIMEOUT_MS) {
        snprintf(msg, sizeof(msg), "Radar %s: no response (timeout).\r\n", name);
    } else return;
    pending->active = false;
    cli_flush(pending->socket, msg);
}

void ld6003d_cli_poll(void)
{
    if (!s_sensitivity_read.active && !s_speed_read.active) return;
    static const char *const sensitivity_labels[] = {"low", "medium", "high"};
    static const char *const speed_labels[] = {"slow", "medium", "fast"};
    ld6003d_settings_t settings;
    ld6003d_api_get_settings(&settings);
    uint32_t now = to_ms_since_boot(get_absolute_time());
    poll_read(&s_sensitivity_read, settings.sensitivity_reports, settings.sensitivity,
              "sensitivity", sensitivity_labels, now);
    poll_read(&s_speed_read, settings.speed_reports, settings.speed,
              "speed", speed_labels, now);
}

bool ld6003d_cli_handle(const char *cmd, uint8_t socket)
{
    if (strcmp(cmd, "radar") && strncmp(cmd, "radar ", 6)) return false;
    if (!strcmp(cmd, "radar status")) {
        char msg[800]; ld6003d_api_print_state(msg, sizeof(msg)); cli_flush(socket, msg); return true;
    }
    if (!strcmp(cmd, "radar sensitivity read") || !strcmp(cmd, "radar speed read")) {
        ld6003d_settings_t settings;
        ld6003d_api_get_settings(&settings);
        if (!strcmp(cmd, "radar sensitivity read"))
            read_setting(&s_sensitivity_read, socket, 0x0d, settings.sensitivity_reports, "sensitivity");
        else
            read_setting(&s_speed_read, socket, 0x11, settings.speed_reports, "speed");
        return true;
    }
    struct item { const char *text; uint32_t value; };
    static const struct item commands[] = {
        {"radar areas",0x02}, {"radar delay",0x05},
        {"radar cloud on",0x06}, {"radar cloud off",0x07},
        {"radar targets on",0x08}, {"radar targets off",0x09},
        {"radar sensitivity low",0x0a}, {"radar sensitivity medium",0x0b},
        {"radar sensitivity high",0x0c},
        {"radar speed slow",0x0e}, {"radar speed medium",0x0f},
        {"radar speed fast",0x10}
    };
    for (size_t i = 0; i < sizeof(commands)/sizeof(commands[0]); ++i) {
        if (!strcmp(cmd, commands[i].text)) {
            cli_flush(socket, ld6003d_drv_control(commands[i].value)
                      ? "Command sent (not an acknowledgement).\r\n" : "UART unavailable.\r\n");
            return true;
        }
    }
    cli_flush(socket, "radar status|areas|delay|cloud on/off|targets on/off|sensitivity low/medium/high/read|speed slow/medium/fast/read\r\n");
    return true;
}
