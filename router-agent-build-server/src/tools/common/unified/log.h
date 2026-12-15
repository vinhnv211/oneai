/**
 * @file log.h
 * @brief UL001-M06.01 Log library of libucommon.
 *
 * Included by <unified/common.h>; programs include that header only.
 *
 * Lines go to syslog(3) with facility LOG_DAEMON, the ident given to uc_init() and the
 * text "<tag>: <message>" (at most 480 bytes, longer text is cut and ends with "…").
 * The run-time level comes from log_level of /etc/unified/unified.conf (read by
 * uc_init()), uc_log_set_level() or the ubus control of uc_log_ctl_start().
 *
 * Threads: uc_log(), uc_log_json(), uc_log_set_level(), uc_log_set_rate() and
 * uc_mask_register() may be called from any thread. uc_init() and uc_log_ctl_start()
 * are called once, from the main thread, before other threads start.
 */
#ifndef UNIFIED_LOG_H
#define UNIFIED_LOG_H

/* ==== Includes ==== */
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==== Constants ==== */
/**
 * @brief Most verbose level compiled in by the UC_LOG_* macros.
 * @details The build sets it from CONFIG_UNIFIED_LOG_MAX_LEVEL of platform_config
 *          (err .. debug, default debug). A macro above this level is not compiled
 *          in: no format string in the binary and its arguments are not evaluated.
 */
#ifndef UC_LOG_BUILD_LEVEL
#define UC_LOG_BUILD_LEVEL UC_LOG_LEVEL_DEBUG
#endif

/* ==== Types ==== */
struct json_object;

/** @brief Log levels of syslog(3): a smaller value is more severe. */
enum uc_log_level {
	UC_LOG_LEVEL_EMERG = 0,		/**< System is unusable */
	UC_LOG_LEVEL_ALERT = 1,		/**< Action must be taken immediately */
	UC_LOG_LEVEL_CRIT = 2,		/**< Critical condition; never rate limited */
	UC_LOG_LEVEL_ERR = 3,		/**< Error */
	UC_LOG_LEVEL_WARN = 4,		/**< Warning */
	UC_LOG_LEVEL_NOTICE = 5,	/**< Normal but significant condition */
	UC_LOG_LEVEL_INFO = 6,		/**< Informational (default run-time level) */
	UC_LOG_LEVEL_DEBUG = 7,		/**< Debug details */
};

/**
 * @brief Decide whether a JSON member is masked by uc_log_json().
 * @param[in] key  Name of the member; not NULL.
 * @param[in] path JSON Pointer of the member from the logged object, e.g. "/wan/psk";
 *                 not NULL.
 * @return true to replace the value by "***", false to keep the default decision.
 * @par Context
 *      Called by uc_log_json(), in the thread of its caller; must not log.
 * @since 1.0.0
 */
typedef bool (*uc_mask_fn_t)(const char *key, const char *path);

/* ==== Functions ==== */
/* ---- Level and rate ---- */

/**
 * @brief Set the most verbose level written by this process.
 * @details Overrides log_level of unified.conf until the process ends or the level is
 *          changed again. Levels above UC_LOG_BUILD_LEVEL stay absent from the macros.
 * @param[in] level UC_LOG_LEVEL_EMERG .. UC_LOG_LEVEL_DEBUG; another value is ignored.
 * @par Context
 *      Any thread.
 * @since 1.0.0
 */
void uc_log_set_level(enum uc_log_level level);

/**
 * @brief Limit the rate of log lines of this process (token bucket).
 * @details Lines over the limit are dropped and counted; when the bucket refills, one
 *          line "common: <n> messages suppressed" is written. Lines at
 *          UC_LOG_LEVEL_CRIT or more severe are never limited. Off by default.
 * @param[in] lines_per_s Refill rate in lines per second; 0 turns the limit off.
 * @param[in] burst       Bucket size in lines; 0 turns the limit off.
 * @par Context
 *      Any thread.
 * @since 1.0.0
 */
void uc_log_set_rate(unsigned int lines_per_s, unsigned int burst);

/**
 * @brief Copy log lines to stderr as well as syslog.
 * @details uc_init() turns the copy on when stderr is a terminal (a program started by
 *          hand, e.g. through lxc-attach), off otherwise (procd services, pipes);
 *          UNIFIED_LOG_STDERR=1 or 0 in the environment forces it. Copied lines are
 *          those that pass the level filter, as "<level> <tag>: <message>".
 * @param[in] on Non-zero to copy, 0 to stop.
 * @par Context
 *      Any thread.
 * @since 1.2.0
 */
void uc_log_set_stderr(int on);

/**
 * @brief Expose the log level of this process on the local ubus.
 * @details Registers object "unified-log.<service>" with methods get_log_level and
 *          set_log_level on the bus of the container (/var/run/ubus/ubus.sock, never
 *          the host bus), so the level can be changed without a restart. When ubusd
 *          is not up yet, or after it restarts, the control keeps trying every 5 s
 *          from the uloop; a WARN is logged once. The program keeps working either way.
 * @return 0 when the object is on the bus; a negative value when it is not yet.
 * @retval -1 No ubusd to connect to.
 * @retval -2 Connected, but the object could not be registered.
 * @par Context
 *      Main thread, once, after uc_init() and uloop_init(); the program runs the uloop.
 * @since 1.0.0
 */
int uc_log_ctl_start(void);

/* ---- Masking ---- */

/**
 * @brief Add a rule that marks more JSON members as sensitive for uc_log_json().
 * @details The default rule masks members named password, passwd, passphrase, psk,
 *          key, secret, token or pin (ignoring case, also as a suffix after '_', '-',
 *          '.' or a camelCase boundary). libuipc registers the x-sensitive paths of the
 *          contract here; libucommon does not depend on libuipc.
 * @param[in] fn Hook asked for every member; NULL removes the hook.
 * @par Context
 *      Any thread. One hook per process: a new call replaces the previous hook.
 * @since 1.0.0
 */
void uc_mask_register(uc_mask_fn_t fn);

/* ---- Writing ---- */

/**
 * @brief Write one formatted line when @p level passes the run-time level.
 * @param[in] level Level of the line.
 * @param[in] tag   Short lower-case tag of the module (coding-convention section 4);
 *                  NULL or "" writes "common".
 * @param[in] fmt   printf(3) format, followed by its arguments; NULL writes nothing.
 * @par Context
 *      Any thread. No system call when the level is filtered out.
 * @see UC_LOG_ERROR(), UC_LOG_INFO()
 * @since 1.0.0
 */
void uc_log(enum uc_log_level level, const char *tag, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

/**
 * @brief Write a JSON value with its sensitive members replaced by "***".
 * @details The value is copied and masked, then written as "<prefix>: <json>". When
 *          memory runs out while masking, "<prefix>: <masked>" is written instead.
 * @param[in] level  Level of the line.
 * @param[in] tag    Module tag, as for uc_log().
 * @param[in] prefix Text before the JSON; NULL or "" writes the JSON alone.
 * @param[in] obj    Value to write; not modified; NULL writes "null".
 * @par Context
 *      Any thread.
 * @see uc_mask_register(), UC_LOG_JSON()
 * @since 1.0.0
 */
void uc_log_json(enum uc_log_level level, const char *tag,
		 const char *prefix, struct json_object *obj);

/* ==== Function-like macros ==== */

/**
 * @brief uc_log() at a level known at build time, removed above UC_LOG_BUILD_LEVEL.
 * @details The condition is a constant, not an #if: a removed call is still checked
 *          by the compiler (printf format, unused variables).
 * @param level Level of the line.
 * @param tag   Module tag.
 * @param ...   printf(3) format and its arguments.
 */
#define UC_LOG_AT(level, tag, ...) \
	do { \
		enum uc_log_level uc_log_at_level_ = (enum uc_log_level)(level); \
		if ((int)uc_log_at_level_ <= (int)(UC_LOG_BUILD_LEVEL)) \
			uc_log(uc_log_at_level_, (tag), __VA_ARGS__); \
	} while (0)

/**
 * @brief uc_log() at UC_LOG_LEVEL_ERR.
 * @param tag Module tag.
 * @param ... printf(3) format and its arguments.
 */
#define UC_LOG_ERROR(tag, ...)   UC_LOG_AT(UC_LOG_LEVEL_ERR, tag, __VA_ARGS__)

/**
 * @brief uc_log() at UC_LOG_LEVEL_WARN.
 * @param tag Module tag.
 * @param ... printf(3) format and its arguments.
 */
#define UC_LOG_WARNING(tag, ...) UC_LOG_AT(UC_LOG_LEVEL_WARN, tag, __VA_ARGS__)

/**
 * @brief uc_log() at UC_LOG_LEVEL_NOTICE.
 * @param tag Module tag.
 * @param ... printf(3) format and its arguments.
 */
#define UC_LOG_NOTICE(tag, ...)  UC_LOG_AT(UC_LOG_LEVEL_NOTICE, tag, __VA_ARGS__)

/**
 * @brief uc_log() at UC_LOG_LEVEL_INFO.
 * @param tag Module tag.
 * @param ... printf(3) format and its arguments.
 */
#define UC_LOG_INFO(tag, ...)    UC_LOG_AT(UC_LOG_LEVEL_INFO, tag, __VA_ARGS__)

/**
 * @brief uc_log() at UC_LOG_LEVEL_DEBUG.
 * @param tag Module tag.
 * @param ... printf(3) format and its arguments.
 */
#define UC_LOG_DEBUG(tag, ...)   UC_LOG_AT(UC_LOG_LEVEL_DEBUG, tag, __VA_ARGS__)

/**
 * @brief uc_log_json() at a level known at build time, removed above UC_LOG_BUILD_LEVEL.
 * @param level  Level of the line.
 * @param tag    Module tag.
 * @param prefix Text before the JSON.
 * @param obj    struct json_object * to write.
 */
#define UC_LOG_JSON(level, tag, prefix, obj) \
	do { \
		enum uc_log_level uc_log_json_level_ = (enum uc_log_level)(level); \
		if ((int)uc_log_json_level_ <= (int)(UC_LOG_BUILD_LEVEL)) \
			uc_log_json(uc_log_json_level_, (tag), (prefix), (obj)); \
	} while (0)

#ifdef __cplusplus
}
#endif

#endif /* UNIFIED_LOG_H */
