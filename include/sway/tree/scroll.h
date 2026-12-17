#ifndef _SWAY_SCROLL_H
#define _SWAY_SCROLL_H
#include <stdbool.h>
#include <wlr/util/box.h>
#include "list.h"

struct sway_container;
struct sway_node;
struct wlr_scene_node;
struct wlr_scene_tree;
enum sway_container_layout;

// State of a container or workspace with a scrollh/scrollv layout. Children
// keep their own length along the scroll axis (as a fraction of the viewport)
// and the parent shows the part of them selected by `offset`.
struct sway_scroll {
	double offset; // pixels scrolled along the axis, pending
	bool reveal; // scroll the active child into view on the next arrange
	// Of the last arrange, to fill the room of a child that left.
	int child_count;
	bool filled;

	// Scene state, set when a transaction applies.
	struct wlr_box viewport; // children area, in content tree coordinates
};

struct sway_scroll *node_get_scroll(struct sway_node *node);

/**
 * Arranges the scrolls around a focused container so it scrolls into view.
 */
void scroll_reveal(struct sway_container *con);

/**
 * Sets the children's fractions along the scroll axis from their current size,
 * so switching a container to scroll keeps every child where it is.
 */
void scroll_keep_child_sizes(list_t *children,
		enum sway_container_layout layout, struct wlr_box *box);

/**
 * Sets the length of a scroll's child along the axis, leaving its siblings
 * alone. Returns false when the length is too small.
 */
bool scroll_set_child_length(struct sway_container *child, bool horiz,
		double length);

/**
 * Intersects `box`, in the coordinates of `node`, with the viewports of the
 * scroll containers around `con`. Returns false when no scroll encloses it.
 */
bool scroll_clip_box(struct sway_container *con, struct wlr_scene_node *node,
		struct wlr_box *box);

#endif
