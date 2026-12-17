#include <stdlib.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/tree/arrange.h"
#include "util.h"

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
