#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/scroll.h"
#include "sway/tree/workspace.h"
#include "util.h"

static const char expected_syntax[] =
	"Expected 'scroll next|prev|up|down|left|right [<amount> [px]|page]' or "
	"'scroll snap on|off|toggle' or 'scroll preset next|prev'";

enum scroll_axis {
	AXIS_ANY,
	AXIS_HORIZONTAL,
	AXIS_VERTICAL,
};

static bool layout_matches(enum sway_container_layout layout,
		enum scroll_axis axis) {
	return axis == AXIS_ANY ? layout_is_scroll(layout) :
		layout == (axis == AXIS_HORIZONTAL ? L_SCROLL_H : L_SCROLL_V);
}

/**
 * Finds the nearest scroll around the focus that scrolls along `axis`, and
 * stores its child on the focus path in `child`.
 */
static struct sway_node *find_scroll(enum scroll_axis axis,
		struct sway_container **child) {
	struct sway_container *con = config->handler_context.container;
	struct sway_workspace *ws = config->handler_context.workspace;
	for (struct sway_container *c = con; c; c = c->pending.parent) {
		struct sway_container *parent = c->pending.parent;
		*child = c;
		if (parent && layout_matches(parent->pending.layout, axis)) {
			return &parent->node;
		}
		if (!parent && !container_is_floating(c) && c->pending.workspace &&
				layout_matches(c->pending.workspace->layout, axis)) {
			return &c->pending.workspace->node;
		}
	}
	*child = NULL;
	if (!con && ws && layout_matches(ws->layout, axis)) {
		return &ws->node;
	}
	return NULL;
}

static list_t *scroll_children(struct sway_node *node,
		enum sway_container_layout *layout) {
	if (node->type == N_WORKSPACE) {
		*layout = node->sway_workspace->layout;
		return node->sway_workspace->tiling;
	}
	*layout = node->sway_container->pending.layout;
	return node->sway_container->pending.children;
}

static struct cmd_results *scroll_snap(int argc, char **argv) {
	if (argc != 1) {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}
	struct sway_container *child;
	struct sway_node *node = find_scroll(AXIS_ANY, &child);
	if (!node) {
		return cmd_results_new(CMD_FAILURE, "The focus is not in a scroll");
	}
	struct sway_scroll *scroll = node_get_scroll(node);
	scroll->snap = parse_boolean(argv[0], scroll_snap_enabled(scroll));
	scroll->snap_set = true;
	arrange_node(node);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static struct cmd_results *scroll_preset(int argc, char **argv) {
	int dir = argc != 1 ? 0 : strcasecmp(argv[0], "next") == 0 ? 1 :
		strcasecmp(argv[0], "prev") == 0 ? -1 : 0;
	if (!dir) {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}
	struct sway_container *child;
	struct sway_node *node = find_scroll(AXIS_ANY, &child);
	if (!node || !child) {
		return cmd_results_new(CMD_FAILURE, "The focus is not in a scroll");
	}
	enum sway_container_layout layout;
	scroll_children(node, &layout);
	double *fraction = layout == L_SCROLL_H ?
		&child->width_fraction : &child->height_fraction;

	// the next preset past the current length, wrapping around
	int len = config->scroll_presets_len;
	double *presets = config->scroll_presets;
	double next = dir > 0 ? presets[0] : presets[len - 1];
	for (int i = 0; i < len; i++) {
		double p = presets[dir > 0 ? i : len - 1 - i];
		if (dir > 0 ? p > *fraction + 0.01 : p < *fraction - 0.01) {
			next = p;
			break;
		}
	}
	*fraction = next;
	node_get_scroll(node)->reveal = true;
	arrange_node(node);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static struct cmd_results *scroll_move(int argc, char **argv) {
	int dir = 0;
	enum scroll_axis axis = AXIS_VERTICAL;
	if (strcasecmp(argv[0], "next") == 0) {
		dir = 1;
		axis = AXIS_ANY;
	} else if (strcasecmp(argv[0], "prev") == 0) {
		dir = -1;
		axis = AXIS_ANY;
	} else if (strcasecmp(argv[0], "up") == 0) {
		dir = -1;
	} else if (strcasecmp(argv[0], "down") == 0) {
		dir = 1;
	} else if (strcasecmp(argv[0], "left") == 0) {
		dir = -1;
		axis = AXIS_HORIZONTAL;
	} else if (strcasecmp(argv[0], "right") == 0) {
		dir = 1;
		axis = AXIS_HORIZONTAL;
	} else {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}

	struct sway_container *child;
	struct sway_node *node = find_scroll(axis, &child);
	if (!node) {
		return cmd_results_new(CMD_FAILURE, "The focus is not in a scroll%s",
			axis == AXIS_HORIZONTAL ? " that scrolls horizontally" :
			axis == AXIS_VERTICAL ? " that scrolls vertically" : "");
	}
	struct sway_scroll *scroll = node_get_scroll(node);
	enum sway_container_layout layout;
	list_t *children = scroll_children(node, &layout);
	if (!children->length) {
		return cmd_results_new(CMD_SUCCESS, NULL);
	}

	struct sway_container *first = children->items[0];
	double view = layout == L_SCROLL_H ?
		first->child_total_width : first->child_total_height;
	if (argc == 1) {
		scroll_step(node, dir);
		return cmd_results_new(CMD_SUCCESS, NULL);
	} else if (strcasecmp(argv[1], "page") == 0 && argc == 2) {
		scroll->offset += dir * view;
	} else {
		char *end;
		double amount = strtod(argv[1], &end);
		bool px = argc == 2 || (argc == 3 && strcasecmp(argv[2], "px") == 0);
		if (*end || amount < 0 || !px) {
			return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
		}
		scroll->offset += dir * amount;
	}
	arrange_node(node);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_scroll(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "snap") == 0) {
		return scroll_snap(argc - 1, argv + 1);
	}
	if (strcasecmp(argv[0], "preset") == 0) {
		return scroll_preset(argc - 1, argv + 1);
	}
	if (argc > 3) {
		return cmd_results_new(CMD_INVALID, "%s", expected_syntax);
	}
	return scroll_move(argc, argv);
}

struct cmd_results *cmd_scroll_snap(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll_snap", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->scroll_snap = parse_boolean(argv[0], config->scroll_snap);
	if (!config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_scroll_presets(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll_presets", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	int max = sizeof(config->scroll_presets) / sizeof(config->scroll_presets[0]);
	if (argc > max) {
		return cmd_results_new(CMD_INVALID, "At most %d presets", max);
	}
	double presets[sizeof(config->scroll_presets) / sizeof(double)];
	for (int i = 0; i < argc; i++) {
		char *end;
		presets[i] = strtod(argv[i], &end);
		if (*end || presets[i] <= 0 || (i > 0 && presets[i] <= presets[i - 1])) {
			return cmd_results_new(CMD_INVALID, "Expected 'scroll_presets "
				"<fraction>...' with increasing fractions above 0");
		}
	}
	memcpy(config->scroll_presets, presets, argc * sizeof(double));
	config->scroll_presets_len = argc;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_scroll_background(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll_background", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	uint32_t color;
	if (!parse_color(argv[0], &color)) {
		return cmd_results_new(CMD_INVALID, "Invalid scroll_background color %s",
			argv[0]);
	}
	color_to_rgba(config->scroll_background, color);
	if (!config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_scroll_bar(int argc, char **argv) {
	const char usage[] = "Expected 'scroll_bar size <px>' or "
		"'scroll_bar show auto|always' or "
		"'scroll_bar vertical left|right' or 'scroll_bar horizontal top|bottom'";
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll_bar", EXPECTED_EQUAL_TO, 2))) {
		return error;
	}
	if (strcasecmp(argv[0], "size") == 0) {
		char *end;
		int size = strtol(argv[1], &end, 10);
		if (*end || size < 0) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
		config->scroll_bar_size = size;
	} else if (strcasecmp(argv[0], "show") == 0 &&
			(strcasecmp(argv[1], "auto") == 0 || strcasecmp(argv[1], "always") == 0)) {
		config->scroll_bar_auto = strcasecmp(argv[1], "auto") == 0;
	} else if (strcasecmp(argv[0], "vertical") == 0 &&
			(strcasecmp(argv[1], "left") == 0 || strcasecmp(argv[1], "right") == 0)) {
		config->scroll_bar_left = strcasecmp(argv[1], "left") == 0;
	} else if (strcasecmp(argv[0], "horizontal") == 0 &&
			(strcasecmp(argv[1], "top") == 0 || strcasecmp(argv[1], "bottom") == 0)) {
		config->scroll_bar_top = strcasecmp(argv[1], "top") == 0;
	} else {
		return cmd_results_new(CMD_INVALID, "%s", usage);
	}
	if (!config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_scroll_border(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll_border", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end;
	int border = strtol(argv[0], &end, 10);
	if (*end || border < 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'scroll_border <px>'");
	}
	config->scroll_border = border;
	if (!config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_scroll_gaps(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "scroll_gaps", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end;
	long gaps = strtol(argv[0], &end, 10);
	if (end == argv[0] || *end || gaps < 0 || gaps > 1000) {
		return cmd_results_new(CMD_INVALID, "Expected 'scroll_gaps <0-1000>'");
	}
	config->scroll_gaps = gaps;
	if (!config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
