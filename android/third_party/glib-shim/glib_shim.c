/* The functions behind glib.h's shim (see there). */
#include "glib.h"

#include <stdlib.h>

void g_shim_log(const char *level, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s-%s **: ", G_LOG_DOMAIN, level);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static gpointer checked(gpointer p, gsize n) {
    if (!p && n) {
        fprintf(stderr, "%s-ERROR **: failed to allocate %zu bytes\n", G_LOG_DOMAIN, n);
        abort();
    }
    return p;
}

gpointer g_malloc(gsize n) {
    return n ? checked(malloc(n), n) : NULL;
}

gpointer g_malloc0(gsize n) {
    return n ? checked(calloc(1, n), n) : NULL;
}

gpointer g_realloc(gpointer p, gsize n) {
    if (!n) {
        free(p);
        return NULL;
    }
    return checked(realloc(p, n), n);
}

gchar *g_strdup(const gchar *s) {
    return s ? checked(strdup(s), strlen(s) + 1) : NULL;
}

gboolean g_str_has_prefix(const gchar *s, const gchar *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* The first `needle` in the first `len` bytes of `haystack` (all of it if len < 0), stopping at a NUL. */
gchar *g_strstr_len(const gchar *haystack, gssize len, const gchar *needle) {
    if (len < 0) return strstr(haystack, needle);
    size_t n = strlen(needle), end = 0;
    while (end < (size_t)len && haystack[end]) end++;
    if (n == 0) return (gchar *)haystack;
    for (size_t i = 0; i + n <= end; i++)
        if (memcmp(haystack + i, needle, n) == 0) return (gchar *)haystack + i;
    return NULL;
}

guint g_strv_length(gchar **v) {
    guint n = 0;
    while (v && v[n]) n++;
    return n;
}

void g_strfreev(gchar **v) {
    for (guint i = 0; v && v[i]; i++) free(v[i]);
    free(v);
}

GString *g_string_new(const gchar *init) {
    GString *s = g_new0(GString, 1);
    s->len = init ? strlen(init) : 0;
    s->allocated_len = s->len + 64;
    s->str = g_malloc(s->allocated_len);
    if (init) memcpy(s->str, init, s->len);
    s->str[s->len] = 0;
    return s;
}

void g_string_append_printf(GString *s, const gchar *fmt, ...) {
    va_list ap, again;
    va_start(ap, fmt);
    va_copy(again, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        if (s->len + (gsize)n + 1 > s->allocated_len) {
            s->allocated_len = (s->len + (gsize)n + 1) * 2;
            s->str = g_realloc(s->str, s->allocated_len);
        }
        vsnprintf(s->str + s->len, (size_t)n + 1, fmt, again);
        s->len += (gsize)n;
    }
    va_end(again);
}

gchar *g_string_free(GString *s, gboolean free_segment) {
    gchar *str = s->str;
    free(s);
    if (free_segment) {
        free(str);
        return NULL;
    }
    return str;
}

/* "key1,key2" (or ':', ';', ' ' between them, any case) to the keys' values OR'ed; "all" for every key. */
guint g_parse_debug_string(const gchar *string, const GDebugKey *keys, guint nkeys) {
    if (!string) return 0;
    guint out = 0;
    if (!strcasecmp(string, "all")) {
        for (guint i = 0; i < nkeys; i++) out |= keys[i].value;
        return out;
    }
    const char *p = string;
    while (*p) {
        size_t n = strcspn(p, ":;, \t");
        for (guint i = 0; i < nkeys; i++)
            if (strlen(keys[i].key) == n && !strncasecmp(keys[i].key, p, n)) out |= keys[i].value;
        p += n;
        if (*p) p++;
    }
    return out;
}

struct GRand {
    int unused;
};

GRand *g_rand_new(void) {
    return g_new0(GRand, 1);
}

/* A number in [begin, end), from the system's generator (bionic's arc4random). */
gint32 g_rand_int_range(GRand *r, gint32 begin, gint32 end) {
    (void)r;
    if (end <= begin) return begin;
    return begin + (gint32)arc4random_uniform((uint32_t)(end - begin));
}

void g_rand_free(GRand *r) {
    free(r);
}

void g_error_free(GError *e) {
    if (!e) return;
    free(e->message);
    free(e);
}

static void set_unsupported(GError **error) {
    if (!error) return;
    *error = g_new0(GError, 1);
    (*error)->code = ENOSYS;
    (*error)->message = g_strdup("starting a process is not supported in this build");
}

gboolean g_shell_parse_argv(const gchar *cmdline, gint *argcp, gchar ***argvp, GError **error) {
    (void)cmdline;
    if (argcp) *argcp = 0;
    if (argvp) *argvp = NULL;
    set_unsupported(error);
    return FALSE;
}

gboolean g_spawn_async_with_fds(const gchar *working_directory, gchar **argv, gchar **envp, GSpawnFlags flags,
                                GSpawnChildSetupFunc child_setup, gpointer user_data, GPid *child_pid, gint stdin_fd,
                                gint stdout_fd, gint stderr_fd, GError **error) {
    (void)working_directory, (void)argv, (void)envp, (void)flags, (void)child_setup, (void)user_data;
    (void)stdin_fd, (void)stdout_fd, (void)stderr_fd;
    if (child_pid) *child_pid = -1;
    set_unsupported(error);
    return FALSE;
}
