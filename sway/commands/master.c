#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/master.h"
#include "util.h"

static struct cmd_results *settings_changed(void) {
	if (!config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static bool parse_number(const char *arg, const char *unit, long min, long max,
		long *number) {
	char *end;
	*number = strtol(arg, &end, 10);
	return end != arg && (!*end || strcmp(end, unit) == 0) &&
		*number >= min && *number <= max;
}

struct cmd_results *cmd_master(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "master", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "promote") != 0) {
		return cmd_results_new(CMD_INVALID, "Expected 'master promote'");
	}
	struct sway_container *con = config->handler_context.container;
	struct sway_container *master = con ? master_around(con) : NULL;
	if (!master || !master_is_slaves(con->pending.parent)) {
		return cmd_results_new(CMD_FAILURE,
			"The focus is not on a slave of a master layout");
	}
	if (!con->pending.workspace) {
		return cmd_results_new(CMD_FAILURE,
			"Cannot promote a window hidden in the scratchpad");
	}
	container_swap(con, master->pending.children->items[0]);
	arrange_root();
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_master_width(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "master_width", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	long percent;
	if (!parse_number(argv[0], "%", 1, 99, &percent)) {
		return cmd_results_new(CMD_INVALID, "Expected 'master_width <1-99>'");
	}
	config->master_width = percent / 100.0;
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static struct cmd_results *set_pixels(int argc, char **argv, const char *name,
		int *setting) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, name, EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	long pixels = -1;
	if (strcasecmp(argv[0], "default") != 0 &&
			!parse_number(argv[0], "px", 0, 1000, &pixels)) {
		return cmd_results_new(CMD_INVALID,
			"Expected '%s <0-1000>|default'", name);
	}
	*setting = pixels;
	return settings_changed();
}

struct cmd_results *cmd_master_background(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "master_background", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	bool set = strcasecmp(argv[0], "default") != 0;
	uint32_t color;
	if (set) {
		if (!parse_color(argv[0], &color)) {
			return cmd_results_new(CMD_INVALID,
				"Expected 'master_background <color>|default'");
		}
		color_to_rgba(config->master_background, color);
	}
	config->master_background_set = set;
	return settings_changed();
}

struct cmd_results *cmd_master_border(int argc, char **argv) {
	return set_pixels(argc, argv, "master_border", &config->master_border);
}

struct cmd_results *cmd_master_outer_border(int argc, char **argv) {
	return set_pixels(argc, argv, "master_outer_border",
		&config->master_outer_border);
}

struct cmd_results *cmd_master_outer_gaps(int argc, char **argv) {
	return set_pixels(argc, argv, "master_outer_gaps",
		&config->master_outer_gaps);
}

struct cmd_results *cmd_master_new_window(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "master_new_window", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "master") == 0) {
		config->new_window_is_master = true;
	} else if (strcasecmp(argv[0], "slave") == 0) {
		config->new_window_is_master = false;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'master_new_window master|slave'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_slave_new_window(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "slave_new_window", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "after") == 0) {
		config->slave_new_window = SLAVE_NEW_AFTER;
	} else if (strcasecmp(argv[0], "end") == 0) {
		config->slave_new_window = SLAVE_NEW_END;
	} else if (strcasecmp(argv[0], "beginning") == 0) {
		config->slave_new_window = SLAVE_NEW_BEGINNING;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'slave_new_window after|end|beginning'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_slave_layout(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "slave_layout", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "splitv") == 0) {
		config->slave_layout = L_VERT;
	} else if (strcasecmp(argv[0], "tabbed") == 0) {
		config->slave_layout = L_TABBED;
	} else if (strcasecmp(argv[0], "scrollv") == 0) {
		config->slave_layout = L_SCROLL_V;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'slave_layout splitv|tabbed|scrollv'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_slave_scale(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "slave_scale", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	long percent;
	if (!parse_number(argv[0], "%", 25, 100, &percent)) {
		return cmd_results_new(CMD_INVALID, "Expected 'slave_scale <25-100>'");
	}
	config->slave_scale = percent / 100.0;
	return settings_changed();
}

struct cmd_results *cmd_slave_scale_x11(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "slave_scale_x11", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->slave_scale_x11 = parse_boolean(argv[0], config->slave_scale_x11);
	return settings_changed();
}
