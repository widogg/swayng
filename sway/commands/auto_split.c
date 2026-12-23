#include <stdlib.h>
#include <string.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "util.h"

struct cmd_results *cmd_auto_split(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "auto_split", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->auto_split = parse_boolean(argv[0], config->auto_split);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_auto_split_keep(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "auto_split_keep", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end;
	long percent = strtol(argv[0], &end, 10);
	if (end == argv[0] || (*end && strcmp(end, "%") != 0) ||
			percent < 1 || percent > 99) {
		return cmd_results_new(CMD_INVALID,
				"Expected 'auto_split_keep <1-99>'");
	}
	config->auto_split_keep = percent / 100.0;
	return cmd_results_new(CMD_SUCCESS, NULL);
}
