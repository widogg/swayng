#ifndef _SWAY_DESKTOP_OVERVIEW_H
#define _SWAY_DESKTOP_OVERVIEW_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>

struct sway_seat;

enum overview_scope {
	OVERVIEW_ALL, // every workspace of every output
	OVERVIEW_OUTPUT, // every workspace of the focused output
	OVERVIEW_WORKSPACE, // the focused workspace
};

bool overview_active(void);

/**
 * Shows the workspaces in `scope`, scaled down on the output of the seat's
 * focused workspace, then the hidden scratchpad windows. Takes over the pointer
 * of the seat until closed. Does nothing while the session is locked.
 */
void overview_open(struct sway_seat *seat, enum overview_scope scope);

void overview_close(void);

/**
 * Draws the overview again after a layout change, or closes it when its output
 * is gone.
 */
void overview_refresh(void);

/**
 * Picks the selected window once the modifiers held to open the overview are
 * released, if the selection moved while they were held.
 */
void overview_handle_modifiers(uint32_t modifiers);

/**
 * Handles a key press while the overview is open. Returns false for keys the
 * overview has no use for, which still run bindings but never reach clients.
 */
bool overview_handle_keysyms(const xkb_keysym_t *syms, size_t len);

#endif
