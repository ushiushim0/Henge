/* The part of GLib that libslirp 4.9 uses, for the Android build (android/Makefile builds libslirp
   from source with this in place of glib.h). libslirp needs GLib only for allocation, logging and
   assertions, byte order, GString, GRand and a few string helpers; the one thing it would spawn a
   process for (a guestfwd "exec" forward, which Henge never sets up) fails here as unsupported.
   The rest of GLib, and its event loop, are not needed: hengevm runs libslirp's poll loop itself. */
#ifndef HENGE_GLIB_SHIM_H
#define HENGE_GLIB_SHIM_H

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef char gchar;
typedef unsigned char guchar;
typedef int gint;
typedef unsigned int guint;
typedef short gshort;
typedef unsigned short gushort;
typedef long glong;
typedef unsigned long gulong;
typedef int8_t gint8;
typedef uint8_t guint8;
typedef int16_t gint16;
typedef uint16_t guint16;
typedef int32_t gint32;
typedef uint32_t guint32;
typedef int64_t gint64;
typedef uint64_t guint64;
typedef size_t gsize;
typedef ptrdiff_t gssize;
typedef int gboolean;
typedef void *gpointer;
typedef const void *gconstpointer;
typedef gchar **GStrv;
typedef int GPid;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#define GLIB_MAJOR_VERSION 2
#define GLIB_MINOR_VERSION 80
#define GLIB_MICRO_VERSION 0
#define GLIB_CHECK_VERSION(major, minor, micro)                                                            \
    (GLIB_MAJOR_VERSION > (major) || (GLIB_MAJOR_VERSION == (major) && GLIB_MINOR_VERSION > (minor)) ||    \
     (GLIB_MAJOR_VERSION == (major) && GLIB_MINOR_VERSION == (minor) && GLIB_MICRO_VERSION >= (micro)))
#define GLIB_SIZEOF_VOID_P __SIZEOF_POINTER__
#define G_OS_UNIX 1

#define G_LITTLE_ENDIAN 1234
#define G_BIG_ENDIAN 4321
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define G_BYTE_ORDER G_BIG_ENDIAN
#define GUINT16_TO_BE(v) ((guint16)(v))
#define GUINT32_TO_BE(v) ((guint32)(v))
#else
#define G_BYTE_ORDER G_LITTLE_ENDIAN
#define GUINT16_TO_BE(v) ((guint16)__builtin_bswap16((guint16)(v)))
#define GUINT32_TO_BE(v) ((guint32)__builtin_bswap32((guint32)(v)))
#endif
#define GUINT16_FROM_BE(v) GUINT16_TO_BE(v)
#define GUINT32_FROM_BE(v) GUINT32_TO_BE(v)
#define GINT16_TO_BE(v) ((gint16)GUINT16_TO_BE((guint16)(v)))
#define GINT32_TO_BE(v) ((gint32)GUINT32_TO_BE((guint32)(v)))
#define GINT16_FROM_BE(v) GINT16_TO_BE(v)
#define GINT32_FROM_BE(v) GINT32_TO_BE(v)

#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef ABS
#define ABS(a) (((a) < 0) ? -(a) : (a))
#endif
#ifndef CLAMP
#define CLAMP(x, low, high) (((x) > (high)) ? (high) : (((x) < (low)) ? (low) : (x)))
#endif

#define G_LIKELY(e) __builtin_expect(!!(e), 1)
#define G_UNLIKELY(e) __builtin_expect(!!(e), 0)
#define G_STATIC_ASSERT(e) _Static_assert(e, #e)
#define G_N_ELEMENTS(a) (sizeof(a) / sizeof((a)[0]))
#define G_GNUC_PRINTF(f, a) __attribute__((format(printf, f, a)))
#define G_GNUC_UNUSED __attribute__((unused))
#define G_STRFUNC ((const char *)__func__)
#ifndef G_LOG_DOMAIN
#define G_LOG_DOMAIN "Slirp"
#endif

/* ---- Logging and assertions: to stderr (the engine's log), as GLib's default handler writes ---- */
void g_shim_log(const char *level, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
#define g_error(...) (g_shim_log("ERROR", __VA_ARGS__), abort())
#define g_critical(...) g_shim_log("CRITICAL", __VA_ARGS__)
#define g_warning(...) g_shim_log("WARNING", __VA_ARGS__)
#define g_warning_once(...)                                                                                \
    do {                                                                                                   \
        static int g_shim_warned;                                                                          \
        if (!g_shim_warned) {                                                                              \
            g_shim_warned = 1;                                                                             \
            g_warning(__VA_ARGS__);                                                                        \
        }                                                                                                  \
    } while (0)
#define g_debug(...) ((void)0)
#define g_assert(e)                                                                                        \
    do {                                                                                                   \
        if (G_UNLIKELY(!(e))) g_error("%s:%d: assertion failed: %s", __FILE__, __LINE__, #e);             \
    } while (0)
#define g_assert_not_reached() g_error("%s:%d: should not be reached", __FILE__, __LINE__)
#define g_warn_if_reached() g_warning("%s:%d: should not be reached", __FILE__, __LINE__)
#define g_warn_if_fail(e)                                                                                  \
    do {                                                                                                   \
        if (G_UNLIKELY(!(e))) g_warning("%s:%d: '%s' failed", __FILE__, __LINE__, #e);                    \
    } while (0)
#define g_return_if_fail(e)                                                                                \
    do {                                                                                                   \
        if (G_UNLIKELY(!(e))) {                                                                            \
            g_critical("%s: assertion '%s' failed", __func__, #e);                                         \
            return;                                                                                        \
        }                                                                                                  \
    } while (0)
#define g_return_val_if_fail(e, v)                                                                         \
    do {                                                                                                   \
        if (G_UNLIKELY(!(e))) {                                                                            \
            g_critical("%s: assertion '%s' failed", __func__, #e);                                         \
            return (v);                                                                                    \
        }                                                                                                  \
    } while (0)

/* ---- Memory: GLib's allocators abort when out of memory ---- */
gpointer g_malloc(gsize n);
gpointer g_malloc0(gsize n);
gpointer g_realloc(gpointer p, gsize n);
#define g_free free
#define g_new(type, n) ((type *)g_malloc(sizeof(type) * (gsize)(n)))
#define g_new0(type, n) ((type *)g_malloc0(sizeof(type) * (gsize)(n)))
gchar *g_strdup(const gchar *s);

/* ---- Strings ---- */
#define g_vsnprintf vsnprintf
#define g_snprintf snprintf
#define g_strlcpy strlcpy
#define g_ascii_strcasecmp strcasecmp
#define g_strerror strerror
#define g_getenv getenv
gboolean g_str_has_prefix(const gchar *s, const gchar *prefix);
gchar *g_strstr_len(const gchar *haystack, gssize len, const gchar *needle);
guint g_strv_length(gchar **v);
void g_strfreev(gchar **v);

typedef struct {
    gchar *str;
    gsize len, allocated_len;
} GString;
GString *g_string_new(const gchar *init);
void g_string_append_printf(GString *s, const gchar *fmt, ...) G_GNUC_PRINTF(2, 3);
gchar *g_string_free(GString *s, gboolean free_segment);

typedef struct {
    const gchar *key;
    guint value;
} GDebugKey;
guint g_parse_debug_string(const gchar *string, const GDebugKey *keys, guint nkeys);

/* ---- Random numbers (libslirp's router advertisement timing and source ports) ---- */
typedef struct GRand GRand;
GRand *g_rand_new(void);
gint32 g_rand_int_range(GRand *r, gint32 begin, gint32 end);
void g_rand_free(GRand *r);

/* ---- Processes: not here (a guestfwd "exec" forward fails) ---- */
typedef struct {
    gint domain, code;
    gchar *message;
} GError;
void g_error_free(GError *e);
typedef enum { G_SPAWN_DEFAULT = 0, G_SPAWN_SEARCH_PATH = 1 << 2 } GSpawnFlags;
typedef void (*GSpawnChildSetupFunc)(gpointer user_data);
gboolean g_shell_parse_argv(const gchar *cmdline, gint *argcp, gchar ***argvp, GError **error);
gboolean g_spawn_async_with_fds(const gchar *working_directory, gchar **argv, gchar **envp, GSpawnFlags flags,
                                GSpawnChildSetupFunc child_setup, gpointer user_data, GPid *child_pid, gint stdin_fd,
                                gint stdout_fd, gint stderr_fd, GError **error);

typedef struct {
    gint fd;
    gushort events, revents;
} GPollFD;

#endif
