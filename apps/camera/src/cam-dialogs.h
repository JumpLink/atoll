/* cam-dialogs: the Camera's dialog (its Settings' choices are pages of their own, libvibeos's settings pickers).
 *
 *   cam_location_dialog   "Add photo and video locations": asked once, when "Save location data" was never set
 *                         and the phone can locate at all */
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* @turn_on: "Turn on"; FALSE for "Later", Back or a tap outside */
typedef void (*CamLocationDone) (gboolean turn_on, gpointer data);
void cam_location_dialog (GtkWidget *parent, CamLocationDone done, gpointer data);

G_END_DECLS
