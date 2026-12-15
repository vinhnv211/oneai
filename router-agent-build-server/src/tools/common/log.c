#define _POSIX_C_SOURCE 200809L
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#include "unified/common.h"
#include "uc_internal.h"

#define UC_LOG_MSG_MAX    480
#define UC_ELLIPSIS       "\xe2\x80\xa6"

static char log_ident[64] = "unified";
static enum uc_log_level log_max = UC_LOG_LEVEL_INFO;
static int openlog_done;
static int conf_err_logged;
static int log_stderr;	/* copy to stderr: terminal at uc_init() or uc_log_set_stderr() */

/* Threads: the level is read and written atomically; the rate limiter state is
 * guarded by rate_lock (rate_lps is also read atomically to skip the lock when off). */
static pthread_mutex_t rate_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned int rate_lps;
static unsigned int rate_burst;
static double rate_tokens;
static struct timespec rate_last;
static unsigned int rate_suppressed;

static enum uc_log_level level_get(void)
{
	return __atomic_load_n(&log_max, __ATOMIC_RELAXED);
}

static void level_set(enum uc_log_level level)
{
	__atomic_store_n(&log_max, level, __ATOMIC_RELAXED);
}

static int parse_log_level(const char *val, enum uc_log_level *out)
{
	if (strcasecmp(val, "err") == 0) {
		*out = UC_LOG_LEVEL_ERR;
		return 0;
	}
	if (strcasecmp(val, "warn") == 0 || strcasecmp(val, "warning") == 0) {
		*out = UC_LOG_LEVEL_WARN;
		return 0;
	}
	if (strcasecmp(val, "notice") == 0) {
		*out = UC_LOG_LEVEL_NOTICE;
		return 0;
	}
	if (strcasecmp(val, "info") == 0) {
		*out = UC_LOG_LEVEL_INFO;
		return 0;
	}
	if (strcasecmp(val, "debug") == 0) {
		*out = UC_LOG_LEVEL_DEBUG;
		return 0;
	}
	return -1;
}

/* rate_lock held */
static void flush_suppressed(void)
{
	unsigned int sup;

	if (rate_suppressed == 0)
		return;
	sup = rate_suppressed;
	rate_suppressed = 0;
	syslog(LOG_DAEMON | UC_LOG_LEVEL_NOTICE,
	       "common: %u messages suppressed", sup);
}

static int rate_allow(enum uc_log_level level)
{
	struct timespec now;
	double elapsed;
	int allow = 1;

	if ((unsigned int)level <= UC_LOG_LEVEL_CRIT ||
	    __atomic_load_n(&rate_lps, __ATOMIC_RELAXED) == 0)
		return 1;

	pthread_mutex_lock(&rate_lock);
	if (rate_lps != 0) {
		clock_gettime(CLOCK_MONOTONIC, &now);
		elapsed = (double)(now.tv_sec - rate_last.tv_sec) +
		          (double)(now.tv_nsec - rate_last.tv_nsec) * 1e-9;
		if (elapsed > 0.0) {
			rate_tokens += elapsed * (double)rate_lps;
			if (rate_tokens > (double)rate_burst)
				rate_tokens = (double)rate_burst;
			rate_last = now;
		}

		if (rate_tokens < 1.0) {
			if (rate_suppressed < UINT_MAX)
				rate_suppressed++;
			allow = 0;
		} else {
			rate_tokens -= 1.0;
			flush_suppressed();
		}
	}
	pthread_mutex_unlock(&rate_lock);
	return allow;
}

static void conf_line(const char *key, const char *val, void *priv)
{
	enum uc_log_level parsed;

	(void)priv;
	if (strcmp(key, "log_level") != 0)
		return;
	if (parse_log_level(val, &parsed) == 0) {
		level_set(parsed);
	} else {
		level_set(UC_LOG_LEVEL_INFO);
		uc_log(UC_LOG_LEVEL_WARN, "common",
		       "invalid log_level '%s' in %s, using info", val, uc_conf_path());
	}
}

/* log_level (C09) is read here at uc_init, not through conf.c: the level applies from
 * the first line, and the other keys are checked only by the modules that use them */
static void load_conf_log_level(void)
{
	level_set(UC_LOG_LEVEL_INFO);
	if (uc_conf_parse(uc_conf_path(), conf_line, NULL) != 0 && !conf_err_logged) {
		conf_err_logged = 1;
		uc_log(UC_LOG_LEVEL_ERR, "common",
		       "cannot read %s, using defaults", uc_conf_path());
	}
}

void uc_init(const char *service)
{
	if (!openlog_done) {
		if (service && *service) {
			strncpy(log_ident, service, sizeof(log_ident) - 1);
			log_ident[sizeof(log_ident) - 1] = '\0';
		}
		openlog(log_ident, LOG_PID | LOG_NDELAY, LOG_DAEMON);
		openlog_done = 1;
		{
			const char *env = getenv("UNIFIED_LOG_STDERR");

			if (env && (*env == '0' || *env == '1'))
				uc_log_set_stderr(*env == '1');
			else
				uc_log_set_stderr(isatty(STDERR_FILENO));
		}
	}
	load_conf_log_level();
}

void uc_log_set_stderr(int on)
{
	__atomic_store_n(&log_stderr, on ? 1 : 0, __ATOMIC_RELAXED);
}

void uc_log_set_level(enum uc_log_level level)
{
	if ((unsigned int)level <= UC_LOG_LEVEL_DEBUG)
		level_set(level);
}

enum uc_log_level uc_log_get_level(void)
{
	return level_get();
}

const char *uc_log_ident(void)
{
	return log_ident;
}

int uc_log_level_enabled(enum uc_log_level level)
{
	return (unsigned int)level <= (unsigned int)level_get() &&
	       (unsigned int)level <= UC_LOG_LEVEL_DEBUG;
}

void uc_log_set_rate(unsigned int lines_per_s, unsigned int burst)
{
	pthread_mutex_lock(&rate_lock);
	flush_suppressed();
	if (lines_per_s == 0 || burst == 0) {
		__atomic_store_n(&rate_lps, 0, __ATOMIC_RELAXED);
		rate_burst = 0;
		rate_tokens = 0.0;
	} else {
		rate_burst = burst;
		rate_tokens = (double)burst;
		clock_gettime(CLOCK_MONOTONIC, &rate_last);
		__atomic_store_n(&rate_lps, lines_per_s, __ATOMIC_RELAXED);
	}
	pthread_mutex_unlock(&rate_lock);
}

/* Rate limit, format, truncate and write one line; the level filter is the caller's */
static void log_write(enum uc_log_level level, const char *tag, const char *fmt, va_list ap)
{
	char msg[UC_LOG_MSG_MAX + 16];
	char out[64 + UC_LOG_MSG_MAX + 4];
	const char *use_tag;
	int n;

	if ((unsigned int)level > UC_LOG_LEVEL_DEBUG || !fmt)
		return;

	if (!rate_allow(level))
		return;

	n = vsnprintf(msg, sizeof(msg), fmt, ap);
	if (n < 0)
		return;

	if ((size_t)n > UC_LOG_MSG_MAX) {
		size_t cut = UC_LOG_MSG_MAX - (sizeof(UC_ELLIPSIS) - 1);
		while (cut > 0 && ((unsigned char)msg[cut] & 0xC0) == 0x80)
			cut--;
		memcpy(msg + cut, UC_ELLIPSIS, sizeof(UC_ELLIPSIS));
	}

	use_tag = (tag && *tag) ? tag : "common";
	snprintf(out, sizeof(out), "%s: %s", use_tag, msg);
	syslog(LOG_DAEMON | (int)level, "%s", out);
	if (__atomic_load_n(&log_stderr, __ATOMIC_RELAXED)) {
		static const char *const names[] = { "emerg", "alert", "crit", "err", "warning",
						     "notice", "info", "debug" };

		fprintf(stderr, "%s %s\n", names[level], out);
	}
}

void uc_log(enum uc_log_level level, const char *tag, const char *fmt, ...)
{
	va_list ap;

	if ((unsigned int)level > (unsigned int)level_get())
		return;
	va_start(ap, fmt);
	log_write(level, tag, fmt, ap);
	va_end(ap);
}

void uc_log_always(enum uc_log_level level, const char *tag, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	log_write(level, tag, fmt, ap);
	va_end(ap);
}
