# @APP_NAME@

A VibeOS app (`@APP_ID@`), made from the SDK's `basic-gtk` template.

```sh
vibe-sdk check       # the manifest and the project's files
vibe-sdk build       # meson and ninja, in the build directory the SDK keeps for it
vibe-sdk run         # starts the built app on this screen
vibe-sdk log JOB     # a job's output
vibe-sdk package     # the app as an installable .deb
vibe-sdk install     # App Installer installs it, once you confirm
```

`vibeos-app.yaml` says what the app is and what it needs; `src/` is the program; `data/` is its desktop file, its
AppStream entry and its icon. Add a LICENSE before you publish.
