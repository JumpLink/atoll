/* The launcher's text in the font picked in Settings (text.c), on a fontconfig of the test's own with the
 * repository's VibeOS Roboto and Droid Sans Mono (FONTCONFIG_FILE, written by meson), and a renderer of the test's:
 * the glyph atlas is a size and a count of what is written to it, and a draw a list of quads.
 *   - The system's family takes the font picked first, its letters from VibeOS Roboto where the font has none; other
 *     families keep theirs; the system's font again is the very font of before.
 *   - The atlas, never reclaimed otherwise, is emptied for a new font: a layout made before draws nothing (and is
 *     not a dangling pointer), one made after has its glyphs again, even when the atlas was full. */
#include "gfx.h"
#include "text.h"

#include <glib.h>

/* ---- the renderer, made up ---- */

static GfxTex atlas;
static int writes;
static GfxInst quads[256];
static int n_quads;

GfxTex *
gfx_tex_new (int w, int h, GfxFormat format)
{
  atlas = (GfxTex) { w, h, format, false };
  return &atlas;
}

void
gfx_tex_write (GfxTex *t, int x, int y, int w, int h, const void *pixels, int stride)
{
  g_assert_true (t == &atlas);
  g_assert_cmpint (x + w, <=, t->w);
  g_assert_cmpint (y + h, <=, t->h);
  writes++;
}

GfxInst *
gfx_push (GfxTex *tex, GfxPipe pipe)
{
  GfxInst *q = &quads[n_quads++ % G_N_ELEMENTS (quads)];

  *q = (GfxInst) { .a = 1 };
  return q;
}

/* the quads a draw of `l` pushes that have a size: its glyphs that show */
static int
drawn (TextLayout *l)
{
  int shown = 0;

  n_quads = 0;
  text_draw (l, 0, 0, GFX_RGBA (0xffffff, 1));
  for (int i = 0; i < n_quads; i++)
    shown += quads[i].w > 0 && quads[i].h > 0;
  return shown;
}

/* ---- the tests ---- */

static gboolean
monospaced (TextFont *f)
{
  return text_width (f, "iiii") == text_width (f, "MMMM");
}

static void
test_picked (void)
{
  TextFont *system = text_font_axes ("VibeOS Roboto", 600, 40, "opsz=16");
  TextFont *mono = text_font ("Droid Sans Mono", 400, 40);
  TextFont *picked;

  g_assert_nonnull (system);
  g_assert_false (monospaced (system));
  /* Droid Sans Mono picked: the system's family is in it */
  text_set_picked ("Droid Sans Mono");
  picked = text_font_axes ("VibeOS Roboto", 600, 40, "opsz=16");
  g_assert_true (picked != system);
  g_assert_true (monospaced (picked));
  /* a letter it lacks (Hausa's Ɓ) from VibeOS Roboto, at the size, weight and axes asked */
  g_assert_cmpfloat (text_width (picked, "Ɓ"), ==, text_width (system, "Ɓ"));
  g_assert_cmpfloat (text_width (picked, "Ɓ"), !=, text_width (picked, "B"));
  /* a family asked for by name is not the system's: the same font as before */
  g_assert_true (text_font ("Droid Sans Mono", 400, 40) == mono);
  /* the system's again: the very font of before */
  text_set_picked (NULL);
  g_assert_true (text_font_axes ("VibeOS Roboto", 600, 40, "opsz=16") == system);
  text_set_picked ("");
  g_assert_true (text_font_axes ("VibeOS Roboto", 600, 40, "opsz=16") == system);
}

static void
test_clear (void)
{
  TextFont *f = text_font ("VibeOS Roboto", 400, 30);
  TextLayout *before = text_layout (f, "Hello", 0, 1, TEXT_LEFT), *after;
  int written;

  g_assert_cmpint (drawn (before), ==, 5);
  /* laid out again, nothing new is written */
  written = writes;
  text_layout_free (text_layout (f, "Hello", 0, 1, TEXT_LEFT));
  g_assert_cmpint (writes, ==, written);
  /* emptied: the old layout draws nothing; a new one writes its glyphs again and shows them */
  text_clear_glyphs ();
  g_assert_cmpint (drawn (before), ==, 0);
  after = text_layout (f, "Hello", 0, 1, TEXT_LEFT);
  g_assert_cmpint (writes, >, written);
  g_assert_cmpint (drawn (after), ==, 5);
  text_layout_free (before);
  text_layout_free (after);
}

/* a few fonts' glyphs fill the atlas: emptied, it has room for a new font's */
static void
test_full (void)
{
  static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
  TextLayout *l;

  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*glyph atlas is full*");
  for (int px = 300; px < 1000; px += 50)
    text_layout_free (text_layout (text_font ("VibeOS Roboto", 400, px), letters, 0, 1, TEXT_LEFT));
  g_test_assert_expected_messages ();
  /* full: a new font's glyphs are not there */
  l = text_layout (text_font ("Droid Sans Mono", 400, 200), "Hello", 0, 1, TEXT_LEFT);
  g_assert_cmpint (drawn (l), <, 5);
  text_layout_free (l);
  /* emptied for it, they are */
  text_clear_glyphs ();
  l = text_layout (text_font ("Droid Sans Mono", 400, 200), "Hello", 0, 1, TEXT_LEFT);
  g_assert_cmpint (drawn (l), ==, 5);
  text_layout_free (l);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_assert_nonnull (g_getenv ("FONTCONFIG_FILE"));
  g_assert_true (text_init ());
  g_test_add_func ("/text/picked", test_picked);
  g_test_add_func ("/text/clear", test_clear);
  g_test_add_func ("/text/full", test_full);
  return g_test_run ();
}
