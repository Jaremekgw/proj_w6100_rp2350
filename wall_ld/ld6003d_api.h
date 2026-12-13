#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool ld6003d_api_init(void);
void ld6003d_api_poll(void);
/* A UDP listener has registered: refresh sensor area reports. */
void ld6003d_api_request_areas(void);
typedef struct {
    int32_t sensitivity, speed;
    uint32_t sensitivity_reports, speed_reports;
} ld6003d_settings_t;

/* Counts advance only when a valid setting report is decoded. */
void ld6003d_api_get_settings(ld6003d_settings_t *out);
int ld6003d_api_print_state(char *msg, size_t size);
