/* dictate-vad-none: the voice activity detector (dictate-vad.h) left out, for an app that never takes turns
 * (Dictate: dictate_engine_set_turns is never on). No model is found, so the engine would cut a turn by its loudness,
 * and the app needs no ONNX Runtime. Vibe and Navi build dictate-vad.c instead. */
#include "dictate-vad.h"

#include <gio/gio.h>

char *
dictate_vad_find (void)
{
  return NULL;
}

DictateVad *
dictate_vad_load (const char *model, GError **error)
{
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "built without a voice activity detector");
  return NULL;
}

void
dictate_vad_free (DictateVad *self)
{
}

void
dictate_vad_reset (DictateVad *self)
{
}

float
dictate_vad_frame (DictateVad *self, const float *frame)
{
  return -1;
}
