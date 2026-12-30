#ifndef _SWAY_MASTER_H
#define _SWAY_MASTER_H
#include <stdbool.h>

struct sway_container;
struct sway_container_state;
struct sway_workspace;

// A master layout is a container with `master` set and up to two children: the
// master window, then a container with `slaves` set that holds the other
// windows in a layout of its own.

/**
 * Returns the master layout that has the container as its master window, as its
 * slaves or as one of its slaves, or NULL.
 */
struct sway_container *master_around(struct sway_container *con);

/**
 * Whether the container is the one that holds the slaves of a master layout.
 */
bool master_is_slaves(struct sway_container *con);

/**
 * Returns the container that holds the slaves, or NULL if there are none.
 */
struct sway_container *master_get_slaves(struct sway_container *master);

/**
 * Puts all tiled windows of a workspace in one master layout, with `con` as the
 * master window.
 */
void master_create(struct sway_workspace *ws, struct sway_container *con);

/**
 * Turns a master layout into a plain container of its windows.
 */
void master_dissolve(struct sway_container *master);

/**
 * Adds a new window to the master layout around `target`, on the side that
 * the configuration asks for.
 */
void master_insert(struct sway_container *target, struct sway_container *con);

/**
 * Restores the shape of the master layout around a container, or of the
 * container itself, after windows joined or left it.
 */
void master_normalize(struct sway_container *con);

/**
 * Returns the size of a window's content on screen relative to the size its
 * client draws.
 */
double master_content_scale(struct sway_container *con);

/**
 * Returns the thickness of the outline around a master layout.
 */
int master_outline(void);

/**
 * Returns how much of the outline the windows cover.
 */
int master_covered_outline(struct sway_container_state *master);

/**
 * Returns how far the slaves and the master overlap, so that one border shows
 * between them. 0 when a window has no border, as it would lose content.
 */
int master_shared_border(struct sway_container *master);

#endif
