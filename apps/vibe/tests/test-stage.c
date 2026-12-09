/* test-stage: the field under Vibe's conversation (dictate-stage.h), on a display of its own (tests/test-stage.sh: a
 * headless weston of a phone's size).
 *
 * Only Vibe's conversation has the field (the introduction's stage and the voice sample's have none).
 *
 * What is typed goes out as "typed", stripped, on Enter and on the send button, and the field is emptied; nothing
 * blank goes, and the send button shows only while there is something to send. The window opens with the field not
 * focused, so the on-screen keyboard stays down until the field is tapped, and dictate_stage_release_field () puts
 * it down again. The field is at the bottom of the stage, right under the conversation, and stays there as the stage
 * gets shorter (the keyboard up: the window shrinks), the conversation still scrolled to its end. */
#include "dictate-stage.h"

#include <spongy-gtk.h>
#include <vibeos.h>

typedef struct {
  GtkWidget *window, *keyboard;
  DictateStage *stage;
  GtkWidget *field, *text, *send, *composer, *scroller;
  GPtrArray *typed;
} Fixture;

static GtkWidget *
find (GtkWidget *widget, const char *css, GType type)
{
  if ((css && gtk_widget_has_css_class (widget, css)) || (type && G_TYPE_CHECK_INSTANCE_TYPE (widget, type)))
    return widget;
  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    {
      GtkWidget *found = find (child, css, type);

      if (found)
        return found;
    }
  return NULL;
}

static gboolean
time_up (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}

/* the main loop run for `ms` (frames drawn, idles run) */
static void
run_for (guint ms)
{
  gboolean up = FALSE;

  g_timeout_add (ms, time_up, &up);
  while (!up)
    g_main_context_iteration (NULL, TRUE);
}

static void
on_typed (DictateStage *stage, const char *text, Fixture *f)
{
  g_ptr_array_add (f->typed, g_strdup (text));
}

static gboolean
focus_in_field (Fixture *f)
{
  GtkWidget *focus = gtk_root_get_focus (GTK_ROOT (f->window));

  return focus && (focus == f->field || gtk_widget_is_ancestor (focus, f->field));
}

/* the field: at the stage's bottom, right under the scroller, as wide as the stage */
static void
check_layout (Fixture *f)
{
  graphene_rect_t field, scroller;
  int height = gtk_widget_get_height (GTK_WIDGET (f->stage));

  g_assert_cmpint (height, >, 0);
  g_assert_true (gtk_widget_compute_bounds (f->composer, GTK_WIDGET (f->stage), &field));
  g_assert_true (gtk_widget_compute_bounds (f->scroller, GTK_WIDGET (f->stage), &scroller));
  g_assert_cmpfloat (field.size.height, >, 0);
  g_assert_cmpfloat_with_epsilon (field.origin.y + field.size.height, height, 0.5);
  g_assert_cmpfloat_with_epsilon (scroller.origin.y + scroller.size.height, field.origin.y, 0.5);
  g_assert_cmpfloat_with_epsilon (field.size.width, gtk_widget_get_width (GTK_WIDGET (f->stage)), 0.5);
}

/* the conversation at its end */
static void
check_at_end (Fixture *f)
{
  GtkAdjustment *adjustment = spongy_scroll_view_get_vadjustment (SPONGY_SCROLL_VIEW (f->scroller));

  g_assert_cmpfloat (gtk_adjustment_get_upper (adjustment), >, gtk_adjustment_get_page_size (adjustment));
  g_assert_cmpfloat_with_epsilon (gtk_adjustment_get_value (adjustment),
                                  gtk_adjustment_get_upper (adjustment) - gtk_adjustment_get_page_size (adjustment), 2);
}

static void
setup (Fixture *f, gconstpointer data)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);

  f->typed = g_ptr_array_new_with_free_func (g_free);
  f->stage = DICTATE_STAGE (dictate_stage_new (NULL));
  dictate_stage_set_typing (f->stage, TRUE);
  gtk_widget_set_vexpand (GTK_WIDGET (f->stage), TRUE);
  gtk_box_append (GTK_BOX (box), GTK_WIDGET (f->stage));
  /* the on-screen keyboard's room, none until it is "up" */
  f->keyboard = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_append (GTK_BOX (box), f->keyboard);
  f->window = gtk_window_new ();
  gtk_window_set_default_size (GTK_WINDOW (f->window), 360, 761);
  gtk_window_set_child (GTK_WINDOW (f->window), box);
  g_signal_connect (f->stage, "typed", G_CALLBACK (on_typed), f);
  f->composer = find (GTK_WIDGET (f->stage), "dictate-composer", 0);
  f->field = find (GTK_WIDGET (f->stage), "dictate-composer-field", 0);
  f->send = find (GTK_WIDGET (f->stage), "dictate-composer-send", 0);
  g_assert_nonnull (f->composer);
  g_assert_true (GTK_IS_ENTRY (f->field));
  g_assert_true (VIBEOS_IS_PRESSABLE (f->send));
  f->text = find (f->field, NULL, GTK_TYPE_TEXT);
  g_assert_nonnull (f->text);
  f->scroller = gtk_widget_get_prev_sibling (f->composer);
  g_assert_true (SPONGY_IS_SCROLL_VIEW (f->scroller));
  gtk_window_present (GTK_WINDOW (f->window));
  run_for (300);
}

static void
teardown (Fixture *f, gconstpointer data)
{
  gtk_window_destroy (GTK_WINDOW (f->window));
  run_for (50);
  g_ptr_array_unref (f->typed);
}

/* Enter and the send button send it, stripped; blank is not sent; the button only with text */
static void
test_send (Fixture *f, gconstpointer data)
{
  g_assert_false (gtk_widget_get_visible (f->send));
  gtk_editable_set_text (GTK_EDITABLE (f->field), "   ");
  g_assert_false (gtk_widget_get_visible (f->send));
  g_signal_emit_by_name (f->text, "activate");
  g_assert_cmpuint (f->typed->len, ==, 0);

  gtk_editable_set_text (GTK_EDITABLE (f->field), "  make me a notes app \n");
  g_assert_true (gtk_widget_get_visible (f->send));
  /* Enter */
  g_signal_emit_by_name (f->text, "activate");
  g_assert_cmpuint (f->typed->len, ==, 1);
  g_assert_cmpstr (f->typed->pdata[0], ==, "make me a notes app");
  g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (f->field)), ==, "");
  g_assert_false (gtk_widget_get_visible (f->send));

  /* the button */
  gtk_editable_set_text (GTK_EDITABLE (f->field), "What time is it?");
  g_assert_true (gtk_widget_get_visible (f->send));
  g_signal_emit_by_name (f->send, "clicked");
  g_assert_cmpuint (f->typed->len, ==, 2);
  g_assert_cmpstr (f->typed->pdata[1], ==, "What time is it?");
  g_assert_cmpstr (gtk_editable_get_text (GTK_EDITABLE (f->field)), ==, "");
  g_assert_false (gtk_widget_get_visible (f->send));

  /* emptied again by the user: nothing to send */
  gtk_editable_set_text (GTK_EDITABLE (f->field), "x");
  gtk_editable_set_text (GTK_EDITABLE (f->field), "");
  g_assert_false (gtk_widget_get_visible (f->send));
  g_signal_emit_by_name (f->send, "clicked");
  g_assert_cmpuint (f->typed->len, ==, 2);
}

/* the keyboard: down at the start, up only with the field focused (tapped), down again when Vibe listens */
static void
test_keyboard (Fixture *f, gconstpointer data)
{
  g_assert_false (focus_in_field (f));
  g_assert_true (gtk_widget_grab_focus (f->field));
  g_assert_true (focus_in_field (f));
  dictate_stage_release_field (f->stage);
  g_assert_false (focus_in_field (f));
  /* and nothing when the field has no focus */
  dictate_stage_release_field (f->stage);
  g_assert_false (focus_in_field (f));
}

/* the field at the bottom, over the keyboard, the conversation at its end */
static void
test_layout (Fixture *f, gconstpointer data)
{
  int full;

  for (int i = 0; i < 12; i++)
    dictate_stage_add_past (f->stage, "What is on my calendar tomorrow?",
                            "You have three things tomorrow. A dentist at nine, lunch with Anna at one, and the "
                            "school play at six.", NULL);
  dictate_stage_set_said (f->stage, "And on Friday?");
  dictate_stage_set_text (f->stage, "Nothing on Friday.", NULL);
  run_for (300);
  check_layout (f);
  check_at_end (f);
  full = gtk_widget_get_height (GTK_WIDGET (f->stage));

  /* the keyboard up: the stage is shorter */
  gtk_widget_set_size_request (f->keyboard, -1, 300);
  run_for (300);
  g_assert_cmpint (gtk_widget_get_height (GTK_WIDGET (f->stage)), ==, full - 300);
  check_layout (f);
  check_at_end (f);

  /* and down again */
  gtk_widget_set_size_request (f->keyboard, -1, -1);
  run_for (300);
  g_assert_cmpint (gtk_widget_get_height (GTK_WIDGET (f->stage)), ==, full);
  check_layout (f);
  check_at_end (f);
}

/* a stage without the field: the introduction's, the voice sample's. The scroller goes down to the bottom */
static void
test_no_field (void)
{
  GtkWidget *window = gtk_window_new ();
  GtkWidget *stage = dictate_stage_new (NULL);
  GtkWidget *composer = find (stage, "dictate-composer", 0);
  graphene_rect_t scroller;

  gtk_window_set_child (GTK_WINDOW (window), stage);
  gtk_window_present (GTK_WINDOW (window));
  run_for (300);
  g_assert_false (gtk_widget_get_visible (composer));
  g_assert_true (gtk_widget_compute_bounds (gtk_widget_get_prev_sibling (composer), stage, &scroller));
  g_assert_cmpfloat_with_epsilon (scroller.origin.y + scroller.size.height, gtk_widget_get_height (stage), 0.5);
  /* and it can be taken away again */
  dictate_stage_set_typing (DICTATE_STAGE (stage), TRUE);
  g_assert_true (gtk_widget_get_visible (composer));
  dictate_stage_set_typing (DICTATE_STAGE (stage), FALSE);
  g_assert_false (gtk_widget_get_visible (composer));
  gtk_window_destroy (GTK_WINDOW (window));
  run_for (50);
}

int
main (int argc, char **argv)
{
  if (!gtk_init_check ())
    {
      g_printerr ("test-stage: no display\n");
      return 77;
    }
  g_test_init (&argc, &argv, NULL);
#if !GTK_CHECK_VERSION (4, 20, 0)
  /* GTK before 4.20 has no @media rules: libvibeos's High contrast ones are a warning there, not the test's failure */
  g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);
#endif
  vibeos_init ();
  g_test_add ("/stage/send", Fixture, NULL, setup, test_send, teardown);
  g_test_add ("/stage/keyboard", Fixture, NULL, setup, test_keyboard, teardown);
  g_test_add ("/stage/layout", Fixture, NULL, setup, test_layout, teardown);
  g_test_add_func ("/stage/no-field", test_no_field);
  return g_test_run ();
}
