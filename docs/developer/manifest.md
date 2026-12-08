# vibeos-app.yaml

Every VibeOS app project has one, in its top directory. It says what the app is and what it needs. The SDK reads it
(`vibe-sdk check`), and the market will read the same file: what it says is checked, not trusted. This is schema 1.

```yaml
schema: 1

app:
  id: top.example.notes            # reverse-DNS; also the desktop file's name and the GApplication id
  name: Vibe Notes                 # what people see
  version: 1.0.0
  summary: A simple notes application
  description: |                   # optional
    A native notes application for VibeOS.
  category: productivity           # optional; lower case letters and hyphens

publisher:                         # optional while developing; the market requires it
  name: Example Developer
  website: https://example.org
  support: mailto:help@example.org # https:// or mailto:

build:
  system: meson                    # the only one
  target: arm64                    # the only one; the market builds for it
  sdk: ">=0.1"                     # the SDK versions it builds with
  executable: src/notes            # optional; where Meson puts the program, in the build directory

permissions:                       # what the sandbox may give it
  - files
  - network

market:
  icon: assets/icon.png
  screenshots:
    - assets/screenshot-main.png   # at most 8
```

## Rules

| Key | Rule |
|---|---|
| `schema` | `1`. Required. |
| `app.id` | At least two dot-separated parts of ASCII letters, digits and underscores; none starts with a digit; at most 120 characters. No hyphens: the id is also a D-Bus name and, with the dots as slashes, an object path (`/top/example/notes`). The project's directory has this name. Required. |
| `app.name` | 1 to 64 characters, no `"`, `\`, `<`, `>` or `&`: it goes as it is into the desktop file, the AppStream file and a C string. Required. |
| `app.version` | Starts with a digit; letters, digits and `. + ~ -`; at most 64 characters. Required. |
| `app.summary` | 1 to 120 characters, one line. Required. |
| `app.description` | At most 4000 characters, newlines allowed. |
| `app.category` | Lower case letters and hyphens, at most 32. |
| `publisher.*` | `name` as `app.name`; `website` an `https://` address; `support` an `https://` or `mailto:` address. |
| `build.system`, `build.target` | `meson`, `arm64`. |
| `build.sdk` | `>=` and a version: `>=0.1`. |
| `build.executable` | A relative path with no `..`. Default: `src/` and the id's last part in lower case (`src/notes`). |
| `permissions` | A list of the sandbox's names, each once: `network location camera microphone contacts calendar phone sms files background` (`sandbox/src/vs-perms.h`). |
| `market.icon`, `market.screenshots` | Relative paths inside the project, to plain files (not links), at most 8 screenshots. |

No text in a manifest has a control or invisible formatting character (Unicode's Cc and Cf, and the line and
paragraph separators): no bidi override, embedding or isolate (a U+202E shows the rest of a name backwards), no
zero-width space, no soft hyphen, no byte order mark. A newline is allowed in `app.description` only. The zero-width
non-joiner and joiner (U+200C, U+200D) are allowed between two characters that show (letters, marks, symbols: not a
control, format or space character), as Persian words and emoji sequences need them, so never first or last, nor two
together; a path has none. The problem names such a character by its code point (`U+202E`).

Anything else is a problem: an unknown key, a key twice, a list where text goes. The file is at most 256 KiB, nested
at most 8 deep, with at most 2000 values, and has no YAML anchors, aliases or second document. A manifest is never
executed; these limits are there because an agent or an upload can make a hostile one.

`vibe-sdk check` adds what a manifest alone cannot say: `app.id` is the directory's name, `meson.build` is there, and
the icon and screenshots exist.

## Permissions

The sandbox enforces these ten (`vibeos-sandbox`, the portals' permission store). An app gets nothing it does not
declare: a preview (`vibe-sdk run`) runs without it, and a package carries the list in its desktop file
(`X-VibeOS-Permissions`), so the installed app is registered with the rest denied. Of what it declares, network is
allowed; location, camera and the microphone are asked for the first time the app wants them; contacts, calendar,
phone, SMS and files are off until the user turns them on in Settings. Declaring a permission tells the user before
they install; it does not turn it on. Declare what the app uses and nothing else: the market compares the two.
