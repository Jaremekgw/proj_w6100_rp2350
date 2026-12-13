#include "ld6003d_api.h"
#include "ld6003d_cli.h"
#include "wizchip_conf.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ld6003d_settings_t settings = {1, 1, 5, 7};
static uint32_t now_ms, last_command;
static unsigned sends, flushes;
static bool uart_ok = true;
static uint8_t socket_state = SOCK_ESTABLISHED;
static char last_message[256];

uint32_t get_absolute_time(void) { return now_ms; }
uint32_t to_ms_since_boot(uint32_t time) { return time; }
uint8_t getSn_SR(uint8_t socket) { assert(socket == 0); return socket_state; }
void ld6003d_api_get_settings(ld6003d_settings_t *out) { *out = settings; }
int ld6003d_api_print_state(char *msg, size_t size) { return snprintf(msg, size, "status"); }
bool ld6003d_drv_control(uint32_t command) { last_command = command; return uart_ok; }
void cli_send(uint8_t socket, const char *msg)
{
    assert(socket == 0); ++sends; snprintf(last_message, sizeof(last_message), "%s", msg);
}
void cli_flush(uint8_t socket, const char *msg)
{
    assert(socket == 0); ++flushes; snprintf(last_message, sizeof(last_message), "%s", msg);
}

int main(void)
{
    assert(ld6003d_cli_handle("radar sensitivity read", 0));
    assert(last_command == 0x0d && sends == 1 && flushes == 0);
    ld6003d_cli_poll(); /* Cached value is not a reply. */
    assert(flushes == 0);
    ++settings.sensitivity_reports;
    ld6003d_cli_poll();
    assert(flushes == 1 && strstr(last_message, "sensitivity: 1 (medium)"));
    ld6003d_cli_poll();
    assert(flushes == 1);

    assert(ld6003d_cli_handle("radar sensitivity read", 0));
    assert(ld6003d_cli_handle("radar speed read", 0));
    assert(last_command == 0x11);
    settings.speed = 2; ++settings.speed_reports;
    ld6003d_cli_poll();
    assert(strstr(last_message, "speed: 2 (fast)"));
    settings.sensitivity = 0; ++settings.sensitivity_reports;
    ld6003d_cli_poll();
    assert(strstr(last_message, "sensitivity: 0 (low)"));

    now_ms = UINT32_MAX - 1000u;
    assert(ld6003d_cli_handle("radar speed read", 0));
    now_ms += 1999u;
    unsigned before = flushes;
    ld6003d_cli_poll(); assert(flushes == before);
    ++now_ms;
    ld6003d_cli_poll(); assert(strstr(last_message, "speed: no response (timeout)"));

    assert(ld6003d_cli_handle("radar speed read", 0));
    socket_state = 0;
    before = flushes;
    ld6003d_cli_poll();
    socket_state = SOCK_ESTABLISHED;
    ++settings.speed_reports;
    ld6003d_cli_poll(); assert(flushes == before);

    assert(ld6003d_cli_handle("radar speed read", 0));
    ld6003d_cli_reset();
    ++settings.speed_reports;
    ld6003d_cli_poll(); assert(flushes == before);

    uart_ok = false;
    assert(ld6003d_cli_handle("radar sensitivity read", 0));
    assert(strstr(last_message, "UART unavailable"));
    assert(!ld6003d_cli_handle("help", 0));
    puts("LD6003D CLI readback tests passed");
    return 0;
}
