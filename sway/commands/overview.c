#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/desktop/overview.h"
#include "sway/input/seat.h"
#include "util.h"

struct cmd_results *cmd_overview(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "overview", EXPECTED_AT_MOST, 2))) {
		return error;
	}
	enum overview_scope scope = OVERVIEW_ALL;
	if (argc && strcasecmp(argv[argc - 1], "current") == 0) {
		scope = OVERVIEW_OUTPUT;
		argc--;
	} else if (argc && strcasecmp(argv[argc - 1], "workspace") == 0) {
		scope = OVERVIEW_WORKSPACE;
		argc--;
	} else if (argc && strcasecmp(argv[argc - 1], "all") == 0) {
		argc--;
	}
	if (argc > 1) {
		return cmd_results_new(CMD_INVALID, "Expected "
			"'overview [enable|disable|toggle] [all|current|workspace]'");
	}
	bool open = parse_boolean(argc ? argv[0] : "toggle", overview_active());
	if (!open) {
		overview_close();
	} else if (!overview_active()) {
		overview_open(config->handler_context.seat, scope);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
