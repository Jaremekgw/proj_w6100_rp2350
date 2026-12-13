#pragma once
#include <stdbool.h>
#include <stdint.h>
bool ld6003d_cli_handle(const char *cmd, uint8_t socket);
/* Call after draining sensor frames; reset when a new CLI session connects. */
void ld6003d_cli_poll(void);
void ld6003d_cli_reset(void);
