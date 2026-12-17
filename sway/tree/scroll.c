#include <scenefx/types/wlr_scene.h>
#include "sway/config.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/node.h"
#include "sway/tree/view.h"
#include "sway/tree/scroll.h"
#include "sway/tree/workspace.h"

#define SCROLL_ICON_GAP 4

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

struct wlr_box scroll_viewport(enum sway_container_layout layout,
		const struct wlr_box *box, double content_length, int outline,
		struct wlr_box *bar) {
	struct wlr_box view = *box;
	int length = layout == L_SCROLL_H ? box->width : box->height;
	if (config->scroll_bar_auto && content_length <= length) {
		*bar = (struct wlr_box){0};
		return view;
	}
	*bar = *box;
	int size = MIN(config->scroll_bar_size,
		layout == L_SCROLL_H ? box->height / 2 : box->width / 2);
	if (layout == L_SCROLL_H) {
		view.height -= size + outline;
		bar->height = size;
		bar->x += outline;
		bar->width -= 2 * outline;
		if (config->scroll_bar_top) {
			view.y += size + outline;
			bar->y += outline;
		} else {
			bar->y += view.height;
		}
	} else {
		view.width -= size + outline;
		bar->width = size;
		bar->height -= outline;
		if (config->scroll_bar_left) {
			view.x += size + outline;
			bar->x += outline;
		} else {
			bar->x += view.width;
		}
		// the icons start below the title bar of the first window
		int top = MIN((int)container_titlebar_height(), MAX(0, bar->height - size));
		bar->y += top;
		bar->height -= top;
	}
	return view;
}

static struct wlr_buffer *container_icon(struct sway_container *con) {
	while (con && !con->view) {
		con = con->current.focused_inactive_child;
	}
	// the title bar's scene buffer lets go of its buffer once uploaded
	return con ? con->view->owned_icon_buffer : NULL;
}

void scroll_bar_disable(struct sway_scroll *scroll) {
	if (scroll->bar) {
		wlr_scene_node_set_enabled(&scroll->bar->node, false);
	}
	scroll->bar_box = (struct wlr_box){0};
}

void scroll_destroy_scene(struct sway_scroll *scroll) {
	if (scroll->bar) {
		wlr_scene_node_destroy(&scroll->bar->node);
	}
	if (scroll->border) {
		wlr_scene_node_destroy(&scroll->border->node);
	}
	if (scroll->background) {
		wlr_scene_node_destroy(&scroll->background->node);
	}
}

bool scroll_has_focus(struct sway_node *parent) {
	struct sway_node *focus = seat_get_focus(input_manager_current_seat());
	return focus && (focus == parent || node_has_ancestor(focus, parent));
}

void scroll_bar_arrange(struct sway_node *parent, struct wlr_scene_tree *content,
		struct wlr_box *bar, double origin_x, double origin_y) {
	struct sway_scroll *scroll = node_get_scroll(parent);
	list_t *children;
	struct sway_container *active;
	enum sway_container_layout layout;
	if (parent->type == N_WORKSPACE) {
		struct sway_workspace *ws = parent->sway_workspace;
		children = ws->current.tiling;
		active = ws->current.focused_inactive_child;
		layout = ws->current.layout;
	} else {
		struct sway_container *con = parent->sway_container;
		children = con->current.children;
		active = con->current.focused_inactive_child;
		layout = con->current.layout;
	}
	bool horiz = layout == L_SCROLL_H;
	int thickness = horiz ? bar->height : bar->width;
	int length = horiz ? bar->width : bar->height;
	if (thickness <= 0 || !children->length) {
		scroll_bar_disable(scroll);
		return;
	}

	if (!scroll->bar) {
		scroll->bar = wlr_scene_tree_create(content);
		if (!scroll->bar) {
			return;
		}
	}
	wlr_scene_node_reparent(&scroll->bar->node, content);
	wlr_scene_node_raise_to_top(&scroll->bar->node);
	wlr_scene_node_set_enabled(&scroll->bar->node, true);
	wlr_scene_node_set_position(&scroll->bar->node, bar->x, bar->y);
	struct wlr_scene_node *node, *tmp;
	wl_list_for_each_safe(node, tmp, &scroll->bar->children, link) {
		wlr_scene_node_destroy(node);
	}

	scroll->bar_box = (struct wlr_box){
		.x = bar->x + origin_x,
		.y = bar->y + origin_y,
		.width = bar->width,
		.height = bar->height,
	};
	int cell = thickness;
	int slot = cell + SCROLL_ICON_GAP;
	int active_index = MAX(0, list_find(children, active));
	// slide the icons back when they overflow, keeping the active one shown
	int shift = active_index * slot + cell / 2 - length / 2;
	shift = MAX(0, MIN(shift,
		children->length * slot - SCROLL_ICON_GAP - length));
	scroll->bar_slot = slot;
	scroll->bar_shift = shift;

	// an invisible strip catches clicks and wheel events between the icons
	float clear[4] = {0, 0, 0, 0};
	wlr_scene_rect_create(scroll->bar, bar->width, bar->height, clear);

	struct border_colors *colors = scroll_has_focus(parent) ?
		&config->border_colors.focused : &config->border_colors.focused_inactive;
	int disc = cell - 2;
	int icon = cell * 2 / 3;
	for (int i = 0; i < children->length; i++) {
		int along = i * slot - shift;
		if (along < 0 || along + cell > length) {
			continue;
		}
		int x = horiz ? along : 0;
		int y = horiz ? 0 : along;
		struct sway_container *child = children->items[i];

		if (child == active) {
			struct wlr_scene_rect *rect = wlr_scene_rect_create(scroll->bar,
				disc, disc, colors->border);
			if (rect) {
				wlr_scene_node_set_position(&rect->node, x + 1, y + 1);
				wlr_scene_rect_set_corner_radius(rect, disc / 2);
			}
		}

		int ix = x + (cell - icon) / 2;
		int iy = y + (cell - icon) / 2;
		struct wlr_buffer *buffer = container_icon(child);
		if (buffer) {
			struct wlr_scene_buffer *sbuf =
				wlr_scene_buffer_create(scroll->bar, buffer);
			if (sbuf) {
				wlr_scene_buffer_set_dest_size(sbuf, icon, icon);
				wlr_scene_buffer_set_transfer_function(sbuf,
					WLR_COLOR_TRANSFER_FUNCTION_SRGB);
				wlr_scene_node_set_position(&sbuf->node, ix, iy);
			}
		} else {
			// windows without an icon get a plain tile
			struct wlr_scene_rect *rect = wlr_scene_rect_create(scroll->bar,
				icon, icon, config->border_colors.unfocused.border);
			if (rect) {
				wlr_scene_node_set_position(&rect->node, ix, iy);
				wlr_scene_rect_set_corner_radius(rect, icon / 4);
			}
		}
	}
}

struct sway_node *scroll_bar_at(struct sway_node *node, double lx, double ly) {
	for (; node; node = node_get_parent(node)) {
		struct sway_scroll *scroll = node_get_scroll(node);
		if (scroll && scroll->bar && scroll->bar->node.enabled &&
				wlr_box_contains_point(&scroll->bar_box, lx, ly)) {
			return node;
		}
	}
	return NULL;
}

struct sway_container *scroll_bar_child_at(struct sway_node *parent,
		double lx, double ly) {
	struct sway_scroll *scroll = node_get_scroll(parent);
	list_t *children = parent->type == N_WORKSPACE ?
		parent->sway_workspace->current.tiling :
		parent->sway_container->current.children;
	bool horiz = scroll->bar_box.height < scroll->bar_box.width;
	double along = horiz ? lx - scroll->bar_box.x : ly - scroll->bar_box.y;
	int index = scroll->bar_slot > 0 ?
		(along + scroll->bar_shift) / scroll->bar_slot : -1;
	return index >= 0 && index < children->length ? children->items[index] : NULL;
}
