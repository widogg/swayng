#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/tree/master.h"
#include "sway/tree/scroll.h"
#include "sway/output.h"
#include "sway/tree/workspace.h"
#include "sway/tree/view.h"
#include "list.h"
#include "log.h"

double arrange_inner_gap(list_t *children) {
	struct sway_container *child = children->items[0];
	if (child->pending.parent && child->pending.parent->pending.master) {
		// the master and the slaves share the border between them
		return -master_shared_border(child->pending.parent);
	}
	struct sway_workspace *ws = child->pending.workspace;
	double inner_gap = ws ? ws->gaps_inner : 0;
	// Descendants of tabbed/stacked containers don't have gaps, unless the
	// outline of a scroll or a master layout sets them apart
	for (struct sway_container *temp = child; temp; temp = temp->pending.parent) {
		if (master_is_slaves(temp)) {
			break;
		}
		enum sway_container_layout layout = container_parent_layout(temp);
		if (layout_is_scroll(layout) && temp->pending.parent &&
				temp->pending.parent->pending.scroll_inset) {
			break;
		}
		if (layout == L_TABBED || layout == L_STACKED) {
			inner_gap = 0;
		}
	}
	return inner_gap;
}

static void apply_horiz_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}

	// Count the number of new windows we are resizing, and how much space
	// is currently occupied
	int new_children = 0;
	double current_width_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		current_width_fraction += child->width_fraction;
		if (child->width_fraction <= 0) {
			new_children += 1;
		}
	}

	// Calculate each width fraction
	double total_width_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child->width_fraction <= 0) {
			if (current_width_fraction <= 0) {
				child->width_fraction = 1.0;
			} else if (children->length > new_children) {
				child->width_fraction = current_width_fraction /
					(children->length - new_children);
			} else {
				child->width_fraction = current_width_fraction;
			}
		}
		total_width_fraction += child->width_fraction;
	}
	// Normalize width fractions so the sum is 1.0
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->width_fraction /= total_width_fraction;
	}

	double inner_gap = arrange_inner_gap(children);
	double total_gap = fmin(inner_gap * (children->length - 1),
		fmax(0, parent->width - MIN_SANE_W * children->length));
	double child_total_width = parent->width - total_gap;
	inner_gap = floor(total_gap / (children->length - 1));

	// Resize windows
	sway_log(SWAY_DEBUG, "Arranging %p horizontally", parent);
	double child_x = parent->x;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->child_total_width = child_total_width;
		child->pending.x = child_x;
		child->pending.y = parent->y;
		child->pending.width = round(child->width_fraction * child_total_width);
		child->pending.height = parent->height;

		// Make last child use remaining width of parent
		if (i == children->length - 1) {
			child->pending.width = parent->x + parent->width - child->pending.x;
		}

		// Arbitrary lower bound for window size
		if (child->pending.width < 10 || child->pending.height < 10) {
			child->pending.width = 0;
			child->pending.height = 0;
		}
		child_x += child->pending.width + inner_gap;
	}
}

static void apply_vert_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}

	// Count the number of new windows we are resizing, and how much space
	// is currently occupied
	int new_children = 0;
	double current_height_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		current_height_fraction += child->height_fraction;
		if (child->height_fraction <= 0) {
			new_children += 1;
		}
	}

	// Calculate each height fraction
	double total_height_fraction = 0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child->height_fraction <= 0) {
			if (current_height_fraction <= 0) {
				child->height_fraction = 1.0;
			} else if (children->length > new_children) {
				child->height_fraction = current_height_fraction /
					(children->length - new_children);
			} else {
				child->height_fraction = current_height_fraction;
			}
		}
		total_height_fraction += child->height_fraction;
	}
	// Normalize height fractions so the sum is 1.0
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->height_fraction /= total_height_fraction;
	}

	double inner_gap = arrange_inner_gap(children);
	double total_gap = fmin(inner_gap * (children->length - 1),
		fmax(0, parent->height - MIN_SANE_H * children->length));
	double child_total_height = parent->height - total_gap;
	inner_gap = floor(total_gap / (children->length - 1));

	// Resize windows
	sway_log(SWAY_DEBUG, "Arranging %p vertically", parent);
	double child_y = parent->y;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->child_total_height = child_total_height;
		child->pending.x = parent->x;
		child->pending.y = child_y;
		child->pending.width = parent->width;
		child->pending.height = round(child->height_fraction * child_total_height);

		// Make last child use remaining height of parent
		if (i == children->length - 1) {
			child->pending.height = parent->y + parent->height - child->pending.y;
		}

		// Arbitrary lower bound for window size
		if (child->pending.width < 10 || child->pending.height < 10) {
			child->pending.width = 0;
			child->pending.height = 0;
		}
		child_y += child->pending.height + inner_gap;
	}
}

static void apply_tabbed_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		int parent_offset = child->view ? 0 : container_titlebar_height();
		child->pending.x = parent->x;
		child->pending.y = parent->y + parent_offset;
		child->pending.width = parent->width;
		child->pending.height = parent->height - parent_offset;
	}
}

static void apply_stacked_layout(list_t *children, struct wlr_box *parent) {
	if (!children->length) {
		return;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		int parent_offset = child->view ?  0 :
			container_titlebar_height() * children->length;
		child->pending.x = parent->x;
		child->pending.y = parent->y + parent_offset;
		child->pending.width = parent->width;
		child->pending.height = parent->height - parent_offset;
	}
}

static double *scroll_fraction(struct sway_container *child, bool horiz) {
	return horiz ? &child->width_fraction : &child->height_fraction;
}

// Whether other tiled windows show beside a container.
static bool shares_workspace(struct sway_container *con) {
	for (; con; con = con->pending.parent) {
		if (con->pending.fullscreen_mode || container_is_floating(con)) {
			return false;
		}
		enum sway_container_layout layout = container_parent_layout(con);
		list_t *siblings = container_get_siblings(con);
		if (siblings && siblings->length > 1 &&
				layout != L_TABBED && layout != L_STACKED) {
			return true;
		}
	}
	return false;
}

static void apply_scroll_layout(list_t *children,
		enum sway_container_layout layout, struct wlr_box *box,
		struct sway_node *parent) {
	struct sway_scroll *scroll = node_get_scroll(parent);
	if (!children->length) {
		scroll->offset = 0;
		return;
	}
	struct wlr_box inner = *box;
	int outline = 0;
	if (parent->type == N_CONTAINER) {
		struct sway_container *con = parent->sway_container;
		int border = config->scroll_border;
		int gaps = config->scroll_gaps;
		if (gaps < 0) {
			gaps = border + MAX(con->pending.workspace->gaps_inner, border);
		}
		bool outlined = border && !master_is_slaves(con) &&
			shares_workspace(con);
		int inset = outlined ? gaps : 0;
		if (box->width - 2 * inset < MIN_SANE_W ||
				box->height - 2 * inset < MIN_SANE_H) {
			outlined = false;
			inset = 0;
		}
		con->pending.scroll_outlined = outlined;
		con->pending.scroll_inset = inset;
		outline = master_is_slaves(con) ?
			master_covered_outline(&con->pending.parent->pending) :
			outlined ? MAX(0, border - inset) : 0;
		inner.x += inset;
		inner.y += inset;
		inner.width -= 2 * inset;
		inner.height -= 2 * inset;
		box = &inner;
	}
	double gap = arrange_inner_gap(children);
	bool horiz = layout == L_SCROLL_H;
	double view_start = horiz ? box->x : box->y;
	double view_length = horiz ? box->width : box->height;
	int min_length = horiz ? MIN_SANE_W : MIN_SANE_H;

	// New children take the mean length of the others; nothing is normalized,
	// so the children may add up to more than the viewport.
	double known = 0;
	int known_count = 0;
	for (int i = 0; i < children->length; i++) {
		double fraction = *scroll_fraction(children->items[i], horiz);
		if (fraction > 0) {
			known += fraction;
			known_count++;
		}
	}
	double fallback = known_count ? known / known_count : 1.0;

	// A child that leaves a full scroll leaves no hole behind; one made short
	// by resizing its children stays short.
	double sum = known + fallback * (children->length - known_count);
	if (scroll->filled && children->length < scroll->child_count && sum < 1) {
		for (int i = 0; i < children->length; i++) {
			double *fraction = scroll_fraction(children->items[i], horiz);
			*fraction = (*fraction > 0 ? *fraction : fallback) / sum;
		}
		sum = 1;
	}
	scroll->filled = sum > 0.999;
	scroll->child_count = children->length;

	struct sway_node *focus =
		seat_get_active_tiling_child(input_manager_current_seat(), parent);
	double focus_start = -1, focus_end = -1;
	double total = 0, exact = 0;
	for (int i = 0; i < children->length; i++) {
		struct sway_container *child = children->items[i];
		double *fraction = scroll_fraction(child, horiz);
		if (*fraction <= 0) {
			*fraction = fallback;
		}
		// A fraction covers the gap after the child, so fractions that add up
		// to 1 fill the viewport. Rounding the edges keeps that true in pixels.
		double start = round(exact);
		exact += fmax(min_length, *fraction * (view_length + gap) - gap);
		total = round(exact);
		if (horiz) {
			child->child_total_width = view_length;
			child->pending.width = total - start;
		} else {
			child->child_total_height = view_length;
			child->pending.height = total - start;
		}
		if (focus == &child->node) {
			focus_start = start;
			focus_end = total;
		}
		exact += gap;
	}

	if (scroll->reveal && focus_start >= 0) {
		if (focus_start < scroll->offset ||
				focus_end - focus_start > view_length) {
			scroll->offset = focus_start;
		} else if (focus_end > scroll->offset + view_length) {
			scroll->offset = focus_end - view_length;
		}
	}
	scroll->reveal = false;
	scroll->offset = fmax(0, fmin(scroll->offset, total - view_length));

	struct wlr_box bar;
	struct wlr_box view = scroll_viewport(layout, box, total, outline, &bar);
	double pos = view_start - round(scroll->offset);
	for (int i = 0; i < children->length; i++) {
		struct sway_container *child = children->items[i];
		child->pending.x = horiz ? pos : view.x;
		child->pending.y = horiz ? view.y : pos;
		*(horiz ? &child->pending.height : &child->pending.width) =
			horiz ? view.height : view.width;
		pos += (horiz ? child->pending.width : child->pending.height) + gap;
	}

	if (scroll_snap_enabled(scroll)) {
		double snapped = scroll_snap_point(children, layout, scroll->offset, 0);
		double shift = round(scroll->offset) - round(snapped);
		scroll->offset = snapped;
		for (int i = 0; i < children->length; i++) {
			struct sway_container *child = children->items[i];
			*(horiz ? &child->pending.x : &child->pending.y) += shift;
		}
	}
}

// Leaves room in the box for the outline of a master layout.
static void inset_master(struct sway_container *master, struct wlr_box *box) {
	int border = master_outline();
	int gaps = config->master_outer_gaps;
	if (gaps < 0) {
		struct sway_workspace *ws = master->pending.workspace;
		gaps = border ? border + MAX(ws ? ws->gaps_inner : 0, border) : 0;
	}
	if (!master_get_slaves(master) || master->pending.fullscreen_mode ||
			box->width - 2 * gaps < 2 * MIN_SANE_W ||
			box->height - 2 * gaps < MIN_SANE_H) {
		border = gaps = 0;
	}
	master->pending.scroll_outlined = border > 0;
	master->pending.scroll_inset = gaps;
	box->x += gaps;
	box->y += gaps;
	box->width -= 2 * gaps;
	box->height -= 2 * gaps;
}

static void arrange_floating(list_t *floating) {
	for (int i = 0; i < floating->length; ++i) {
		struct sway_container *floater = floating->items[i];
		arrange_container(floater);
	}
}

static void arrange_children(list_t *children,
		enum sway_container_layout layout, struct wlr_box *parent,
		struct sway_node *parent_node) {
	// Calculate x, y, width and height of children
	switch (layout) {
	case L_HORIZ:
		apply_horiz_layout(children, parent);
		break;
	case L_VERT:
		apply_vert_layout(children, parent);
		break;
	case L_TABBED:
		apply_tabbed_layout(children, parent);
		break;
	case L_STACKED:
		apply_stacked_layout(children, parent);
		break;
	case L_SCROLL_H:
	case L_SCROLL_V:
		apply_scroll_layout(children, layout, parent, parent_node);
		break;
	case L_NONE:
		apply_horiz_layout(children, parent);
		break;
	}

	// Recurse into child containers
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		arrange_container(child);
	}
}

void arrange_container(struct sway_container *container) {
	if (config->reloading) {
		return;
	}
	if (container->view) {
		view_autoconfigure(container->view);
		node_set_dirty(&container->node);
		return;
	}
	struct wlr_box box;
	container_get_box(container, &box);
	list_t *children = container->pending.children;
	if (container->pending.master) {
		inset_master(container, &box);
	}
	arrange_children(children, container->pending.layout, &box, &container->node);
	if (container->pending.master) {
		container->master_shared_border = master_shared_border(container);
	}
	if (container->pending.master && children->length == 2 &&
			master_is_slaves(children->items[1])) {
		// windows that come and go must not undo a resize
		struct sway_container *first = children->items[0];
		container->master_width = first->width_fraction;
	}
	node_set_dirty(&container->node);
}

void arrange_workspace(struct sway_workspace *workspace) {
	if (config->reloading) {
		return;
	}
	if (!workspace->output) {
		// Happens when there are no outputs connected
		return;
	}
	struct sway_output *output = workspace->output;
	struct wlr_box *area = &output->usable_area;
	sway_log(SWAY_DEBUG, "Usable area for ws: %dx%d@%d,%d",
			area->width, area->height, area->x, area->y);

	bool first_arrange = workspace->width == 0 && workspace->height == 0;
	struct wlr_box prev_box;
	workspace_get_box(workspace, &prev_box);

	double prev_x = workspace->x - workspace->current_gaps.left;
	double prev_y = workspace->y - workspace->current_gaps.top;
	workspace->width = area->width;
	workspace->height = area->height;
	workspace->x = output->lx + area->x;
	workspace->y = output->ly + area->y;

	// Adjust any floating containers
	double diff_x = workspace->x - prev_x;
	double diff_y = workspace->y - prev_y;
	if (!first_arrange && (diff_x != 0 || diff_y != 0)) {
		for (int i = 0; i < workspace->floating->length; ++i) {
			struct sway_container *floater = workspace->floating->items[i];
			struct wlr_box workspace_box;
			workspace_get_box(workspace, &workspace_box);
			floating_fix_coordinates(floater, &prev_box, &workspace_box);
			// Set transformation for scratchpad windows.
			if (floater->scratchpad) {
				struct wlr_box output_box;
				output_get_box(output, &output_box);
				floater->transform = output_box;
			}
		}
	}

	workspace_add_gaps(workspace);
	node_set_dirty(&workspace->node);
	sway_log(SWAY_DEBUG, "Arranging workspace '%s' at %f, %f", workspace->name,
			workspace->x, workspace->y);
	if (workspace->fullscreen) {
		struct sway_container *fs = workspace->fullscreen;
		fs->pending.x = output->lx;
		fs->pending.y = output->ly;
		fs->pending.width = output->width;
		fs->pending.height = output->height;
		arrange_container(fs);
	} else {
		struct wlr_box box;
		workspace_get_box(workspace, &box);
		arrange_children(workspace->tiling, workspace->layout, &box,
			&workspace->node);
		arrange_floating(workspace->floating);
	}
}

void arrange_output(struct sway_output *output) {
	if (config->reloading) {
		return;
	}
	if (!output->wlr_output->enabled) {
		return;
	}
	for (int i = 0; i < output->workspaces->length; ++i) {
		struct sway_workspace *workspace = output->workspaces->items[i];
		arrange_workspace(workspace);
	}

	int output_width, output_height;
	wlr_output_effective_resolution(output->wlr_output, &output_width, &output_height);
	wlr_scene_optimized_blur_set_size(output->layers.blur_layer, output_width, output_height);
}

void arrange_root(void) {
	if (config->reloading) {
		return;
	}
	struct wlr_box layout_box;
	wlr_output_layout_get_box(root->output_layout, NULL, &layout_box);
	root->x = layout_box.x;
	root->y = layout_box.y;
	root->width = layout_box.width;
	root->height = layout_box.height;

	if (root->fullscreen_global) {
		struct sway_container *fs = root->fullscreen_global;
		fs->pending.x = root->x;
		fs->pending.y = root->y;
		fs->pending.width = root->width;
		fs->pending.height = root->height;
		arrange_container(fs);
	} else {
		for (int i = 0; i < root->outputs->length; ++i) {
			struct sway_output *output = root->outputs->items[i];
			arrange_output(output);
		}
	}
}

void arrange_node(struct sway_node *node) {
	switch (node->type) {
	case N_ROOT:
		arrange_root();
		break;
	case N_OUTPUT:
		arrange_output(node->sway_output);
		break;
	case N_WORKSPACE:
		arrange_workspace(node->sway_workspace);
		break;
	case N_CONTAINER:
		arrange_container(node->sway_container);
		break;
	}
}
