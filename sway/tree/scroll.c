#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/node.h"
#include "sway/tree/scroll.h"
#include "sway/tree/workspace.h"

struct sway_scroll *node_get_scroll(struct sway_node *node) {
	switch (node->type) {
	case N_CONTAINER:
		return &node->sway_container->scroll;
	case N_WORKSPACE:
		return &node->sway_workspace->scroll;
	default:
		return NULL;
	}
}

void scroll_reveal(struct sway_container *con) {
	// arranging the outermost scroll also arranges the others
	struct sway_node *outermost = NULL;
	for (struct sway_container *c = con; c; c = c->pending.parent) {
		struct sway_container *parent = c->pending.parent;
		struct sway_workspace *ws = c->pending.workspace;
		if (parent && layout_is_scroll(parent->pending.layout)) {
			outermost = &parent->node;
		} else if (!parent && ws && layout_is_scroll(ws->layout) &&
				!container_is_floating(c)) {
			outermost = &ws->node;
		} else {
			continue;
		}
		node_get_scroll(outermost)->reveal = true;
	}
	if (outermost) {
		arrange_node(outermost);
	}
}

static double *child_fraction(struct sway_container *child, bool horiz) {
	return horiz ? &child->width_fraction : &child->height_fraction;
}

void scroll_keep_child_sizes(list_t *children,
		enum sway_container_layout layout, struct wlr_box *box) {
	bool horiz = layout == L_SCROLL_H;
	double length = horiz ? box->width : box->height;
	if (length <= 0 || !children->length) {
		return;
	}
	double gap = arrange_inner_gap(children);
	for (int i = 0; i < children->length; i++) {
		struct sway_container *child = children->items[i];
		double size = horiz ? child->pending.width : child->pending.height;
		*child_fraction(child, horiz) = size > 0 ?
			(size + gap) / (length + gap) : 0;
	}
}

bool scroll_set_child_length(struct sway_container *child, bool horiz,
		double length) {
	double view = horiz ? child->child_total_width : child->child_total_height;
	if (view <= 0 || length < (horiz ? MIN_SANE_W : MIN_SANE_H)) {
		return false;
	}
	double gap = arrange_inner_gap(container_get_siblings(child));
	*child_fraction(child, horiz) = (length + gap) / (view + gap);
	return true;
}

static void intersect_viewport(struct wlr_box *box, struct wlr_scene_node *node,
		struct wlr_scene_tree *content, struct wlr_box *viewport) {
	int nx, ny, vx, vy;
	wlr_scene_node_coords(node, &nx, &ny);
	wlr_scene_node_coords(&content->node, &vx, &vy);
	struct wlr_box view = {
		.x = viewport->x + vx - nx,
		.y = viewport->y + vy - ny,
		.width = viewport->width,
		.height = viewport->height,
	};
	struct wlr_box result;
	if (!wlr_box_intersection(&result, box, &view)) {
		result = (struct wlr_box){0};
	}
	*box = result;
}

bool scroll_clip_box(struct sway_container *con, struct wlr_scene_node *node,
		struct wlr_box *box) {
	bool clipped = false;
	struct sway_container *c = con;
	while (c) {
		// a fullscreen container leaves the scroll that holds it
		if (c->current.fullscreen_mode != FULLSCREEN_NONE) {
			return clipped;
		}
		struct sway_container *parent = c->current.parent;
		if (!parent) {
			break;
		}
		if (layout_is_scroll(parent->current.layout)) {
			intersect_viewport(box, node, parent->content_tree,
				&parent->scroll.viewport);
			clipped = true;
		}
		c = parent;
	}

	struct sway_workspace *ws = c ? c->current.workspace : NULL;
	if (ws && layout_is_scroll(ws->current.layout) &&
			list_find(ws->current.tiling, c) != -1) {
		intersect_viewport(box, node, ws->layers.tiling, &ws->scroll.viewport);
		clipped = true;
	}
	return clipped;
}
