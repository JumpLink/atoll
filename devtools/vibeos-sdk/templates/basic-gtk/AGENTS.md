# Working on @APP_NAME@ (`@APP_ID@`)

A native VibeOS app: C, GTK 4, libvibeos, built with Meson. VibeOS is GNOME on Debian for touch devices, so the app
must work with a finger on a phone-sized screen (about 360 x 760 dp) as well as on a tablet.

## Commands

- `vibe-sdk check` first, after every change to `vibeos-app.yaml` or the file layout. It lists every problem at once.
- `vibe-sdk build`, then `vibe-sdk log JOB` for the compiler's output when it fails.
- `vibe-sdk run` starts the app. The app is built by `meson compile`; do not install it into the system.

## Rules

- Do not change `app.id` in `vibeos-app.yaml`: it is the desktop file's name, the GApplication id and the app's
  identity in the store. Keep the three in step if you must (`data/<id>.desktop`, `data/<id>.metainfo.xml`,
  `data/<id>.svg` and `APP_ID` in `meson.build`).
- Declare every permission the app uses under `permissions:` in `vibeos-app.yaml` (`network`, `location`, `camera`,
  `microphone`, `contacts`, `calendar`, `phone`, `sms`, `files`, `background`) and nothing it does not use. The
  sandbox enforces them.
- Work only inside this directory. Do not read or write the user's other files, and never put secrets, keys or
  tokens in the project: `.vibeosignore` lists what a published snapshot leaves out.
- The build must work offline from this directory with Meson and the SDK's libraries only: no downloads in
  `meson.build`, no scripts that fetch anything.

## UI

- Call `vibeos_init ()` once in the application's `startup`; make windows with `vibeos_window_new ()` and put the
  content in with `vibeos_window_set_content ()`.
- Sizes are dp (one GTK pixel is one dp on the phone). Touch targets are at least 48 dp. Use libvibeos's widgets
  (`vibeos_text_button_new`, `vibeos_icon_button_new`, `vibeos_fab_new`, switches, dialogs, snackbars) rather than
  GTK's desktop ones where there is one.
- Colours come from the theme: `vibeos_color (VIBEOS_PRIMARY)` and the `@vibeos_*` names in CSS, so the app follows
  light and dark. Do not hard-code colours.
- The headers are in `vibeos-1` (`pkg-config --cflags vibeos-1`); read `vibeos-style.h` first.
