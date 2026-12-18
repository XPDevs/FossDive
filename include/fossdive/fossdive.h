/*
 * FossDive -- general-purpose computer-control framework in pure C.
 *
 * FossDive provides desktop "eyes and hands" for external agents. It has no
 * internal AI, no model, and no provider configuration. An external program
 * launches the CLI or a JSONL session, reads screenshots, and sends low-level
 * mouse, keyboard and window requests.
 */
#ifndef FOSSDIVE_H
#define FOSSDIVE_H

#include <stdint.h>

#include "fossdive/clipboard.h"
#include "fossdive/config.h"
#include "fossdive/display.h"
#include "fossdive/errors.h"
#include "fossdive/json.h"
#include "fossdive/keyboard.h"
#include "fossdive/logger.h"
#include "fossdive/mouse.h"
#include "fossdive/protocol.h"
#include "fossdive/screen.h"
#include "fossdive/session.h"
#include "fossdive/types.h"
#include "fossdive/window.h"

#define FOSSDIVE_NAME "FossDive"
#define FOSSDIVE_VERSION "1.0.0"

/* Capability bits reported by sd_context_capabilities(). */
#define SD_CAP_SCREENSHOT (1u << 0)
#define SD_CAP_INPUT (1u << 1)
#define SD_CAP_RELATIVE_MOUSE (1u << 2)
#define SD_CAP_WINDOW_INFO (1u << 3)
#define SD_CAP_WINDOW_CONTROL (1u << 4)
#define SD_CAP_WINDOW_CLOSE (1u << 5)
#define SD_CAP_VIRTUAL_CURSOR (1u << 6)
#define SD_CAP_PERMISSION_PROMPT (1u << 7)
#define SD_CAP_CLIPBOARD (1u << 8)
#define SD_CAP_WORKSPACES (1u << 9)

/*
 * Open the configured display backend and connect to the desktop.
 * Requires configuration, but no desktop connection is attempted for
 * --help, --version or --status when no display is available.
 */
int sd_context_open(const sd_config_t *config, sd_context_t **out, sd_error_t *err);
void sd_context_close(sd_context_t *ctx);

const sd_config_t *sd_context_config(const sd_context_t *ctx);
const char *sd_context_backend_name(const sd_context_t *ctx);
uint32_t sd_context_capabilities(const sd_context_t *ctx);
bool sd_context_is_xwayland(const sd_context_t *ctx);

/* Release all keys and mouse buttons held by this context. */
void sd_context_release_all_inputs(sd_context_t *ctx);

#endif /* FOSSDIVE_H */
