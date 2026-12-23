#include <stdlib.h>
#include "sway/commands.h"
#include "sway/config.h"

struct cmd_results *cmd_ipc_buffer_limit(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "ipc_buffer_limit", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	char *end;
	long mib = strtol(argv[0], &end, 10);
	if (end == argv[0] || *end || mib < 1 || mib > 1024) {
		return cmd_results_new(CMD_INVALID,
				"Expected 'ipc_buffer_limit <1-1024>'");
	}
	config->ipc_buffer_limit = (size_t)mib * 1024 * 1024;
	return cmd_results_new(CMD_SUCCESS, NULL);
}
