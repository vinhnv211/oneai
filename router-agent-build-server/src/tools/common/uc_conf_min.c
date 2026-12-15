#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>
#include "uc_internal.h"

const char *uc_conf_path(void) { return "/etc/unified/unified.conf"; }

int uc_conf_parse(const char *path, uc_conf_line_fn fn, void *priv)
{
	char line[256];
	FILE *f = fopen(path, "r");
	if (!f) return -1;
	while (fgets(line, sizeof(line), f)) {
		char *eq = strchr(line, '='), *end;
		if (!eq || line[0] == '#') continue;
		*eq = '\0';
		end = eq + 1 + strcspn(eq + 1, "\r\n");
		*end = '\0';
		fn(line, eq + 1, priv);
	}
	fclose(f);
	return 0;
}
