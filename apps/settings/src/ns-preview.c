/* The previews' logic (ns-preview.h) */
#include "ns-preview.h"

#include <string.h>

void
ns_settle_moved (NsSettle *s, gint64 now)
{
  /* never 0, which is "none" */
  s->due = MAX (now + NS_PREVIEW_SETTLE_MS, 1);
}

gboolean
ns_settle_check (NsSettle *s, gint64 now, gint64 *wait)
{
  if (!s->due) {
    if (wait)
      *wait = -1;
    return FALSE;
  }
  if (now >= s->due) {
    s->due = 0;
    if (wait)
      *wait = -1;
    return TRUE;
  }
  if (wait)
    *wait = s->due - now;
  return FALSE;
}

gboolean
ns_settle_released (NsSettle *s)
{
  gboolean pending = s->due != 0;
  s->due = 0;
  return pending;
}

void
ns_settle_cancel (NsSettle *s)
{
  s->due = 0;
}

gboolean
ns_preview_waits (NsPreviewSound running, gboolean putting_back)
{
  return putting_back || running == NS_PREVIEW_RING || running == NS_PREVIEW_ALARM;
}

gboolean
ns_preview_stream_plays (gboolean corked, const char *role, guint32 pid, guint32 own)
{
  if (corked)
    return FALSE;
  if (own && pid == own)
    return FALSE;
  return g_strcmp0 (role, "event") != 0;
}

const char *
ns_preview_ringtone (const char *value)
{
  if (!value || !*value || !strcmp (value, "default"))
    return "default";
  if (!strcmp (value, "none"))
    return NULL;
  return value;
}

double
ns_preview_strength (double value)
{
  return CLAMP (value / 100.0, 0.0, 1.0);
}
