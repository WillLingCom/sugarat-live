#pragma once
#include "luma.h"
#include <stddef.h>

#define LUMA_KEY_CAP 513
typedef struct {
    char key[LUMA_KEY_CAP];
    bool remember;
} luma_key_t;

bool luma_valid_key(const char *key, size_t len);
bool luma_valid_form(const char *ip, const char *host, const char *origin,
                     const char *token, const char *expected);
void luma_show_portal(const char *url, const char *fingerprint);
luma_state_t luma_setup(const char *ip, luma_key_t *target);
