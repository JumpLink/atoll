/* The developer's sandbox (vs-dev.h) */
#define _GNU_SOURCE
#include "vs-dev.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#define DEFAULT_MAX_FILE (G_GINT64_CONSTANT (4) << 30)

static void
add (GPtrArray *a, const char *s)
{
  g_ptr_array_add (a, g_strdup (s));
}

static void
add3 (GPtrArray *a, const char *x, const char *y, const char *z)
{
  add (a, x);
  add (a, y);
  add (a, z);
}

/* ---- paths ---- */

gboolean
vs_dev_path_ok (const char *path)
{
  g_auto (GStrv) parts = NULL;
  static const char *const own[] = { "/proc", "/dev", "/sys", "/run", NULL };

  if (!path || path[0] != '/' || !path[1] || strlen (path) > 4000)
    return FALSE;
  for (const char *c = path; *c; c++)
    if ((guchar) *c < 0x20 || *c == 0x7f)
      return FALSE;
  if (g_str_has_suffix (path, "/"))
    return FALSE;
  parts = g_strsplit (path + 1, "/", -1);
  for (int i = 0; parts[i]; i++)
    if (!*parts[i] || !strcmp (parts[i], ".") || !strcmp (parts[i], ".."))
      return FALSE;
  for (int i = 0; own[i]; i++)
    if (!strcmp (path, own[i]) || (g_str_has_prefix (path, own[i]) && path[strlen (own[i])] == '/'))
      return FALSE;
  return TRUE;
}

GPtrArray *
vs_dev_host_root (void)
{
  GPtrArray *root = g_ptr_array_new_with_free_func (g_free);
  static const char *const top[] = { "/bin", "/sbin", "/lib", "/lib64", "/lib32", "/libx32", NULL };

  for (guint i = 0; top[i]; i++) {
    if (g_file_test (top[i], G_FILE_TEST_IS_SYMLINK)) {
      g_ptr_array_add (root, g_strdup (top[i]));
      g_ptr_array_add (root, g_file_read_link (top[i], NULL));
    } else if (g_file_test (top[i], G_FILE_TEST_IS_DIR)) {
      g_ptr_array_add (root, g_strdup (top[i]));
      g_ptr_array_add (root, g_strdup (""));
    }
  }
  g_ptr_array_add (root, NULL);
  return root;
}

/* ---- the environment ---- */

static const char *const pass_names[] = {
  "LANG", "LANGUAGE", "TZ", "TERM", "COLORTERM", "PKG_CONFIG_PATH", "LD_LIBRARY_PATH", "CC", "CXX", "CFLAGS",
  "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "NINJA_STATUS", NULL,
};

static void
env_set (GPtrArray *env, const char *name, const char *value)
{
  g_ptr_array_add (env, g_strconcat (name, "=", value, NULL));
}

GPtrArray *
vs_dev_env (const VsDevSandbox *sb)
{
  GPtrArray *env = g_ptr_array_new_with_free_func (g_free);
  g_autofree char *user = g_path_get_basename (sb->home);

  for (guint i = 0; sb->env && sb->env[i]; i++) {
    const char *eq = strchr (sb->env[i], '=');
    g_autofree char *name = eq ? g_strndup (sb->env[i], eq - sb->env[i]) : NULL;

    if (name && (g_strv_contains (pass_names, name) || g_str_has_prefix (name, "LC_")))
      add (env, sb->env[i]);
  }
  env_set (env, "HOME", sb->home);
  env_set (env, "USER", user);
  env_set (env, "LOGNAME", user);
  env_set (env, "SHELL", "/bin/sh");
  env_set (env, "PATH", "/usr/local/bin:/usr/bin:/bin");
  env_set (env, "TMPDIR", "/tmp");
  return env;
}

/* ---- bubblewrap ---- */

typedef struct {
  const char *path;
  int         fd;
  gboolean    writable;
} Bind;

static guint
depth_of (const char *path)
{
  guint n = 0;

  for (; *path; path++)
    if (*path == '/')
      n++;
  return n;
}

static int
by_depth (gconstpointer pa, gconstpointer pb)
{
  const Bind *a = pa, *b = pb;
  guint da = depth_of (a->path), db = depth_of (b->path);

  if (da != db)
    return da < db ? -1 : 1;
  /* the same depth: writable first, so that the same path both ways ends read-only */
  return (int) b->writable - (int) a->writable;
}

GPtrArray *
vs_dev_bwrap_args (const VsDevSandbox *sb)
{
  GPtrArray *a = g_ptr_array_new_with_free_func (g_free);

  add (a, "bwrap");
  /* its own namespaces: user (no new ones inside), processes, System V IPC, hostname, cgroups, and the network's */
  add (a, "--unshare-user");
  if (sb->disable_userns)
    add (a, "--disable-userns");
  add (a, "--unshare-pid");
  add (a, "--unshare-ipc");
  add (a, "--unshare-uts");
  add (a, "--unshare-cgroup-try");
  if (!sb->network)
    add (a, "--unshare-net");
  add (a, "--die-with-parent");
  if (sb->new_session)
    add (a, "--new-session");

  /* the system, read-only */
  add3 (a, "--ro-bind", "/usr", "/usr");
  for (guint i = 0; sb->root && sb->root[i] && sb->root[i + 1]; i += 2) {
    if (*sb->root[i + 1])
      add3 (a, "--symlink", sb->root[i + 1], sb->root[i]);
    else
      add3 (a, "--ro-bind", sb->root[i], sb->root[i]);
  }
  add3 (a, "--ro-bind", "/etc", "/etc");
  /* not the device's identity: an empty file (a device node would not do: a bind mount is nodev in here) */
  if (sb->machine_id_fd >= 0) {
    g_autofree char *fd = g_strdup_printf ("%d", sb->machine_id_fd);

    add3 (a, "--ro-bind-data", fd, "/etc/machine-id");
  }
  if (sb->has_opt)
    add3 (a, "--ro-bind", "/opt", "/opt");

  add (a, "--proc");
  add (a, "/proc");
  add (a, "--dev");
  add (a, "/dev");
  add (a, "--tmpfs");
  add (a, "/tmp");
  add (a, "--dir");
  add (a, "/var");
  add (a, "--tmpfs");
  add (a, "/var/tmp");
  if (sb->network && sb->resolv_conf)
    add3 (a, "--ro-bind", sb->resolv_conf, sb->resolv_conf);

  /* the home: empty, or the directory it was given; the directories asked for go in after it, so that those under
   * the home (a project in ~/.local/share) are there, and the rest of it is not */
  if (sb->home_fd >= 0) {
    add (a, "--bind-fd");
    g_ptr_array_add (a, g_strdup_printf ("%d", sb->home_fd));
    add (a, sb->home);
  } else {
    add (a, "--tmpfs");
    add (a, sb->home);
  }
  {
    /* a directory inside another is mounted after it, whichever way each is bound, or the outer would cover it; the
     * same one both ways is read-only */
    g_autoptr (GArray) binds = g_array_new (FALSE, FALSE, sizeof (Bind));

    for (guint i = 0; sb->rw && sb->rw[i]; i++) {
      Bind bind = { sb->rw[i], sb->rw_fds[i], TRUE };

      g_array_append_val (binds, bind);
    }
    for (guint i = 0; sb->ro && sb->ro[i]; i++) {
      Bind bind = { sb->ro[i], sb->ro_fds[i], FALSE };

      g_array_append_val (binds, bind);
    }
    g_array_sort (binds, by_depth);
    for (guint i = 0; i < binds->len; i++) {
      Bind *bind = &g_array_index (binds, Bind, i);

      add (a, bind->writable ? "--bind-fd" : "--ro-bind-fd");
      g_ptr_array_add (a, g_strdup_printf ("%d", bind->fd));
      add (a, bind->path);
    }
  }

  add (a, "--clearenv");
  {
    g_autoptr (GPtrArray) env = vs_dev_env (sb);

    for (guint i = 0; i < env->len; i++) {
      const char *e = env->pdata[i];
      const char *eq = strchr (e, '=');

      add (a, "--setenv");
      g_ptr_array_add (a, g_strndup (e, eq - e));
      add (a, eq + 1);
    }
  }
  add (a, "--chdir");
  add (a, sb->chdir ? sb->chdir : sb->home);
  add (a, "--");
  for (guint i = 0; sb->command && sb->command[i]; i++)
    add (a, sb->command[i]);
  return a;
}

/* ---- running ---- */

static gboolean
bwrap_has (const char *option)
{
  g_autofree char *help = NULL;

  if (!g_spawn_command_line_sync ("bwrap --help", &help, NULL, NULL, NULL))
    return FALSE;
  return strstr (help, option) != NULL;
}

/* a descriptor of `path` for bubblewrap to bind (inherited across the exec), opened without following a link at its
 * end: a directory, or (`file_ok`) a regular file; -1 and a message otherwise */
static int
open_bind (const char *path, gboolean file_ok)
{
  struct stat st;
  int fd = open (path, O_PATH | O_NOFOLLOW);

  if (fd < 0) {
    g_printerr ("vibeos-sandbox: dev: %s: %s\n", path, g_strerror (errno));
    return -1;
  }
  if (fstat (fd, &st) == 0 && (S_ISDIR (st.st_mode) || (file_ok && S_ISREG (st.st_mode))))
    return fd;
  if (S_ISLNK (st.st_mode))
    g_printerr ("vibeos-sandbox: dev: %s is a link, not a directory\n", path);
  else
    g_printerr ("vibeos-sandbox: dev: %s is not a directory\n", path);
  close (fd);
  return -1;
}

static int *
open_binds (const char *const *paths, gboolean file_ok)
{
  guint n = paths ? g_strv_length ((char **) paths) : 0;
  int *fds = g_new (int, n + 1);

  for (guint i = 0; i < n; i++)
    if ((fds[i] = open_bind (paths[i], file_ok)) < 0) {
      for (guint j = 0; j < i; j++)
        close (fds[j]);
      g_free (fds);
      return NULL;
    }
  fds[n] = -1;
  return fds;
}

int
vs_dev_run (const char *const *rw, const char *const *ro, const char *home_dir, const char *chdir_to, gboolean network,
            gint64 max_file_size, char **command)
{
  g_autofree char *resolv_real = realpath ("/etc/resolv.conf", NULL);
  g_autoptr (GPtrArray) root = vs_dev_host_root ();
  g_autoptr (GPtrArray) args = NULL;
  VsDevSandbox sb = { 0 };
  struct rlimit lim;
  const char *const *lists[] = { rw, ro, NULL };
  g_autofree int *rw_fds = NULL;
  g_autofree int *ro_fds = NULL;
  int machine_id, home_fd = -1;

  if (!command || !command[0]) {
    g_printerr ("vibeos-sandbox: dev: no command\n");
    return 125;
  }
  for (int l = 0; lists[l]; l++)
    for (guint i = 0; lists[l][i]; i++) {
      if (!vs_dev_path_ok (lists[l][i])) {
        g_printerr ("vibeos-sandbox: dev: %s cannot be bound in\n", lists[l][i]);
        return 125;
      }
    }
  if (home_dir && !vs_dev_path_ok (home_dir)) {
    g_printerr ("vibeos-sandbox: dev: %s cannot be the home\n", home_dir);
    return 125;
  }
  if (chdir_to && !vs_dev_path_ok (chdir_to)) {
    g_printerr ("vibeos-sandbox: dev: %s cannot be the working directory\n", chdir_to);
    return 125;
  }
  /* what is bound is what is opened here, whatever the paths are by the time bubblewrap mounts them */
  if (!(rw_fds = open_binds (rw, FALSE)) || !(ro_fds = open_binds (ro, TRUE)))
    return 125;
  if (home_dir && (home_fd = open_bind (home_dir, FALSE)) < 0)
    return 125;

  /* bubblewrap reads it from this descriptor, which it inherits across the exec */
  machine_id = memfd_create ("machine-id", 0);
  if (machine_id < 0) {
    g_printerr ("vibeos-sandbox: dev: %s\n", g_strerror (errno));
    return 125;
  }
  sb.machine_id_fd = machine_id;
  sb.home = g_get_home_dir ();
  sb.home_fd = home_fd;
  sb.rw = rw;
  sb.rw_fds = rw_fds;
  sb.ro = ro;
  sb.ro_fds = ro_fds;
  sb.chdir = chdir_to;
  sb.network = network;
  sb.resolv_conf = resolv_real && !g_str_has_prefix (resolv_real, "/etc/") && !g_str_has_prefix (resolv_real, "/usr/")
                     ? resolv_real : NULL;
  sb.has_opt = g_file_test ("/opt", G_FILE_TEST_IS_DIR);
  sb.disable_userns = bwrap_has ("--disable-userns");
  /* a caller that made its own session (vibeos-devd does, so that it can stop the whole group) leaves bubblewrap
   * nothing to make: setsid fails for a session leader */
  sb.new_session = getsid (0) != getpid ();
  sb.root = (const char *const *) root->pdata;
  {
    g_auto (GStrv) env = g_get_environ ();

    sb.env = (const char *const *) env;
    sb.command = (const char *const *) command;
    args = vs_dev_bwrap_args (&sb);
  }
  g_ptr_array_add (args, NULL);

  /* limits that bubblewrap and everything in it inherit: no core files (they hold the memory of what crashed), and
   * files of a size no build needs more of */
  lim.rlim_cur = lim.rlim_max = 0;
  setrlimit (RLIMIT_CORE, &lim);
  lim.rlim_cur = lim.rlim_max = (rlim_t) (max_file_size > 0 ? max_file_size : DEFAULT_MAX_FILE);
  setrlimit (RLIMIT_FSIZE, &lim);

  execvp ("bwrap", (char *const *) args->pdata);
  g_printerr ("vibeos-sandbox: dev: cannot run bubblewrap: %s\n", g_strerror (errno));
  return 125;
}
