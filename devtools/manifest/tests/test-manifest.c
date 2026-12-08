/* vd-manifest: a good manifest, each kind of wrong one, hostile YAML, ids and paths */
#include "vd-manifest.h"

#include <glib/gstdio.h>
#include <string.h>

static const char *const FULL =
  "schema: 1\n"
  "app:\n"
  "  id: top.example.notes\n"
  "  name: Vibe Notes\n"
  "  version: 1.0.0\n"
  "  summary: A simple notes application\n"
  "  description: |\n"
  "    A native notes application.\n"
  "    Two lines.\n"
  "  category: productivity\n"
  "publisher:\n"
  "  name: Example Developer\n"
  "  website: https://example.org\n"
  "  support: mailto:help@example.org\n"
  "build:\n"
  "  system: meson\n"
  "  target: arm64\n"
  "  sdk: \">=1.0\"\n"
  "permissions:\n"
  "  - files\n"
  "  - network\n"
  "market:\n"
  "  icon: assets/icon.png\n"
  "  screenshots:\n"
  "    - assets/screenshot-main.png\n";

static const char *const MINIMAL =
  "schema: 1\napp:\n  id: top.example.notes\n  name: Notes\n  version: 1\n  summary: Notes\n";

static VdManifest *
parse (const char *text)
{
  GError *error = NULL;
  VdManifest *m = vd_manifest_parse (text, strlen (text), &error);

  g_assert_no_error (error);
  g_assert_nonnull (m);
  return m;
}

static gboolean
has_problem (const VdManifest *m, const char *part)
{
  for (guint i = 0; i < m->problems->len; i++)
    if (strstr (m->problems->pdata[i], part))
      return TRUE;
  return FALSE;
}

static void
dump (const VdManifest *m)
{
  for (guint i = 0; i < m->problems->len; i++)
    g_printerr ("problem: %s\n", (char *) m->problems->pdata[i]);
}

static void
test_full (void)
{
  g_autoptr (VdManifest) m = parse (FULL);

  dump (m);
  g_assert_true (vd_manifest_is_valid (m));
  g_assert_cmpint (m->schema, ==, 1);
  g_assert_cmpstr (m->id, ==, "top.example.notes");
  g_assert_cmpstr (m->name, ==, "Vibe Notes");
  g_assert_cmpstr (m->version, ==, "1.0.0");
  g_assert_cmpstr (m->description, ==, "A native notes application.\nTwo lines.\n");
  g_assert_cmpstr (m->category, ==, "productivity");
  g_assert_cmpstr (m->publisher_support, ==, "mailto:help@example.org");
  g_assert_cmpstr (m->build_sdk, ==, ">=1.0");
  g_assert_cmpstr (m->build_target, ==, "arm64");
  g_assert_cmpint (g_strv_length (m->permissions), ==, 2);
  g_assert_cmpstr (m->permissions[1], ==, "network");
  g_assert_cmpstr (m->icon, ==, "assets/icon.png");
  g_assert_cmpint (g_strv_length (m->screenshots), ==, 1);
}

static void
test_minimal (void)
{
  g_autoptr (VdManifest) m = parse (MINIMAL);
  g_autofree char *exe = vd_manifest_executable (m);

  dump (m);
  g_assert_true (vd_manifest_is_valid (m));
  g_assert_cmpstr (m->build_system, ==, "meson");
  g_assert_cmpstr (exe, ==, "src/notes");
  g_assert_cmpint (g_strv_length (m->permissions), ==, 0);
  g_assert_null (m->icon);
}

static void
test_executable (void)
{
  g_autoptr (VdManifest) m = parse ("schema: 1\napp:\n  id: top.example.Notes_App\n  name: N\n  version: 2\n  summary: S\n"
                                    "build:\n  executable: bin/notes\n");
  g_autoptr (VdManifest) d = parse ("schema: 1\napp:\n  id: top.example.Notes_App\n  name: N\n  version: 2\n  summary: S\n");
  g_autofree char *a = vd_manifest_executable (m);
  g_autofree char *b = vd_manifest_executable (d);

  g_assert_cmpstr (a, ==, "bin/notes");
  g_assert_cmpstr (b, ==, "src/notes_app");
}

/* every wrong manifest: its text and what the problem list must mention */
static const struct {
  const char *what;
  const char *text;
  const char *problem;
} WRONG[] = {
  { "empty", "", "manifest: empty" },
  { "a list", "- a\n- b\n", "must be a list of keys" },
  { "no schema", "app:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\n", "schema: missing" },
  { "a newer schema", "schema: 2\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\n", "schema: 2" },
  { "no app", "schema: 1\n", "app: missing" },
  { "app is text", "schema: 1\napp: hello\n", "app: must be a section" },
  { "no id", "schema: 1\napp:\n  name: A\n  version: 1\n  summary: S\n", "app.id: missing" },
  { "an id with one part", "schema: 1\napp:\n  id: notes\n  name: A\n  version: 1\n  summary: S\n", "not an app id" },
  { "an id starting with a digit", "schema: 1\napp:\n  id: top.1example.a\n  name: A\n  version: 1\n  summary: S\n", "not an app id" },
  { "an id with a hyphen", "schema: 1\napp:\n  id: top.my-app.a\n  name: A\n  version: 1\n  summary: S\n", "not an app id" },
  { "an id with a slash", "schema: 1\napp:\n  id: top.example/../a\n  name: A\n  version: 1\n  summary: S\n", "not an app id" },
  { "no name", "schema: 1\napp:\n  id: top.example.a\n  version: 1\n  summary: S\n", "app.name: missing" },
  { "a name with a quote", "schema: 1\napp:\n  id: top.example.a\n  name: 'A \"b\"'\n  version: 1\n  summary: S\n", "app.name: has a character" },
  { "a name with markup", "schema: 1\napp:\n  id: top.example.a\n  name: A<b>\n  version: 1\n  summary: S\n", "app.name: has a character" },
  { "a name too long", "schema: 1\napp:\n  id: top.example.a\n  name: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n  version: 1\n  summary: S\n", "app.name: longer than 64" },
  { "a version of words", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: latest\n  summary: S\n", "app.version" },
  { "a version with a space", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: '1 0'\n  summary: S\n", "app.version" },
  { "no summary", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n", "app.summary: missing" },
  { "a category in capitals", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\n  category: Games\n", "app.category" },
  { "an unknown key", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\n  colour: red\n", "app.colour: unknown key" },
  { "an unknown section", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nextras: 1\n", "extras: unknown key" },
  { "a key twice", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  name: B\n  version: 1\n  summary: S\n", "app.name: given twice" },
  { "a plain website", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\npublisher:\n  website: http://example.org\n", "publisher.website" },
  { "a script as support", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\npublisher:\n  support: 'javascript:alert(1)'\n", "publisher.support" },
  { "cmake", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nbuild:\n  system: cmake\n", "only meson" },
  { "x86", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nbuild:\n  target: x86_64\n", "only arm64" },
  { "an sdk of words", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nbuild:\n  sdk: new\n", "build.sdk" },
  { "an executable out of the build directory", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nbuild:\n  executable: ../../bin/sh\n", "build.executable" },
  { "an absolute executable", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nbuild:\n  executable: /bin/sh\n", "build.executable" },
  { "an unknown permission", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\npermissions:\n  - root\n", "\"root\" is not a permission" },
  { "a permission twice", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\npermissions:\n  - files\n  - files\n", "listed twice" },
  { "permissions as text", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\npermissions: files\n", "permissions: must be a list" },
  { "an icon out of the project", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nmarket:\n  icon: ../../.ssh/id_rsa\n", "market.icon" },
  { "a screenshot out of the project", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nmarket:\n  screenshots:\n    - /etc/passwd\n", "market.screenshots" },
  { "too many screenshots", "schema: 1\napp:\n  id: top.example.a\n  name: A\n  version: 1\n  summary: S\nmarket:\n  screenshots: [a, b, c, d, e, f, g, h, i]\n", "more than 8" },
};

static void
test_wrong (void)
{
  for (guint i = 0; i < G_N_ELEMENTS (WRONG); i++) {
    g_autoptr (VdManifest) m = parse (WRONG[i].text);

    if (!has_problem (m, WRONG[i].problem)) {
      dump (m);
      g_error ("%s: no problem mentioning \"%s\"", WRONG[i].what, WRONG[i].problem);
    }
    g_assert_false (vd_manifest_is_valid (m));
  }
}

static void
test_all_problems_at_once (void)
{
  g_autoptr (VdManifest) m = parse ("schema: 1\napp:\n  id: nope\n  version: x\npermissions: [root]\n");

  g_assert_true (has_problem (m, "app.id"));
  g_assert_true (has_problem (m, "app.name: missing"));
  g_assert_true (has_problem (m, "app.version"));
  g_assert_true (has_problem (m, "app.summary: missing"));
  g_assert_true (has_problem (m, "\"root\""));
}

/* YAML that is not a manifest at all: no manifest comes back, an error does */
static void
test_hostile (void)
{
  GString *deep = g_string_new ("schema: 1\napp: ");
  GString *wide = g_string_new ("schema: 1\nx: [");
  GString *big = g_string_new ("schema: 1\napp:\n  id: top.example.a\n  description: ");
  const char *bad[] = {
    "schema: 1\napp: &a\n  id: x\nagain: *a\n",       /* an alias (and an anchor) */
    "schema: 1\napp: &a\n  id: top.example.a\n",       /* an anchor */
    "schema: 1\n---\nschema: 1\n",                     /* two documents */
    "schema: 1\napp: [unclosed\n",                     /* syntax */
    "schema: 1\napp:\n\tid: tab\n",                    /* a tab */
    "schema: !!binary AAEC\n",                         /* binary (with a NUL) */
  };

  for (guint i = 0; i < G_N_ELEMENTS (bad); i++) {
    GError *error = NULL;
    VdManifest *m = vd_manifest_parse (bad[i], strlen (bad[i]), &error);

    if (m && !error) {
      /* only the binary one may parse, as text; it must then be wrong */
      g_assert_false (vd_manifest_is_valid (m));
      vd_manifest_free (m);
    } else {
      g_assert_null (m);
      g_assert_nonnull (error);
      g_clear_error (&error);
    }
  }

  for (int i = 0; i < 50; i++)
    g_string_append (deep, "{a: ");
  g_string_append (deep, "1");
  for (int i = 0; i < 50; i++)
    g_string_append_c (deep, '}');
  g_string_append_c (deep, '\n');
  {
    GError *error = NULL;
    VdManifest *m = vd_manifest_parse (deep->str, deep->len, &error);

    g_assert_null (m);
    g_assert_error (error, VD_MANIFEST_ERROR, VD_MANIFEST_ERROR_TOO_BIG);
    g_clear_error (&error);
  }

  for (int i = 0; i < 3000; i++)
    g_string_append (wide, "1, ");
  g_string_append (wide, "1]\n");
  {
    GError *error = NULL;
    VdManifest *m = vd_manifest_parse (wide->str, wide->len, &error);

    g_assert_null (m);
    g_assert_error (error, VD_MANIFEST_ERROR, VD_MANIFEST_ERROR_TOO_BIG);
    g_clear_error (&error);
  }

  for (int i = 0; i < VD_MANIFEST_MAX_BYTES / 8 + 10; i++)
    g_string_append (big, "xxxxxxxx");
  {
    GError *error = NULL;
    VdManifest *m = vd_manifest_parse (big->str, big->len, &error);

    g_assert_null (m);
    g_assert_error (error, VD_MANIFEST_ERROR, VD_MANIFEST_ERROR_TOO_BIG);
    g_clear_error (&error);
  }
  g_string_free (deep, TRUE);
  g_string_free (wide, TRUE);
  g_string_free (big, TRUE);
}

static void
test_load (void)
{
  g_autofree char *dir = g_dir_make_tmp ("vd-manifest-XXXXXX", NULL);
  g_autofree char *path = g_build_filename (dir, VD_MANIFEST_FILE, NULL);
  GError *error = NULL;
  VdManifest *m;

  m = vd_manifest_load (path, &error);
  g_assert_null (m);
  g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
  g_clear_error (&error);

  g_assert_true (g_file_set_contents (path, FULL, -1, NULL));
  m = vd_manifest_load (path, &error);
  g_assert_no_error (error);
  g_assert_true (vd_manifest_is_valid (m));
  vd_manifest_free (m);

  g_remove (path);
  g_rmdir (dir);
}

static void
test_ids_and_paths (void)
{
  g_autofree char *p = vd_app_id_to_path ("top.vibeos.notes");

  g_assert_true (vd_app_id_is_valid ("vibeos.Terminal"));
  g_assert_true (vd_app_id_is_valid ("top.example.Notes_2"));
  g_assert_false (vd_app_id_is_valid (NULL));
  g_assert_false (vd_app_id_is_valid (""));
  g_assert_true (vd_app_id_is_valid ("a.b"));
  g_assert_false (vd_app_id_is_valid ("ab"));           /* one part */
  g_assert_false (vd_app_id_is_valid ("a."));
  g_assert_false (vd_app_id_is_valid ("top..notes"));
  g_assert_false (vd_app_id_is_valid (".top.notes"));
  g_assert_false (vd_app_id_is_valid ("top.notes."));
  g_assert_false (vd_app_id_is_valid ("top.n\xc3\xb6tes"));
  g_assert_false (vd_app_id_is_valid ("top.notes\n"));
  g_assert_cmpstr (p, ==, "/top/vibeos/notes");
  g_assert_null (vd_app_id_to_path ("../x"));

  g_assert_true (vd_app_name_is_valid ("Vibe Notes"));
  g_assert_true (vd_app_name_is_valid ("Caf\xc3\xa9 \xe2\x98\x95"));
  g_assert_false (vd_app_name_is_valid (""));
  g_assert_false (vd_app_name_is_valid (NULL));
  g_assert_false (vd_app_name_is_valid ("a\"b"));
  g_assert_false (vd_app_name_is_valid ("a\\b"));
  g_assert_false (vd_app_name_is_valid ("<b>"));
  g_assert_false (vd_app_name_is_valid ("a\nb"));
  g_assert_false (vd_app_name_is_valid ("\xff"));

  g_assert_true (vd_path_is_safe ("assets/icon.png"));
  g_assert_true (vd_path_is_safe ("a"));
  g_assert_false (vd_path_is_safe (NULL));
  g_assert_false (vd_path_is_safe (""));
  g_assert_false (vd_path_is_safe ("/etc/passwd"));
  g_assert_false (vd_path_is_safe ("../x"));
  g_assert_false (vd_path_is_safe ("a/../x"));
  g_assert_false (vd_path_is_safe ("a//x"));
  g_assert_false (vd_path_is_safe ("./x"));
  g_assert_false (vd_path_is_safe ("a\\x"));
  g_assert_false (vd_path_is_safe ("a\nx"));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/manifest/full", test_full);
  g_test_add_func ("/manifest/minimal", test_minimal);
  g_test_add_func ("/manifest/executable", test_executable);
  g_test_add_func ("/manifest/wrong", test_wrong);
  g_test_add_func ("/manifest/all-problems", test_all_problems_at_once);
  g_test_add_func ("/manifest/hostile", test_hostile);
  g_test_add_func ("/manifest/load", test_load);
  g_test_add_func ("/manifest/ids-and-paths", test_ids_and_paths);
  return g_test_run ();
}
