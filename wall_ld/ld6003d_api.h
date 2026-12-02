#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool ld6003d_api_init(void);
void ld6003d_api_poll(void);
/* A UDP listener has registered: refresh sensor area reports. */
void ld6003d_api_request_areas(void);
int ld6003d_api_print_state(char *msg, size_t size);
