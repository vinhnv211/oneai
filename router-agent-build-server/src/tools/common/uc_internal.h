#ifndef UC_INTERNAL_H
#define UC_INTERNAL_H
#include "unified/log.h"

typedef void (*uc_conf_line_fn)(const char *key, const char *val, void *priv);
const char *uc_conf_path(void);
int uc_conf_parse(const char *path, uc_conf_line_fn fn, void *priv);

enum uc_log_level uc_log_get_level(void);
const char *uc_log_ident(void);
int uc_log_level_enabled(enum uc_log_level level);
void uc_log_always(enum uc_log_level level, const char *tag, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));
#endif
