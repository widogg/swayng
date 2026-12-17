#include <linux/input-event-codes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <scenefx/types/wlr_scene.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include "list.h"
#include "stringop.h"
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/desktop/overview.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"

#define MARGIN 32 // around and between groups
#define GRID_GAP 6 // between the windows of a tabbed, stacked or scroll grid
#define OUTLINE_WIDTH 2
#define DRAG_THRESHOLD 8

struct overview_card {
	struct sway_container *con;
	struct sway_workspace *ws;
	struct wlr_box box; // output local
	struct wlr_scene_node *node;
};

// A top-level container of a workspace, a floating, fullscreen or hidden
// scratchpad one, or all the tiling children of a scroll workspace.
struct overview_group {
	struct sway_container *con; // NULL for a scroll workspace
	struct sway_workspace *ws; // NULL in the scratchpad
	struct wlr_box box; // in layout coordinates
};

// The place of a group. Dropping a window there moves it to that workspace.
struct overview_cell {
	struct sway_workspace *ws;
	struct wlr_box box; // output local
};

// Maps layout coordinates, from the layout point (ox, oy), to output local
// coordinates from (x, y).
struct overview_map {
	double scale;
	double x, y;
	double ox, oy;
	struct wlr_scene_node *floor; // backdrop, outlines go above it
};

static struct {
	struct sway_seat *seat;
	struct sway_output *output;
	enum overview_scope scope;
	struct wlr_scene_tree *tree;
	list_t *cards; // struct overview_card, in drawing order
	list_t *cells; // struct overview_cell
	struct sway_container *selected;
	uint32_t held_modifiers; // held since opening, until one is released
	bool moved; // the selection moved while they were held

	struct overview_card *pressed;
	double press_x, press_y; // cursor offset in the pressed card
	bool dragging;
} overview;

static const struct sway_seatop_impl seatop_impl;

bool overview_active(void) {
	return overview.tree != NULL;
}

static struct wlr_box map_box(struct overview_map *m,
		double x, double y, double width, double height) {
	// rounding the far edges keeps adjacent windows adjacent
	int x1 = round(m->x + (x - m->ox) * m->scale);
	int y1 = round(m->y + (y - m->oy) * m->scale);
	int x2 = round(m->x + (x + width - m->ox) * m->scale);
	int y2 = round(m->y + (y + height - m->oy) * m->scale);
	return (struct wlr_box){x1, y1, MAX(1, x2 - x1), MAX(1, y2 - y1)};
}

static void box_add(struct wlr_box *box, struct wlr_box other) {
	if (wlr_box_empty(box)) {
		*box = other;
		return;
	}
	int x2 = MAX(box->x + box->width, other.x + other.width);
	int y2 = MAX(box->y + box->height, other.y + other.height);
	box->x = MIN(box->x, other.x);
	box->y = MIN(box->y, other.y);
	box->width = x2 - box->x;
	box->height = y2 - box->y;
}

// Returns cell i of n items laid out in rows of cols over area.
static struct wlr_fbox grid_cell(struct wlr_fbox area, int n, int cols,
		double gap, int i) {
	int rows = (n + cols - 1) / cols;
	double w = (area.width - (cols - 1) * gap) / cols;
	double h = (area.height - (rows - 1) * gap) / rows;
	return (struct wlr_fbox){area.x + (i % cols) * (w + gap),
		area.y + (i / cols) * (h + gap), w, h};
}

// Maps box, in layout coordinates, to fill cell keeping its shape.
static struct overview_map fit_map(const struct overview_map *base,
		struct wlr_box box, struct wlr_fbox cell) {
	struct overview_map m = *base;
	m.scale = fmin(cell.width / MAX(1, box.width),
		cell.height / MAX(1, box.height));
	m.ox = box.x;
	m.oy = box.y;
	m.x = cell.x + (cell.width - box.width * m.scale) / 2;
	m.y = cell.y + (cell.height - box.height * m.scale) / 2;
	return m;
}

static struct wlr_scene_rect *add_outline(struct wlr_box box, int width, int radius,
		const float color[static 4]) {
	if (box.width <= 2 * width || box.height <= 2 * width) {
		return NULL;
	}
	struct wlr_scene_rect *rect = wlr_scene_rect_create(overview.tree,
		box.width, box.height, color);
	if (!rect) {
		return NULL;
	}
	wlr_scene_node_set_position(&rect->node, box.x, box.y);
	wlr_scene_rect_set_corner_radius(rect, radius);
	wlr_scene_rect_set_clipped_region(rect, (struct clipped_region){
		.corners = corner_radii_all(MAX(0, radius - width)),
		.area = {width, width, box.width - 2 * width, box.height - 2 * width},
	});
	return rect;
}

static struct sway_view *shown_view(struct sway_container *con) {
	while (con && !con->view) {
		con = con->pending.focused_inactive_child;
	}
	return con ? con->view : NULL;
}

struct card_copy {
	struct wlr_scene_tree *tree;
	struct wlr_box geometry; // of the window, in coordinates of its main surface
	int width, height; // of the card
	int radius;
};

// Copies the part of a surface inside the window geometry, which drops client
// side shadows. Reads the surface and not its scene node, which a scroll may
// have clipped. Buffer transforms are ignored.
static void copy_surface(struct wlr_surface *surface, int sx, int sy, void *data) {
	struct card_copy *copy = data;
	struct wlr_box *geo = &copy->geometry;
	struct wlr_box box = {sx, sy, surface->current.width, surface->current.height};
	struct wlr_box shown;
	if (!surface->buffer || !wlr_box_intersection(&shown, &box, geo)) {
		return;
	}
	struct wlr_scene_buffer *buffer =
		wlr_scene_buffer_create(copy->tree, &surface->buffer->base);
	if (!buffer) {
		return;
	}
	struct wlr_fbox src;
	wlr_surface_get_buffer_source_box(surface, &src);
	double src_scale_x = src.width / box.width;
	double src_scale_y = src.height / box.height;
	wlr_scene_buffer_set_source_box(buffer, &(struct wlr_fbox){
		.x = src.x + (shown.x - box.x) * src_scale_x,
		.y = src.y + (shown.y - box.y) * src_scale_y,
		.width = shown.width * src_scale_x,
		.height = shown.height * src_scale_y,
	});
	struct overview_map m = {.scale = 1};
	double scale_x = (double)copy->width / geo->width;
	double scale_y = (double)copy->height / geo->height;
	struct wlr_box dst = map_box(&m, (shown.x - geo->x) * scale_x,
		(shown.y - geo->y) * scale_y, shown.width * scale_x,
		shown.height * scale_y);
	wlr_scene_node_set_position(&buffer->node, dst.x, dst.y);
	wlr_scene_buffer_set_dest_size(buffer, dst.width, dst.height);
	if (dst.width == copy->width && dst.height == copy->height) {
		wlr_scene_buffer_set_corner_radius(buffer, copy->radius);
	}
}

static struct overview_card *add_card(struct sway_container *con,
		struct sway_workspace *ws, struct wlr_box box, int radius) {
	struct overview_card *card = calloc(1, sizeof(*card));
	if (!card) {
		return NULL;
	}
	card->con = con;
	card->ws = ws;
	card->box = box;
	list_add(overview.cards, card);

	struct wlr_scene_tree *tree = wlr_scene_tree_create(overview.tree);
	if (!tree) {
		return card;
	}
	card->node = &tree->node;
	wlr_scene_node_set_position(&tree->node, box.x, box.y);

	struct sway_view *view = shown_view(con);
	if (view && view->surface) {
		struct card_copy copy = {
			.tree = tree,
			.geometry = view->geometry,
			.width = box.width,
			.height = box.height,
			.radius = radius,
		};
		if (wlr_box_empty(&copy.geometry)) {
			copy.geometry = (struct wlr_box){
				.width = view->surface->current.width,
				.height = view->surface->current.height,
			};
		}
		wlr_surface_for_each_surface(view->surface, copy_surface, &copy);
		if (!wl_list_empty(&tree->children)) {
			return card;
		}
	}
	struct wlr_scene_rect *rect = wlr_scene_rect_create(tree,
		box.width, box.height, config->border_colors.unfocused.background);
	if (rect) {
		wlr_scene_rect_set_corner_radius(rect, radius);
	}
	return card;
}

static struct wlr_box container_box(struct sway_container *con) {
	struct sway_container_state *s = &con->pending;
	if (con->view) {
		return (struct wlr_box){s->content_x, s->content_y,
			s->content_width, s->content_height};
	}
	return (struct wlr_box){s->x, s->y, s->width, s->height};
}

static struct wlr_box add_container(struct sway_container *con,
		struct sway_workspace *ws, struct overview_map *m);

// Returns the children the overview shows. The caller frees the list.
static list_t *shown_children(list_t *children, struct sway_workspace *ws) {
	list_t *shown = create_list();
	for (int i = 0; i < children->length; i++) {
		struct sway_container *child = children->items[i];
		if (!child->node.destroying && !(ws && child == ws->fullscreen)) {
			list_add(shown, child);
		}
	}
	return shown;
}

// Lays out scroll children one after the other at their real proportions. Long
// scrolls break into lines, as text does, into as many as show them largest.
static struct wlr_box add_strip(list_t *children, bool horiz,
		struct wlr_fbox area, struct sway_workspace *ws,
		const struct overview_map *base) {
	int n = children->length;
	if (!n) {
		return (struct wlr_box){0};
	}
	double area_length = horiz ? area.width : area.height;
	double area_breadth = horiz ? area.height : area.width;
	double breadth = 1;
	for (int i = 0; i < n; i++) {
		struct sway_container *child = children->items[i];
		breadth = fmax(breadth,
			horiz ? child->pending.height : child->pending.width);
	}

	int per_line = n;
	double scale = 0, longest = 0;
	for (int per = 1; per <= n; per++) {
		double line = 0, max_line = 1;
		for (int i = 0; i < n; i++) {
			struct sway_container *child = children->items[i];
			line = i % per ? line : 0;
			line += horiz ? child->pending.width : child->pending.height;
			max_line = fmax(max_line, line);
		}
		int lines = (n + per - 1) / per;
		double fit = fmin((area_length - (per - 1) * GRID_GAP) / max_line,
			(area_breadth - (lines - 1) * GRID_GAP) / (lines * breadth));
		if (fit > scale) {
			scale = fit;
			per_line = per;
			longest = max_line;
		}
	}

	int lines = (n + per_line - 1) / per_line;
	double start = (area_length - longest * scale - (per_line - 1) * GRID_GAP) / 2;
	double across = (area_breadth - lines * breadth * scale -
		(lines - 1) * GRID_GAP) / 2;
	struct wlr_box covered = {0};
	double along = start;
	for (int i = 0; i < n; i++) {
		struct sway_container *child = children->items[i];
		if (i && i % per_line == 0) {
			along = start;
			across += breadth * scale + GRID_GAP;
		}
		struct overview_map m = *base;
		m.scale = scale;
		m.ox = child->pending.x;
		m.oy = child->pending.y;
		m.x = area.x + (horiz ? along : across);
		m.y = area.y + (horiz ? across : along);
		box_add(&covered, add_container(child, ws, &m));
		along += (horiz ? child->pending.width : child->pending.height) * scale +
			GRID_GAP;
	}
	return covered;
}

// Lays out the children of a container. Split children keep their place. Scroll
// children go in a strip. Tabbed and stacked children show only one at a time,
// so all of them go in a grid over the parent's area, in tree order.
// Returns the area the cards cover.
static struct wlr_box add_children(list_t *children,
		enum sway_container_layout layout, struct wlr_box parent,
		struct sway_workspace *ws, struct overview_map *m) {
	struct wlr_box covered = {0};
	list_t *shown = shown_children(children, ws);
	int n = shown->length;
	bool grid = n > 1 && (layout == L_TABBED || layout == L_STACKED ||
		layout_is_scroll(layout));
	if (!grid) {
		for (int i = 0; i < n; i++) {
			box_add(&covered, add_container(shown->items[i], ws, m));
		}
		list_free(shown);
		return covered;
	}

	struct wlr_box mapped = map_box(m, parent.x, parent.y,
		parent.width, parent.height);
	struct wlr_fbox area = {mapped.x, mapped.y, mapped.width, mapped.height};
	if (layout_is_scroll(layout)) {
		covered = add_strip(shown, layout == L_SCROLL_H, area, ws, m);
		list_free(shown);
		return covered;
	}
	// fills rows first: two side by side, four in two rows
	int cols = ceil(sqrt(n));
	for (int i = 0; i < n; i++) {
		struct sway_container *child = shown->items[i];
		struct wlr_fbox cell = grid_cell(area, n, cols, GRID_GAP, i);
		struct overview_map cm = fit_map(m, container_box(child), cell);
		box_add(&covered, add_container(child, ws, &cm));
	}
	list_free(shown);
	return covered;
}

// Outlines the cards of a group. The outline wraps the cards, as the container
// box includes title bars and borders that cards leave out. It goes below every
// card, so tight gaps hide it rather than let it cover a window, and outer
// levels go below inner ones. Returns the area it covers.
static struct wlr_box outline_cards(struct wlr_box covered, int radius,
		const struct overview_map *m) {
	int pad = OUTLINE_WIDTH + 1;
	covered.x -= pad;
	covered.y -= pad;
	covered.width += 2 * pad;
	covered.height += 2 * pad;
	struct wlr_scene_rect *outline = add_outline(covered, OUTLINE_WIDTH,
		radius + pad, config->border_colors.focused_inactive.border);
	if (outline && m->floor) {
		wlr_scene_node_place_above(&outline->node, m->floor);
	}
	return covered;
}

// Returns the area the container's cards and outline cover.
static struct wlr_box add_container(struct sway_container *con,
		struct sway_workspace *ws, struct overview_map *m) {
	struct wlr_box box = container_box(con);
	int radius = round(config->corner_radius * m->scale);
	if (con->view) {
		struct wlr_box mapped = map_box(m, box.x, box.y, box.width, box.height);
		add_card(con, ws, mapped, radius);
		return mapped;
	}
	list_t *children = con->pending.children;
	struct wlr_box covered = add_children(children, con->pending.layout,
		box, ws, m);
	if (children->length < 2 || wlr_box_empty(&covered)) {
		return covered;
	}
	return outline_cards(covered, radius, m);
}

static struct overview_card *card_at(double x, double y) {
	for (int i = overview.cards->length - 1; i >= 0; i--) {
		struct overview_card *card = overview.cards->items[i];
		if (wlr_box_contains_point(&card->box, x, y)) {
			return card;
		}
	}
	return NULL;
}

static struct overview_cell *cell_at(double x, double y) {
	for (int i = 0; i < overview.cells->length; i++) {
		struct overview_cell *cell = overview.cells->items[i];
		if (wlr_box_contains_point(&cell->box, x, y)) {
			return cell;
		}
	}
	return NULL;
}

static struct overview_card *selected_card(void) {
	for (int i = 0; i < overview.cards->length; i++) {
		struct overview_card *card = overview.cards->items[i];
		if (card->con == overview.selected) {
			return card;
		}
	}
	return NULL;
}

static void clear(void) {
	struct wlr_scene_node *node, *tmp;
	wl_list_for_each_safe(node, tmp, &overview.tree->children, link) {
		wlr_scene_node_destroy(node);
	}
	list_free_items_and_destroy(overview.cards);
	list_free_items_and_destroy(overview.cells);
	overview.cards = create_list();
	overview.cells = create_list();
	overview.pressed = NULL;
	overview.dragging = false;
}

static void add_group(list_t *groups, struct sway_container *con,
		struct sway_workspace *ws, struct wlr_box box) {
	struct overview_group *group = calloc(1, sizeof(*group));
	if (!group) {
		return;
	}
	group->con = con;
	group->ws = ws;
	group->box = box;
	list_add(groups, group);
}

static void add_container_groups(list_t *groups, list_t *containers,
		struct sway_workspace *ws) {
	list_t *shown = shown_children(containers, ws);
	for (int i = 0; i < shown->length; i++) {
		struct sway_container *con = shown->items[i];
		add_group(groups, con, ws, container_box(con));
	}
	list_free(shown);
}

static void add_workspace_groups(list_t *groups, struct sway_workspace *ws) {
	if (layout_is_scroll(ws->layout) && ws->tiling->length > 1) {
		struct wlr_box box;
		workspace_get_box(ws, &box);
		add_group(groups, NULL, ws, box);
	} else {
		add_container_groups(groups, ws->tiling, ws);
	}
	add_container_groups(groups, ws->floating, ws);
	if (ws->fullscreen && !ws->fullscreen->node.destroying) {
		add_group(groups, ws->fullscreen, ws, container_box(ws->fullscreen));
	}
}

static list_t *collect_groups(void) {
	list_t *groups = create_list();
	for (int i = 0; i < root->outputs->length; i++) {
		struct sway_output *output = root->outputs->items[i];
		if (overview.scope == OVERVIEW_OUTPUT && output != overview.output) {
			continue;
		}
		for (int j = 0; j < output->workspaces->length; j++) {
			struct sway_workspace *ws = output->workspaces->items[j];
			if (overview.scope != OVERVIEW_WORKSPACE ||
					ws == seat_get_focused_workspace(overview.seat)) {
				add_workspace_groups(groups, ws);
			}
		}
	}
	for (int i = 0; i < root->scratchpad->length; i++) {
		struct sway_container *con = root->scratchpad->items[i];
		if (!con->node.destroying && container_is_scratchpad_hidden(con)) {
			add_group(groups, con, NULL, container_box(con));
		}
	}
	return groups;
}

static void rebuild(void) {
	clear();
	struct wlr_box obox;
	output_get_box(overview.output, &obox);
	wlr_scene_node_set_position(&overview.tree->node, obox.x, obox.y);
	float backdrop[4] = {0, 0, 0, 0.85};
	struct wlr_scene_rect *bg = wlr_scene_rect_create(overview.tree,
		obox.width, obox.height, backdrop);

	list_t *groups = collect_groups();
	struct overview_map base = {.floor = bg ? &bg->node : NULL};
	struct wlr_fbox area = {MARGIN, MARGIN,
		obox.width - 2 * MARGIN, obox.height - 2 * MARGIN};
	// as many columns as fills the screen best with groups of their mean shape
	int n = groups->length;
	double aspects = 0;
	for (int i = 0; i < n; i++) {
		struct overview_group *group = groups->items[i];
		aspects += (double)MAX(1, group->box.width) / MAX(1, group->box.height);
	}
	int cols = n ? round(n * sqrt(area.width / (area.height * aspects))) : 1;
	cols = MAX(1, MIN(n, cols));
	for (int i = 0; i < n; i++) {
		struct overview_group *group = groups->items[i];
		struct wlr_fbox fcell = grid_cell(area, n, cols, MARGIN, i);
		struct overview_cell *cell = calloc(1, sizeof(*cell));
		if (!cell) {
			continue;
		}
		cell->ws = group->ws;
		cell->box = (struct wlr_box){round(fcell.x), round(fcell.y),
			round(fcell.width), round(fcell.height)};
		list_add(overview.cells, cell);
		if (group->con) {
			struct overview_map m = fit_map(&base, group->box, fcell);
			add_container(group->con, group->ws, &m);
			continue;
		}
		list_t *shown = shown_children(group->ws->tiling, group->ws);
		struct wlr_box covered = add_strip(shown,
			group->ws->layout == L_SCROLL_H, fcell, group->ws, &base);
		if (shown->length > 1) {
			outline_cards(covered, 0, &base);
		}
		list_free(shown);
	}
	list_free_items_and_destroy(groups);

	struct overview_card *card = selected_card();
	if (!card && overview.cards->length) {
		card = overview.cards->items[0];
		overview.selected = card->con;
	}
	if (card) {
		if (card->node) {
			wlr_scene_node_raise_to_top(card->node);
		}
		struct wlr_box box = card->box;
		int pad = OUTLINE_WIDTH + 2;
		box.x -= pad;
		box.y -= pad;
		box.width += 2 * pad;
		box.height += 2 * pad;
		add_outline(box, OUTLINE_WIDTH + 1, config->corner_radius,
			config->border_colors.focused.border);
	}
}

static void select_card(struct overview_card *card) {
	overview.selected = card->con;
	overview.moved = overview.held_modifiers != 0;
	rebuild();
}

// Moves as a reader scans the screen: to the nearest card past the current one
// that shares its row, for left and right, or its column, for up and down.
// Without one it takes the card closest by the space between their edges.
static void select_direction(int dx, int dy) {
	struct overview_card *cur = selected_card();
	if (!cur) {
		return;
	}
	struct wlr_box a = cur->box;
	struct overview_card *best = NULL;
	double best_cost = INFINITY;
	for (int i = 0; i < overview.cards->length; i++) {
		struct overview_card *card = overview.cards->items[i];
		struct wlr_box b = card->box;
		double gap = dx > 0 ? b.x - (a.x + a.width) :
			dx < 0 ? a.x - (b.x + b.width) :
			dy > 0 ? b.y - (a.y + a.height) : a.y - (b.y + b.height);
		// a pixel or two of overlap comes from rounding
		if (card == cur || gap < -2) {
			continue;
		}
		int a1 = dx ? a.y : a.x, a2 = a1 + (dx ? a.height : a.width);
		int b1 = dx ? b.y : b.x, b2 = b1 + (dx ? b.height : b.width);
		double apart = MAX(0, MAX(a1, b1) - MIN(a2, b2));
		double offset = fabs((a1 + a2) / 2.0 - (b1 + b2) / 2.0);
		double cost = (apart > 0 ? 1e6 + apart : 0) + MAX(0, gap) + offset / 100;
		if (cost < best_cost) {
			best_cost = cost;
			best = card;
		}
	}
	if (best) {
		select_card(best);
	}
}

static void select_next(int step) {
	int n = overview.cards->length;
	int index = list_find(overview.cards, selected_card());
	if (index >= 0) {
		select_card(overview.cards->items[(index + step + n) % n]);
	}
}

static void run_command(char *cmd) {
	if (!cmd) {
		return;
	}
	list_t *results = execute_command(cmd, overview.seat, NULL);
	for (int i = 0; i < results->length; i++) {
		free_cmd_results(results->items[i]);
	}
	list_free(results);
	free(cmd);
	transaction_commit_dirty();
}

static void activate(struct sway_container *con) {
	overview_close();
	if (con && !con->node.destroying) {
		// the command also leaves fullscreen and shows scratchpad windows
		run_command(format_str("[con_id=%zu] focus", con->node.id));
	}
}

void overview_handle_modifiers(uint32_t modifiers) {
	if (!overview_active() ||
			(modifiers & overview.held_modifiers) == overview.held_modifiers) {
		return;
	}
	overview.held_modifiers = 0;
	if (overview.moved) {
		activate(overview.selected);
	}
}

bool overview_handle_keysyms(const xkb_keysym_t *syms, size_t len) {
	for (size_t i = 0; i < len; i++) {
		switch (syms[i]) {
		case XKB_KEY_Escape:
			overview_close();
			return true;
		case XKB_KEY_Return:
		case XKB_KEY_KP_Enter:
			activate(overview.selected);
			return true;
		case XKB_KEY_Tab:
			select_next(1);
			return true;
		case XKB_KEY_ISO_Left_Tab:
			select_next(-1);
			return true;
		case XKB_KEY_Left:
			select_direction(-1, 0);
			return true;
		case XKB_KEY_Right:
			select_direction(1, 0);
			return true;
		case XKB_KEY_Up:
			select_direction(0, -1);
			return true;
		case XKB_KEY_Down:
			select_direction(0, 1);
			return true;
		}
	}
	return false;
}

static void cursor_local(struct sway_seat *seat, double *x, double *y) {
	struct wlr_box obox;
	output_get_box(overview.output, &obox);
	*x = seat->cursor->cursor->x - obox.x;
	*y = seat->cursor->cursor->y - obox.y;
}

static void move_to_workspace(struct sway_container *con,
		struct sway_workspace *ws) {
	// the command parser has no escape for quotes in a name
	if (strchr(ws->name, '"')) {
		return;
	}
	run_command(format_str("[con_id=%zu] move --no-auto-back-and-forth "
		"container to workspace \"%s\"", con->node.id, ws->name));
}

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	double x, y;
	cursor_local(seat, &x, &y);
	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
		if (!overview.pressed && button == BTN_LEFT) {
			overview.pressed = card_at(x, y);
			if (overview.pressed) {
				overview.press_x = x - overview.pressed->box.x;
				overview.press_y = y - overview.pressed->box.y;
			}
		}
		return;
	}
	struct overview_card *card = overview.pressed;
	if (button != BTN_LEFT || !card) {
		return;
	}
	if (!overview.dragging) {
		activate(card->con);
		return;
	}
	struct overview_cell *cell = cell_at(x, y);
	if (cell && cell->ws && cell->ws != card->ws) {
		move_to_workspace(card->con, cell->ws);
	}
	rebuild();
}

static void handle_pointer_motion(struct sway_seat *seat, uint32_t time_msec) {
	struct overview_card *card = overview.pressed;
	if (!card || !card->node) {
		return;
	}
	double x, y;
	cursor_local(seat, &x, &y);
	double nx = x - overview.press_x, ny = y - overview.press_y;
	if (!overview.dragging && fabs(nx - card->box.x) < DRAG_THRESHOLD &&
			fabs(ny - card->box.y) < DRAG_THRESHOLD) {
		return;
	}
	overview.dragging = true;
	wlr_scene_node_raise_to_top(card->node);
	wlr_scene_node_set_position(card->node, nx, ny);
}

static void handle_pointer_axis(struct sway_seat *seat,
		struct wlr_pointer_axis_event *event) {
	// windows are only pictures here; scrolling has nothing to reach
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	for (int i = overview.cards->length - 1; i >= 0; i--) {
		struct overview_card *card = overview.cards->items[i];
		if (card->con != con) {
			continue;
		}
		if (card == overview.pressed) {
			overview.pressed = NULL;
			overview.dragging = false;
		}
		if (card->node) {
			wlr_scene_node_destroy(card->node);
		}
		list_del(overview.cards, i);
		free(card);
	}
	if (overview.selected == con) {
		overview.selected = NULL;
	}
}

static void teardown(void) {
	if (!overview_active()) {
		return;
	}
	wlr_scene_node_destroy(&overview.tree->node);
	overview.tree = NULL;
	list_free_items_and_destroy(overview.cards);
	list_free_items_and_destroy(overview.cells);
	overview.cards = overview.cells = NULL;
	overview.pressed = NULL;
	overview.dragging = false;
}

static void handle_end(struct sway_seat *seat) {
	teardown();
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.rebase = handle_pointer_motion, // warps drag a card too
	.pointer_axis = handle_pointer_axis,
	.unref = handle_unref,
	.end = handle_end,
};

void overview_open(struct sway_seat *seat, enum overview_scope scope) {
	struct sway_workspace *ws = seat_get_focused_workspace(seat);
	if (overview_active() || server.session_lock.lock || !ws || !ws->output) {
		return;
	}
	seatop_end(seat);
	overview.tree = wlr_scene_tree_create(root->layer_tree);
	if (!overview.tree) {
		seatop_begin_default(seat);
		return;
	}
	wlr_scene_node_place_below(&overview.tree->node, &root->layers.seat->node);
	overview.seat = seat;
	overview.output = ws->output;
	overview.scope = scope;
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat->wlr_seat);
	overview.held_modifiers = keyboard ? wlr_keyboard_get_modifiers(keyboard) &
		(WLR_MODIFIER_LOGO | WLR_MODIFIER_ALT | WLR_MODIFIER_CTRL) : 0;
	overview.moved = false;
	overview.cards = create_list();
	overview.cells = create_list();
	struct sway_view *view = shown_view(seat_get_focused_container(seat));
	overview.selected = view ? view->container : NULL;

	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = NULL;
	cursor_set_image(seat->cursor, "default", NULL);
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
	rebuild();
}

void overview_close(void) {
	if (!overview_active()) {
		return;
	}
	struct sway_seat *seat = overview.seat;
	teardown();
	if (seat->seatop_impl == &seatop_impl) {
		seatop_begin_default(seat);
	}
}

void overview_refresh(void) {
	if (!overview_active()) {
		return;
	}
	if (list_find(root->outputs, overview.output) == -1) {
		overview_close();
		return;
	}
	rebuild();
}
