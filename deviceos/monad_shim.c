/*
 * monad_shim — the two log_service entry points monad_entry.c relies on.
 *
 * Device OS does not compile the SDK's at_cmd/log_service.c, so the ATMN
 * table has nowhere to register and parse_param() has no definition. This
 * file supplies both with the same semantics the SDK gives them:
 *
 *   parse_param("a,b,,d", argv) -> argc = 5, argv[1..4] = "a","b",NULL,"d"
 *   (argv[0] is left alone, tokens split on ',', '[' and ']', a quoted
 *   token keeps its commas).
 *
 * monad_shim_dispatch() is what the host application calls with one line
 * of console input.
 */
#include <string.h>
#include <ctype.h>

#include "log_service.h"

#define MONAD_SHIM_LINE 192

static log_item_t *shim_tbl;
static int shim_len;

void log_service_add_table(log_item_t *tbl, int len)
{
	shim_tbl = tbl;
	shim_len = len;
}

int parse_param(char *buf, char **argv)
{
	static char tmp[MONAD_SHIM_LINE];
	char *p = tmp;
	int argc = 1;

	if (buf == NULL)
		return argc;

	strncpy(tmp, buf, sizeof(tmp) - 1);
	tmp[sizeof(tmp) - 1] = '\0';

	while (argc < MAX_ARGC && *p != '\0') {
		while (*p == ',' || *p == '[' || *p == ']') {
			if (*p == ',' && *(p + 1) == ',') {
				argv[argc++] = NULL;
				if (argc >= MAX_ARGC)
					return argc;
			}
			*p++ = '\0';
		}
		if (*p == '\0')
			break;

		if (*p == '"') {
			argv[argc++] = ++p;
			while (*p != '\0' && *p != '"')
				p++;
			if (*p == '"')
				*p++ = '\0';
		} else {
			argv[argc++] = p;
			while (*p != '\0' && *p != ',' && *p != '[' && *p != ']')
				p++;
		}
	}
	return argc;
}

/* Returns 1 if a table entry handled the line, 0 otherwise. */
int monad_shim_dispatch(char *line)
{
	char *arg;
	int i;

	while (*line == ' ' || *line == '\t')
		line++;
	if (*line == '\0')
		return 0;

	arg = strchr(line, '=');
	if (arg) {
		*arg++ = '\0';
		if (*arg == '\0')
			arg = NULL;
	}

	for (i = 0; i < shim_len; i++) {
		if (strcasecmp(line, shim_tbl[i].log_cmd) == 0) {
			shim_tbl[i].at_act(arg);
			return 1;
		}
	}
	return 0;
}
