#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/master.h"
#include "sway/tree/workspace.h"
#include "log.h"

static enum sway_container_layout parse_layout_string(char *s) {
	if (strcasecmp(s, "splith") == 0) {
		return L_HORIZ;
	} else if (strcasecmp(s, "splitv") == 0) {
		return L_VERT;
	} else if (strcasecmp(s, "tabbed") == 0) {
		return L_TABBED;
	} else if (strcasecmp(s, "stacking") == 0) {
		return L_STACKED;
	} else if (strcasecmp(s, "scrollh") == 0) {
		return L_SCROLL_H;
	} else if (strcasecmp(s, "scrollv") == 0) {
		return L_SCROLL_V;
	}
	return L_NONE;
}

static const char expected_syntax[] =
	"Expected 'layout default|tabbed|stacking|splitv|splith|scrollv|scrollh|master' or "
	"'layout toggle [split|all]' or "
	"'layout toggle [split|tabbed|stacking|splitv|splith|scrollv|scrollh] "
	"[split|tabbed|stacking|splitv|splith|scrollv|scrollh]...'";

static enum sway_container_layout toggle_split_layout(
		enum sway_container_layout layout,
		enum sway_container_layout prev_split_layout,
		struct sway_output *output) {
	if (layout == L_HORIZ) {
		return L_VERT;
	} else if (layout == L_VERT) {
		return L_HORIZ;
	} else if (prev_split_layout != L_NONE) {
		return prev_split_layout;
	} else if (config->default_orientation != L_NONE) {
		return config->default_orientation;
	} else if (output->height > output->width) {
		return L_VERT;
	}
	return L_HORIZ;
}

static enum sway_container_layout get_layout_toggle(int argc, char **argv,
		enum sway_container_layout layout,
		enum sway_container_layout prev_split_layout,
		struct sway_output *output) {
	// "layout toggle"
	if (argc == 1) {
		return toggle_split_layout(layout, prev_split_layout, output);
	}

	if (argc == 2) {
		// "layout toggle split" (same as "layout toggle")
		if (strcasecmp(argv[1], "split") == 0) {
			return toggle_split_layout(layout, prev_split_layout, output);
		}
		// "layout toggle all"
		if (strcasecmp(argv[1], "all") == 0) {
			return layout == L_HORIZ ? L_VERT :
				layout == L_VERT ? L_STACKED :
				layout == L_STACKED ? L_TABBED :
				layout == L_TABBED ? L_SCROLL_H :
				layout == L_SCROLL_H ? L_SCROLL_V : L_HORIZ;
		}
		return L_NONE;
	}

	enum sway_container_layout parsed;
	int curr = 1;
	for (; curr < argc; curr++) {
		parsed = parse_layout_string(argv[curr]);
		if (parsed == layout || (strcmp(argv[curr], "split") == 0 &&
				 (layout == L_VERT || layout == L_HORIZ))) {
			break;
		}
	}
	for (int i = curr + 1; i != curr; ++i) {
		// cycle round to find next valid layout
		if (i >= argc) {
			i = 1;
		}
		parsed = parse_layout_string(argv[i]);
		if (parsed != L_NONE) {
			return parsed;
		}
		if (strcmp(argv[i], "split") == 0) {
			return toggle_split_layout(layout, prev_split_layout, output);
		}
		// invalid layout strings are silently ignored
	}
	return L_NONE;
}

static enum sway_container_layout get_layout(int argc, char **argv,
		enum sway_container_layout layout,
		enum sway_container_layout prev_split_layout,
		struct sway_output *output) {
	// Check if assigned directly
	enum sway_container_layout parsed = parse_layout_string(argv[0]);
	if (parsed != L_NONE) {
		return parsed;
	}

	if (strcasecmp(argv[0], "default") == 0) {
		return prev_split_layout;
	}

	if (strcasecmp(argv[0], "toggle") == 0) {
		return get_layout_toggle(argc, argv, layout, prev_split_layout, output);
	}

	return L_NONE;
}

static struct cmd_results *layout_master(int argc, struct sway_container *con,
		struct sway_workspace *ws) {
	if (argc != 1) {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}
	if (con && !con->view) {
		con = seat_get_focus_inactive_view(config->handler_context.seat,
			&con->node);
	} else if (!con) {
		con = seat_get_focus_inactive_tiling(config->handler_context.seat, ws);
	}
	if (!con) {
		return cmd_results_new(CMD_FAILURE,
			"A master layout needs a window on the workspace");
	}
	if (container_is_scratchpad_hidden_or_child(con)) {
		return cmd_results_new(CMD_FAILURE,
			"Cannot change the layout of a hidden scratchpad container");
	}
	if (!master_around(con)) {
		master_create(ws, con);
		if (root->fullscreen_global) {
			arrange_root();
		} else {
			arrange_workspace(ws);
		}
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_layout(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "layout", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_container *container = config->handler_context.container;
	struct sway_workspace *workspace = config->handler_context.workspace;

	if (container && container_is_floating(container)) {
		return cmd_results_new(CMD_FAILURE,
				"Unable to change layout of floating windows");
	}

	if (strcasecmp(argv[0], "master") == 0) {
		return layout_master(argc, container, workspace);
	}

	// Operate on parent container, like i3.
	if (container) {
		container = container->pending.parent;
		// If parent has only a singe child operate on its parent and
		// flatten once, like i3
		if (container && container->pending.children->length == 1 &&
				!container->pending.master) {
			// Also check grandparent to avoid restricting layouts
			struct sway_container *parent = container->pending.parent;
			if (parent && parent->pending.children->length == 1) {
				struct sway_container *child = container->pending.children->items[0];
				struct sway_container *parent = container->pending.parent;
				container_replace(container, child);
				container_begin_destroy(container);
				container = parent;
			}
		}
	}

	// We could be working with a container OR a workspace. These are different
	// structures, so we set up pointers to they layouts so we can refer them in
	// an abstract way.
	enum sway_container_layout new_layout = L_NONE;
	enum sway_container_layout old_layout = L_NONE;
	if (container) {
		old_layout = container->pending.layout;
		new_layout = get_layout(argc, argv,
				container->pending.layout, container->prev_split_layout,
				container->pending.workspace->output);
	} else {
		old_layout = workspace->layout;
		new_layout = get_layout(argc, argv,
				workspace->layout, workspace->prev_split_layout,
				workspace->output);
	}
	if (new_layout == L_NONE) {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}
	if (container && master_is_slaves(container) && new_layout != L_VERT &&
			new_layout != L_TABBED && new_layout != L_SCROLL_V) {
		return cmd_results_new(CMD_FAILURE,
			"The slaves of a master layout can only be splitv, tabbed or scrollv");
	}
	bool was_master = container && container->pending.master;
	if (was_master) {
		master_dissolve(container);
	}
	if (new_layout != old_layout || was_master) {
		bool was_split = old_layout == L_HORIZ || old_layout == L_VERT;
		struct wlr_box box;
		if (container) {
			if (was_split) {
				container->prev_split_layout = old_layout;
			}
			container->pending.layout = new_layout;
			container_update_representation(container);
		} else if (config->handler_context.container) {
			// i3 avoids changing workspace layouts with a new container
			// https://github.com/i3/i3/blob/3cd1c45eba6de073bc4300eebb4e1cc1a0c4479a/src/con.c#L1817
			container = workspace_wrap_children(workspace);
			container->pending.layout = new_layout;
			container_update_representation(container);
		} else {
			if (was_split) {
				workspace->prev_split_layout = old_layout;
			}
			workspace->layout = new_layout;
			workspace_update_representation(workspace);
		}
		if (layout_is_scroll(new_layout)) {
			if (container) {
				container_get_box(container, &box);
				scroll_keep_child_sizes(container->pending.children,
					new_layout, &box);
			} else {
				workspace_get_box(workspace, &box);
				scroll_keep_child_sizes(workspace->tiling, new_layout, &box);
			}
			struct sway_scroll *scroll =
				container ? &container->scroll : &workspace->scroll;
			scroll->offset = 0;
			scroll->reveal = true;
		}
		if (root->fullscreen_global) {
			arrange_root();
		} else {
			arrange_workspace(workspace);
		}
	}

	return cmd_results_new(CMD_SUCCESS, NULL);
}
