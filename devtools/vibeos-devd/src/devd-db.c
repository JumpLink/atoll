#include "devd-db.h"

#include <glib/gstdio.h>
#include <errno.h>
#include <signal.h>
#include <sqlite3.h>
#include <string.h>

static sqlite3 *db;

void
devd_job_row_free (DevdJobRow *row)
{
  if (!row)
    return;
  g_free (row->project);
  g_free (row->kind);
  g_free (row->state);
  g_free (row);
}

static const char SCHEMA[] =
  "CREATE TABLE IF NOT EXISTS jobs ("
  "  id INTEGER PRIMARY KEY AUTOINCREMENT, project TEXT NOT NULL, kind TEXT NOT NULL, state TEXT NOT NULL,"
  "  exit_status INTEGER NOT NULL DEFAULT -1, started INTEGER NOT NULL DEFAULT 0, finished INTEGER NOT NULL DEFAULT 0,"
  "  pid INTEGER NOT NULL DEFAULT 0, pid_start INTEGER NOT NULL DEFAULT 0);"
  "CREATE INDEX IF NOT EXISTS jobs_project ON jobs (project, id);"
  "CREATE TABLE IF NOT EXISTS audit ("
  "  id INTEGER PRIMARY KEY, ts INTEGER NOT NULL, event TEXT NOT NULL, project TEXT, detail TEXT);"
  "CREATE TABLE IF NOT EXISTS sessions ("
  "  job INTEGER PRIMARY KEY, profile TEXT NOT NULL, name TEXT NOT NULL, provider TEXT NOT NULL,"
  "  stopped_by TEXT NOT NULL DEFAULT '', message TEXT NOT NULL DEFAULT '', kind TEXT NOT NULL DEFAULT 'agent');";

gboolean
devd_db_open (const char *path, GError **error)
{
  g_autofree char *dir = g_path_get_dirname (path);
  char *message = NULL;

  if (g_mkdir_with_parents (dir, 0700) != 0) {
    g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (errno), "cannot make %s: %s", dir, g_strerror (errno));
    return FALSE;
  }
  if (sqlite3_open (path, &db) != SQLITE_OK) {
    g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_FAILED, "cannot open %s: %s", path, sqlite3_errmsg (db));
    devd_db_close ();
    return FALSE;
  }
  sqlite3_busy_timeout (db, 2000);
  if (sqlite3_exec (db, SCHEMA, NULL, NULL, &message) != SQLITE_OK) {
    g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_FAILED, "cannot set up %s: %s", path, message);
    sqlite3_free (message);
    devd_db_close ();
    return FALSE;
  }
  /* version 2: a session's kind (an agent's, an install, a sign-in); a database of version 1 has it added */
  {
    sqlite3_stmt *st = NULL;
    int version = 0;

    if (sqlite3_prepare_v2 (db, "PRAGMA user_version", -1, &st, NULL) == SQLITE_OK && sqlite3_step (st) == SQLITE_ROW)
      version = sqlite3_column_int (st, 0);
    sqlite3_finalize (st);
    if (version == 1 &&
        sqlite3_exec (db, "ALTER TABLE sessions ADD COLUMN kind TEXT NOT NULL DEFAULT 'agent'", NULL, NULL,
                      &message) != SQLITE_OK) {
      g_set_error (error, G_FILE_ERROR, G_FILE_ERROR_FAILED, "cannot set up %s: %s", path, message);
      sqlite3_free (message);
      devd_db_close ();
      return FALSE;
    }
    sqlite3_exec (db, "PRAGMA user_version = 2", NULL, NULL, NULL);
  }
  g_chmod (path, 0600);
  return TRUE;
}

void
devd_db_close (void)
{
  if (db)
    sqlite3_close (db);
  db = NULL;
}

static sqlite3_stmt *
prepare (const char *sql)
{
  sqlite3_stmt *st = NULL;

  if (!db || sqlite3_prepare_v2 (db, sql, -1, &st, NULL) != SQLITE_OK) {
    g_warning ("vibeos-devd: database: %s", db ? sqlite3_errmsg (db) : "not open");
    return NULL;
  }
  return st;
}

static void
run (sqlite3_stmt *st)
{
  if (!st)
    return;
  if (sqlite3_step (st) != SQLITE_DONE)
    g_warning ("vibeos-devd: database: %s", sqlite3_errmsg (db));
  sqlite3_finalize (st);
}

guint64
devd_process_start (int pid)
{
  g_autofree char *path = g_strdup_printf ("/proc/%d/stat", pid);
  g_autofree char *text = NULL;
  char *p;
  g_auto (GStrv) fields = NULL;

  if (pid <= 1 || !g_file_get_contents (path, &text, NULL, NULL))
    return 0;
  /* the name is in parentheses and may hold anything: the fields count from the last ")" (field 3, the state, is
     first); the start time is field 22 */
  p = strrchr (text, ')');
  if (!p)
    return 0;
  fields = g_strsplit (p + 2, " ", -1);
  if (g_strv_length (fields) < 20)
    return 0;
  return g_ascii_strtoull (fields[19], NULL, 10);
}

void
devd_db_job_set_pid (guint id, int pid, guint64 start)
{
  sqlite3_stmt *st = prepare ("UPDATE jobs SET pid = ?, pid_start = ? WHERE id = ?");

  if (!st)
    return;
  sqlite3_bind_int (st, 1, pid);
  sqlite3_bind_int64 (st, 2, (sqlite3_int64) start);
  sqlite3_bind_int64 (st, 3, id);
  run (st);
}

/* kills the process group `pid` leads if it is still the process that was started (and waits a moment for it to go) */
static void
kill_orphan (int pid, guint64 start)
{
  if (pid <= 1 || !start || devd_process_start (pid) != start)
    return;
  kill (-pid, SIGKILL);
  for (int i = 0; i < 40 && devd_process_start (pid) == start; i++)
    g_usleep (50 * 1000);
}

guint
devd_db_recover (void)
{
  GArray *orphans = g_array_new (FALSE, FALSE, sizeof (gint64) * 2);
  sqlite3_stmt *st = prepare ("SELECT pid, pid_start FROM jobs WHERE state IN ('queued', 'running') AND pid > 1");
  guint n;

  while (st && sqlite3_step (st) == SQLITE_ROW) {
    gint64 pair[2] = { sqlite3_column_int64 (st, 0), sqlite3_column_int64 (st, 1) };

    g_array_append_val (orphans, pair);
  }
  if (st)
    sqlite3_finalize (st);
  for (guint i = 0; i < orphans->len; i++) {
    gint64 *pair = &g_array_index (orphans, gint64, i * 2);

    kill_orphan ((int) pair[0], (guint64) pair[1]);
  }
  g_array_unref (orphans);

  st = prepare ("UPDATE sessions SET message = 'vibeos-devd stopped, and the session with it' WHERE job IN "
                "(SELECT id FROM jobs WHERE state IN ('queued', 'running'))");
  run (st);
  st = prepare ("UPDATE jobs SET state = 'failed', finished = ? WHERE state IN ('queued', 'running')");
  if (!st)
    return 0;
  sqlite3_bind_int64 (st, 1, g_get_real_time () / G_USEC_PER_SEC);
  run (st);
  n = (guint) sqlite3_changes (db);
  if (n)
    devd_db_audit ("recover", NULL, "jobs interrupted by the daemon stopping");
  return n;
}

guint
devd_db_job_add (const char *project, const char *kind)
{
  sqlite3_stmt *st = prepare ("INSERT INTO jobs (project, kind, state) VALUES (?, ?, 'queued')");

  if (!st)
    return 0;
  sqlite3_bind_text (st, 1, project, -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 2, kind, -1, SQLITE_STATIC);
  run (st);
  return (guint) sqlite3_last_insert_rowid (db);
}

void
devd_db_job_update (guint id, const char *state, int exit_status, gint64 started, gint64 finished)
{
  sqlite3_stmt *st = prepare ("UPDATE jobs SET state = ?, exit_status = ?, started = ?, finished = ? WHERE id = ?");

  if (!st)
    return;
  sqlite3_bind_text (st, 1, state, -1, SQLITE_STATIC);
  sqlite3_bind_int (st, 2, exit_status);
  sqlite3_bind_int64 (st, 3, started);
  sqlite3_bind_int64 (st, 4, finished);
  sqlite3_bind_int64 (st, 5, id);
  run (st);
}

static DevdJobRow *
row_of (sqlite3_stmt *st)
{
  DevdJobRow *row = g_new0 (DevdJobRow, 1);

  row->id = (guint) sqlite3_column_int64 (st, 0);
  row->project = g_strdup ((const char *) sqlite3_column_text (st, 1));
  row->kind = g_strdup ((const char *) sqlite3_column_text (st, 2));
  row->state = g_strdup ((const char *) sqlite3_column_text (st, 3));
  row->exit_status = sqlite3_column_int (st, 4);
  row->started = sqlite3_column_int64 (st, 5);
  row->finished = sqlite3_column_int64 (st, 6);
  return row;
}

#define JOB_COLUMNS "id, project, kind, state, exit_status, started, finished"

DevdJobRow *
devd_db_job_get (guint id)
{
  sqlite3_stmt *st = prepare ("SELECT " JOB_COLUMNS " FROM jobs WHERE id = ?");
  DevdJobRow *row = NULL;

  if (!st)
    return NULL;
  sqlite3_bind_int64 (st, 1, id);
  if (sqlite3_step (st) == SQLITE_ROW)
    row = row_of (st);
  sqlite3_finalize (st);
  return row;
}

GPtrArray *
devd_db_jobs_of (const char *project, guint limit)
{
  GPtrArray *rows = g_ptr_array_new_with_free_func ((GDestroyNotify) devd_job_row_free);
  sqlite3_stmt *st = prepare ("SELECT " JOB_COLUMNS " FROM jobs WHERE project = ? ORDER BY id DESC LIMIT ?");

  if (!st)
    return rows;
  sqlite3_bind_text (st, 1, project, -1, SQLITE_STATIC);
  sqlite3_bind_int (st, 2, (int) limit);
  while (sqlite3_step (st) == SQLITE_ROW)
    g_ptr_array_add (rows, row_of (st));
  sqlite3_finalize (st);
  return rows;
}

void
devd_db_audit (const char *event, const char *project, const char *detail)
{
  sqlite3_stmt *st = prepare ("INSERT INTO audit (ts, event, project, detail) VALUES (?, ?, ?, ?)");

  if (!st)
    return;
  sqlite3_bind_int64 (st, 1, g_get_real_time () / G_USEC_PER_SEC);
  sqlite3_bind_text (st, 2, event, -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 3, project, -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 4, detail, -1, SQLITE_STATIC);
  run (st);
}

/* ---- sessions ---- */

void
devd_session_row_free (DevdSessionRow *row)
{
  if (!row)
    return;
  g_free (row->profile);
  g_free (row->name);
  g_free (row->provider);
  g_free (row->stopped_by);
  g_free (row->message);
  g_free (row->kind);
  g_free (row);
}

void
devd_db_session_add (guint job, const char *kind, const char *profile, const char *name, const char *provider)
{
  sqlite3_stmt *st = prepare ("INSERT INTO sessions (job, profile, name, provider, kind) VALUES (?, ?, ?, ?, ?)");

  if (!st)
    return;
  sqlite3_bind_int64 (st, 1, job);
  sqlite3_bind_text (st, 2, profile, -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 3, name, -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 4, provider, -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 5, kind, -1, SQLITE_STATIC);
  run (st);
}

void
devd_db_session_end (guint job, const char *stopped_by, const char *message)
{
  sqlite3_stmt *st = prepare ("UPDATE sessions SET stopped_by = ?, message = ? WHERE job = ?");

  if (!st)
    return;
  sqlite3_bind_text (st, 1, stopped_by ? stopped_by : "", -1, SQLITE_STATIC);
  sqlite3_bind_text (st, 2, message ? message : "", -1, SQLITE_STATIC);
  sqlite3_bind_int64 (st, 3, job);
  run (st);
}

DevdSessionRow *
devd_db_session_get (guint job)
{
  sqlite3_stmt *st = prepare ("SELECT job, profile, name, provider, stopped_by, message, kind FROM sessions WHERE job = ?");
  DevdSessionRow *row = NULL;

  if (!st)
    return NULL;
  sqlite3_bind_int64 (st, 1, job);
  if (sqlite3_step (st) == SQLITE_ROW) {
    row = g_new0 (DevdSessionRow, 1);
    row->job = (guint) sqlite3_column_int64 (st, 0);
    row->profile = g_strdup ((const char *) sqlite3_column_text (st, 1));
    row->name = g_strdup ((const char *) sqlite3_column_text (st, 2));
    row->provider = g_strdup ((const char *) sqlite3_column_text (st, 3));
    row->stopped_by = g_strdup ((const char *) sqlite3_column_text (st, 4));
    row->message = g_strdup ((const char *) sqlite3_column_text (st, 5));
    row->kind = g_strdup ((const char *) sqlite3_column_text (st, 6));
  }
  sqlite3_finalize (st);
  return row;
}

GArray *
devd_db_sessions_of (const char *project, guint limit)
{
  GArray *ids = g_array_new (FALSE, FALSE, sizeof (guint));
  sqlite3_stmt *st = prepare (project ? "SELECT s.job FROM sessions s JOIN jobs j ON j.id = s.job WHERE j.project = ? "
                                        "ORDER BY s.job DESC LIMIT ?"
                                      : "SELECT job FROM sessions ORDER BY job DESC LIMIT ?");

  if (!st)
    return ids;
  if (project) {
    sqlite3_bind_text (st, 1, project, -1, SQLITE_STATIC);
    sqlite3_bind_int (st, 2, (int) limit);
  } else {
    sqlite3_bind_int (st, 1, (int) limit);
  }
  while (sqlite3_step (st) == SQLITE_ROW) {
    guint id = (guint) sqlite3_column_int64 (st, 0);

    g_array_append_val (ids, id);
  }
  sqlite3_finalize (st);
  return ids;
}
