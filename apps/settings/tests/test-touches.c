/* Fingers on Settings' PIN pad, each its own (src/ns-touches.c): a second finger landing before the first lifts is a
 * press of its own, on another key or on the same one, entered as it lifts, in the order they lift; a finger that
 * slides off enters nothing; a cancelled one nothing; the key looks pressed while any finger is on it; a finger whose
 * end was lost, and more fingers than there is room for, lose no new press. */
#include "../src/ns-touches.h"

static int failures;

static void
check (const char *name, gboolean ok)
{
  g_print ("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok)
    failures++;
}

/* the fingers: any distinct pointers */
static char A, B, C, MOUSE;

int
main (void)
{
  NsTouches t;
  GString *typed = g_string_new (NULL);
  int k;

#define UP(id, key) ((k = ns_touches_up (&t, (id), (key))) >= 0 ? (void) g_string_append_c (typed, '0' + k) : (void) 0)

  ns_touches_clear (&t);
  check ("a finger on a key: a click", ns_touches_down (&t, &A, 1));
  check ("between keys: no click", !ns_touches_down (&t, &B, -1));
  UP (&B, -1);
  check ("the key looks pressed", ns_touches_pressed (&t, 1) && !ns_touches_pressed (&t, 2));
  check ("a second finger, on another key, before the first lifts: a click", ns_touches_down (&t, &B, 2));
  check ("both look pressed", ns_touches_pressed (&t, 1) && ns_touches_pressed (&t, 2));
  UP (&A, 1);
  UP (&B, 2);
  check ("two keys, overlapping: both entered, in the order they lift", !g_strcmp0 (typed->str, "12"));

  g_string_truncate (typed, 0);
  ns_touches_down (&t, &A, 7);
  ns_touches_down (&t, &B, 7);
  UP (&A, 7);
  check ("one key, two fingers: still pressed while one is on it", ns_touches_pressed (&t, 7));
  UP (&B, 7);
  check ("one key, two fingers overlapping: entered twice", !g_strcmp0 (typed->str, "77"));
  check ("all up: nothing pressed", !ns_touches_pressed (&t, 7));

  g_string_truncate (typed, 0);
  ns_touches_down (&t, &A, 3);
  ns_touches_down (&t, &B, 4);
  UP (&B, 4);
  UP (&A, 3);
  check ("lifted the other way round: in the order they lift", !g_strcmp0 (typed->str, "43"));

  g_string_truncate (typed, 0);
  ns_touches_down (&t, &A, 5);
  UP (&A, 6);
  ns_touches_down (&t, &B, 5);
  UP (&B, -1);
  ns_touches_down (&t, &C, 8);
  ns_touches_cancel (&t, &C);
  UP (&C, 8);
  UP (&A, 5);
  check ("slid off to another key, or between keys, cancelled, lifted twice: nothing", typed->len == 0 &&
         !ns_touches_pressed (&t, 5) && !ns_touches_pressed (&t, 8));

  g_string_truncate (typed, 0);
  ns_touches_down (&t, &MOUSE, 9);
  ns_touches_down (&t, &A, 0);
  UP (&A, 0);
  UP (&MOUSE, 9);
  check ("the mouse and a finger together: both", !g_strcmp0 (typed->str, "09"));

  g_string_truncate (typed, 0);
  ns_touches_down (&t, &A, 1);
  ns_touches_down (&t, &A, 2);
  UP (&A, 2);
  check ("a finger whose end was lost lands again: the new key", !g_strcmp0 (typed->str, "2") &&
         !ns_touches_pressed (&t, 1));

  g_string_truncate (typed, 0);
  ns_touches_clear (&t);
  {
    static char many[NS_TOUCHES_MAX + 1];
    for (guint i = 0; i < NS_TOUCHES_MAX; i++)
      ns_touches_down (&t, &many[i], 1);
    check ("every place taken: a new finger still lands", ns_touches_down (&t, &many[NS_TOUCHES_MAX], 2));
    UP (&many[NS_TOUCHES_MAX], 2);
    UP (&many[0], 1);
    UP (&many[1], 1);
    check ("... in the place of the one down longest", !g_strcmp0 (typed->str, "21"));
  }

  ns_touches_down (&t, &A, 4);
  ns_touches_clear (&t);
  UP (&A, 4);
  check ("cleared (the pad out of reach): nothing pressed, its finger enters nothing",
         !ns_touches_pressed (&t, 4) && !g_strcmp0 (typed->str, "21"));

  g_string_free (typed, TRUE);
  g_print (failures ? "%d FAILED\n" : "ALL PASSED\n", failures);
  return failures ? 1 : 0;
}
