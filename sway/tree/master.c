#include "list.h"
#include "sway/config.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/master.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"

bool master_is_slaves(struct sway_container *con) {
	return con->pending.slaves && con->pending.parent &&
		con->pending.parent->pending.master;
}

struct sway_container *master_around(struct sway_container *con) {
	struct sway_container *parent = con->pending.parent;
	if (parent && master_is_slaves(parent)) {
		parent = parent->pending.parent;
	}
	return parent && parent->pending.master ? parent : NULL;
}

struct sway_container *master_get_slaves(struct sway_container *master) {
	list_t *children = master->pending.children;
	for (int i = 0; i < children->length; i++) {
		struct sway_container *child = children->items[i];
		if (child->pending.slaves) {
			return child;
		}
	}
	return NULL;
}

int master_outline(void) {
	return config->master_outer_border < 0 ?
		config->border_thickness : config->master_outer_border;
}

int master_covered_outline(struct sway_container_state *master) {
	return master->scroll_outlined ?
		MAX(0, master_outline() - master->scroll_inset) : 0;
}

static int window_border(struct sway_container *con) {
	if (con->pending.border == B_NONE) {
		return 0;
	}
	return config->master_border < 0 ?
		con->pending.border_thickness : config->master_border;
}

int master_shared_border(struct sway_container *master) {
	struct sway_container *slaves = master_get_slaves(master);
	if (!slaves) {
		return 0;
	}
	int shared = window_border(master->pending.children->items[0]);
	for (int i = 0; i < slaves->pending.children->length; i++) {
		shared = MIN(shared, window_border(slaves->pending.children->items[i]));
	}
	return shared;
}

double master_content_scale(struct sway_container *con) {
#if WLR_HAS_XWAYLAND
	// All X11 windows share one coordinate space without scales, where a scaled
	// one is larger than its slave: input misses the part past the screen or
	// below another window.
	if (!config->slave_scale_x11 && con->view &&
			con->view->type == SWAY_VIEW_XWAYLAND) {
		return 1;
	}
#endif
	for (; con; con = con->pending.parent) {
		if (con->pending.fullscreen_mode != FULLSCREEN_NONE) {
			return 1;
		}
		if (master_is_slaves(con)) {
			return config->slave_scale;
		}
	}
	return 1;
}

static void insert_window(struct sway_container *parent,
		struct sway_container *con, int index) {
	con->width_fraction = con->height_fraction = 0;
	container_insert_child(parent, con, index);
}

// Replaces the groups in a container, except `keep`, with their windows.
static bool flatten_groups(struct sway_container *parent,
		struct sway_container *keep) {
	list_t *children = parent->pending.children;
	bool changed = false;
	for (int i = 0; i < children->length;) {
		struct sway_container *child = children->items[i];
		if (child->view || child == keep || child->pending.fullscreen_mode) {
			i++;
			continue;
		}
		changed = true;
		if (child->pending.children->length) {
			insert_window(parent, child->pending.children->items[0], i);
		} else {
			container_begin_destroy(child);
		}
	}
	return changed;
}

static bool normalize(struct sway_container *master) {
	list_t *children = master->pending.children;
	struct sway_container *slaves = master_get_slaves(master);
	bool changed = flatten_groups(master, slaves);
	if (slaves) {
		changed |= flatten_groups(slaves, NULL);
		if (children->items[children->length - 1] != slaves) {
			list_move_to_end(children, slaves);
			changed = true;
		}
		if (children->length == 1 && slaves->pending.children->length) {
			insert_window(master, slaves->pending.children->items[0], 0);
			changed = true;
		}
		if (!slaves->pending.children->length) {
			container_begin_destroy(slaves);
			slaves = NULL;
			changed = true;
		}
	}
	if (children->length > (slaves ? 2 : 1)) {
		if (!slaves) {
			slaves = container_create(NULL);
			slaves->pending.layout = config->slave_layout;
			slaves->pending.slaves = true;
			container_add_child(master, slaves);
		}
		for (int i = 0; children->length > 2; i++) {
			insert_window(slaves, children->items[1], i);
		}
		changed = true;
	}
	if (changed && slaves) {
		struct sway_container *first = children->items[0];
		first->width_fraction = master->master_width;
		slaves->width_fraction = 1 - master->master_width;
	}
	return changed;
}

void master_normalize(struct sway_container *con) {
	struct sway_container *master =
		con->pending.master ? con : master_around(con);
	// a hidden layout has no workspace, which moving its windows needs
	if (!master || master->node.destroying || !master->pending.workspace ||
			!master->pending.children->length) {
		return;
	}
	// a window that comes, goes or changes its border can change the overlap
	int shared = master_shared_border(master);
	if (normalize(master) || master->master_shared_border != shared) {
		container_update_representation(master);
		arrange_container(master);
	}
}

void master_create(struct sway_workspace *ws, struct sway_container *con) {
	struct sway_container *master = workspace_wrap_children(ws);
	ws->layout = L_HORIZ;
	master->pending.layout = L_HORIZ;
	master->pending.master = true;
	master->master_width = config->master_width;

	struct sway_container *old_parent = con->pending.parent;
	insert_window(master, con, 0);
	container_reap_empty(old_parent);
	normalize(master);
	container_update_representation(master);
}

void master_dissolve(struct sway_container *master) {
	list_t *children = master->pending.children;
	struct sway_container *slaves = master_get_slaves(master);
	if (slaves) {
		while (slaves->pending.children->length) {
			insert_window(master, slaves->pending.children->items[0],
				children->length);
		}
		container_begin_destroy(slaves);
	}
	for (int i = 0; i < children->length; i++) {
		struct sway_container *child = children->items[i];
		child->width_fraction = child->height_fraction = 0;
	}
	master->pending.master = false;
	master->pending.scroll_outlined = false;
	master->pending.scroll_inset = 0;
}

void master_insert(struct sway_container *target, struct sway_container *con) {
	struct sway_container *master = master_around(target);
	struct sway_container *slaves = master_get_slaves(master);
	bool in_slaves = slaves &&
		(target == slaves || target->pending.parent == slaves);
	if (!in_slaves && config->new_window_is_master) {
		insert_window(master, con, 0);
		return;
	}
	if (!slaves) {
		// master_normalize() makes room for it
		insert_window(master, con, master->pending.children->length);
		return;
	}

	int index = 0;
	if (config->slave_new_window == SLAVE_NEW_END) {
		index = slaves->pending.children->length;
	} else if (config->slave_new_window == SLAVE_NEW_AFTER) {
		struct sway_node *active = &target->node;
		if (target->pending.parent != slaves) {
			active = seat_get_active_tiling_child(
				input_manager_current_seat(), &slaves->node);
		}
		index = active ?
			container_sibling_index(active->sway_container) + 1 : 0;
	}
	insert_window(slaves, con, index);
}
