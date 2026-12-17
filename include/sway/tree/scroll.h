#ifndef _SWAY_SCROLL_H
#define _SWAY_SCROLL_H
#include <stdbool.h>
#include <wlr/util/box.h>
#include "list.h"

struct sway_container;
struct sway_node;
struct wlr_scene_node;
struct wlr_scene_rect;
struct wlr_scene_tree;
enum sway_container_layout;

// State of a container or workspace with a scrollh/scrollv layout. Children
// keep their own length along the scroll axis (as a fraction of the viewport)
// and the parent shows the part of them selected by `offset`.
struct sway_scroll {
	double offset; // pixels scrolled along the axis, pending
	// Snapping to child edges; follows config->scroll_snap until the scroll
	// command sets it for this scroll.
	bool snap;
	bool snap_set;
	bool reveal; // scroll the active child into view on the next arrange
	// Of the last arrange, to fill the room of a child that left.
	int child_count;
	bool filled;

	// Scene state, set when a transaction applies.
	struct wlr_box viewport; // children area, in content tree coordinates
	// Outline, for containers, and what fills it, in the content tree, created
	// on demand.
	struct wlr_scene_rect *border, *background;
	struct wlr_scene_tree *bar; // in the content tree, created on demand
	struct wlr_box bar_box; // bar strip, in layout coordinates
	int bar_slot; // length of an icon and the gap after it, along the bar
	int bar_shift; // pixels the icons are moved back to show the active one
	double pending_delta; // touchpad pixels not yet worth a snapping step
};

struct sway_scroll *node_get_scroll(struct sway_node *node);

bool scroll_snap_enabled(struct sway_scroll *scroll);

/**
 * Splits the box of a scroll parent into the children viewport, returned, and
 * the scroll bar strip beside it, stored in `bar`. `content_length` is the
 * length of the children along the axis; the bar is empty when it is hidden
 * because they all fit. The bar stays clear of the `outline` pixels that an
 * outline covers at the edges of the box.
 */
struct wlr_box scroll_viewport(enum sway_container_layout layout,
		const struct wlr_box *box, double content_length, int outline,
		struct wlr_box *bar);

/**
 * Scrolls by `steps` steps: to the next child edges when snapping, else by a
 * fixed amount each. Arranges the parent.
 */
void scroll_step(struct sway_node *parent, int steps);

/**
 * Scrolls by a pixel delta, as from a touchpad. A snapping scroll gathers the
 * delta into whole steps.
 */
void scroll_by_pixels(struct sway_node *parent, double delta);

/**
 * Draws the scroll bar of a parent in its content tree: an icon per child and
 * a disc behind the active one. `bar` is in content tree coordinates, whose
 * origin is at `origin_x`, `origin_y` in layout coordinates.
 */
void scroll_bar_arrange(struct sway_node *parent, struct wlr_scene_tree *content,
		struct wlr_box *bar, double origin_x, double origin_y);

void scroll_bar_disable(struct sway_scroll *scroll);

void scroll_destroy_scene(struct sway_scroll *scroll);

/**
 * Whether the focus is on a scroll parent or inside it.
 */
bool scroll_has_focus(struct sway_node *parent);

/**
 * Returns the scroll parent whose bar is at the layout coordinates, given the
 * node found there.
 */
struct sway_node *scroll_bar_at(struct sway_node *node, double lx, double ly);

/**
 * Returns the child whose icon is at the layout coordinates on the bar of
 * `parent`, or NULL.
 */
struct sway_container *scroll_bar_child_at(struct sway_node *parent,
		double lx, double ly);

/**
 * Returns the offset that lines up a child's start or end with the viewport:
 * the nearest one to `offset` for dir 0, else the next one past it towards
 * dir. Reads the children's pending geometry.
 */
double scroll_snap_point(list_t *children, enum sway_container_layout layout,
		double offset, int dir);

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
