#include "ld6003d_cli.h"
#include "ld6003d_api.h"
#include "ld6003d_drv.h"
#include "tcp_cli.h"
#include <string.h>

bool ld6003d_cli_handle(const char *cmd, uint8_t socket)
{
    if (strcmp(cmd, "radar") && strncmp(cmd, "radar ", 6)) return false;
    if (!strcmp(cmd, "radar status")) {
        char msg[800]; ld6003d_api_print_state(msg, sizeof(msg)); cli_flush(socket, msg); return true;
    }
    struct item { const char *text; uint32_t value; };
    static const struct item commands[] = {
        {"radar areas",0x02}, {"radar delay",0x05},
        {"radar cloud on",0x06}, {"radar cloud off",0x07},
        {"radar targets on",0x08}, {"radar targets off",0x09},
        {"radar sensitivity low",0x0a}, {"radar sensitivity medium",0x0b},
        {"radar sensitivity high",0x0c}, {"radar sensitivity read",0x0d},
        {"radar speed slow",0x0e}, {"radar speed medium",0x0f},
        {"radar speed fast",0x10}, {"radar speed read",0x11}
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
