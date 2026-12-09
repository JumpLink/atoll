#include "devd-docs.h"

#include "devd-paths.h"
#include "vd-manifest.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FILE   (256 * 1024)
#define MAX_FILES  2000
#define MAX_DEPTH  8
#define MAX_LINE   240

void
devd_doc_hit_free (DevdDocHit *hit)
{
  if (!hit)
    return;
  g_free (hit->path);
  g_free (hit->text);
  g_free (hit);
}

/* a file's text, when it is a plain file (not a link) of at most MAX_FILE bytes, UTF-8, with no NUL */
static char *
read_text (const char *path)
{
  int fd = open (path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
  struct stat st;
  char *text;
  ssize_t n;

  if (fd < 0)
    return NULL;
  if (fstat (fd, &st) != 0 || !S_ISREG (st.st_mode) || st.st_size > MAX_FILE) {
    close (fd);
    return NULL;
  }
  text = g_malloc (st.st_size + 1);
  n = read (fd, text, st.st_size);
  close (fd);
  if (n != st.st_size || memchr (text, 0, n) || !g_utf8_validate (text, n, NULL)) {
    g_free (text);
    return NULL;
  }
  text[n] = '\0';
  return text;
}

/* the text files under `dir`, as `prefix`/<relative path> */
static void
collect (GPtrArray *out, const char *dir, const char *prefix, int depth)
{
  g_autoptr (GDir) d = depth < MAX_DEPTH ? g_dir_open (dir, 0, NULL) : NULL;
  const char *name;

  while (d && (name = g_dir_read_name (d)) && out->len < MAX_FILES) {
    g_autofree char *path = g_build_filename (dir, name, NULL);
    g_autofree char *rel = g_strconcat (prefix, "/", name, NULL);
    GStatBuf st;

    if (g_lstat (path, &st) != 0 || !vd_path_is_safe (rel))
      continue;
    if (S_ISDIR (st.st_mode)) {
      collect (out, path, rel, depth + 1);
    } else if (S_ISREG (st.st_mode) && st.st_size <= MAX_FILE) {
      g_autofree char *text = read_text (path);

      if (text)
        g_ptr_array_add (out, g_steal_pointer (&rel));
    }
  }
}

static int
compare_strings (gconstpointer a, gconstpointer b)
{
  return strcmp (*(char *const *) a, *(char *const *) b);
}

char **
devd_docs_list (void)
{
  g_autofree char *docs = devd_docs_dir ();
  g_autofree char *templates = devd_templates_dir ();
  GPtrArray *out = g_ptr_array_new_with_free_func (g_free);

  collect (out, docs, "docs", 0);
  collect (out, templates, "templates", 0);
  g_ptr_array_sort (out, compare_strings);
  g_ptr_array_add (out, NULL);
  return (char **) g_ptr_array_free (out, FALSE);
}

/* where a document's path is: NULL when it is not one */
static char *
host_path (const char *path)
{
  g_autofree char *base = NULL;

  if (!path || strlen (path) > 512 || !vd_path_is_safe (path))
    return NULL;
  if (g_str_has_prefix (path, "docs/"))
    base = devd_docs_dir ();
  else if (g_str_has_prefix (path, "templates/"))
    base = devd_templates_dir ();
  else
    return NULL;
  return g_build_filename (base, strchr (path, '/') + 1, NULL);
}

char *
devd_docs_read (const char *path, GError **error)
{
  g_autofree char *file = host_path (path);
  g_auto (GStrv) all = NULL;
  char *text;

  if (!file) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                 "\"%s\" is not a document: docs/<file> or templates/<template>/<file>", path ? path : "");
    return NULL;
  }
  /* only what the list has: no directory part that is a link, nothing deeper than it looks */
  all = devd_docs_list ();
  if (!g_strv_contains ((const char *const *) all, path) || !(text = read_text (file))) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_FILE_NOT_FOUND, "there is no document %s", path);
    return NULL;
  }
  return text;
}

/* `line` shortened to MAX_LINE bytes on a character's boundary, its spaces at both ends taken off */
static char *
shorten (const char *line)
{
  g_autofree char *copy = g_strstrip (g_strdup (line));
  const char *end;

  if (strlen (copy) <= MAX_LINE)
    return g_steal_pointer (&copy);
  end = g_utf8_find_prev_char (copy, copy + MAX_LINE + 1);
  return g_strndup (copy, end ? end - copy : MAX_LINE);
}

GPtrArray *
devd_docs_search (const char *query, guint max, GError **error)
{
  g_autofree char *folded = NULL;
  g_auto (GStrv) words = NULL;
  g_auto (GStrv) all = NULL;
  GPtrArray *hits;
  guint n_words = 0;

  if (!query || !*query || strlen (query) > DEVD_DOCS_MAX_QUERY || !g_utf8_validate (query, -1, NULL)) {
    g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "a query is 1 to %d bytes of text",
                 DEVD_DOCS_MAX_QUERY);
    return NULL;
  }
  folded = g_utf8_casefold (query, -1);
  words = g_strsplit_set (folded, " \t\n\r", -1);
  for (int i = 0; words[i]; i++)
    if (*words[i])
      words[n_words++] = words[i];
    else
      g_free (words[i]);
  words[n_words] = NULL;
  if (!n_words) {
    g_set_error_literal (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS, "the query has no words");
    return NULL;
  }
  if (max == 0 || max > DEVD_DOCS_MAX_HITS)
    max = DEVD_DOCS_MAX_HITS;

  hits = g_ptr_array_new_with_free_func ((GDestroyNotify) devd_doc_hit_free);
  all = devd_docs_list ();
  for (int f = 0; all[f] && hits->len < max; f++) {
    g_autofree char *file = host_path (all[f]);
    g_autofree char *text = file ? read_text (file) : NULL;
    g_auto (GStrv) lines = text ? g_strsplit (text, "\n", -1) : NULL;

    for (int l = 0; lines && lines[l] && hits->len < max; l++) {
      g_autofree char *line = g_utf8_casefold (lines[l], -1);
      gboolean all_words = TRUE;

      for (guint w = 0; w < n_words && all_words; w++)
        all_words = strstr (line, words[w]) != NULL;
      if (all_words) {
        DevdDocHit *hit = g_new0 (DevdDocHit, 1);

        hit->path = g_strdup (all[f]);
        hit->line = (guint) l + 1;
        hit->text = shorten (lines[l]);
        g_ptr_array_add (hits, hit);
      }
    }
  }
  return hits;
}
