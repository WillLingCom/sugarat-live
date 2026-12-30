#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Owned by one task. No caller-provided hostname or redirection. */
typedef struct luma_ws luma_ws_t;
/* One terminal cause per socket. Only validated numeric close codes escape. */
typedef enum {
    LUMA_LINK_OK, LUMA_LINK_SEND_TIMEOUT, LUMA_LINK_WRITE, LUMA_LINK_READ,
    LUMA_LINK_EOF, LUMA_LINK_PEER_CLOSE, LUMA_LINK_FRAME, LUMA_LINK_TOO_LARGE
} luma_ws_fault_t;
luma_ws_fault_t luma_ws_fault(const luma_ws_t *ws, unsigned *close_code);
/* The open result contains only a numeric HTTP status or a local failure.
 * Neither server text nor the request is retained for diagnostics. */
enum {
    LUMA_WS_DNS=-1, LUMA_WS_CONNECT=-2, LUMA_WS_TLS=-3, LUMA_WS_CERT=-4,
    LUMA_WS_TIMEOUT=-5, LUMA_WS_UPGRADE=-6, LUMA_WS_MEMORY=-7
};
luma_ws_t *luma_ws_open(const char *key, int *status);
bool luma_ws_send(luma_ws_t *ws, const char *json, size_t len);
/* A positive result is a complete NUL-terminated UTF-8 message. Borrowed
 * until the next recv/close. Zero means pending, negative means terminal. */
int luma_ws_recv(luma_ws_t *ws, const char **json, int timeout_ms);
void luma_ws_close(luma_ws_t *ws);
