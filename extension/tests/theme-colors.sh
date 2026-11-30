#!/bin/sh
# theme-colors.sh SOURCE_DIR: the shell's colours following the system theme, driven by theme-colors.js, then its
# text following the font picked, by theme-font.js, on copies of palette.js, theme.js and contrast.js whose GNOME
# Shell imports are stand-ins of the test's (nothing is drawn: the stand-in stage counts what is drawn again). GLib
# and GSettings are real: the keyfile backend in a directory of the test's own, vibeos.Theme's and vibeos.Interface's
# schemas (libtonal/data and libvibeos/data, beside the extension in the source tree) and a High contrast key.
#
# vibeos-theme is a stand-in that stores made-up palettes for the seed (every tone of six palettes, as the real one
# stores them), unless VIBEOS_THEME_TOOL names the real one (libtonal's build): then its own palettes, and the default
# seed's colours are checked against the ones the shell starts with.
#
# Then a lint over every module: no colour of the palette is baked into an actor as it is made (a style or a Clutter
# colour in its construction properties), where a change of theme would never reach it; a module sets such a colour
# in a function it gives themed(). The pairing dialog is the exception: it is made again for every pairing.
set -eu
src=$1
here=$(cd "$(dirname "$0")" && pwd)
schema=$src/../libtonal/data/vibeos.Theme.gschema.xml
interface=$src/../libvibeos/data/vibeos.Interface.gschema.xml
if [ ! -f "$schema" ] || [ ! -f "$interface" ] || ! command -v glib-compile-schemas > /dev/null; then
	echo "theme-colors: skipped: no $schema, $interface or glib-compile-schemas"
	exit 77
fi
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
mkdir -p "$t/schemas" "$t/config"
cp "$schema" "$interface" "$t/schemas/"
cat > "$t/schemas/a11y.gschema.xml" << 'EOF'
<schemalist>
  <schema id="org.gnome.desktop.a11y.interface" path="/org/gnome/desktop/a11y/interface/">
    <key name="high-contrast" type="b"><default>false</default></key>
  </schema>
</schemalist>
EOF
glib-compile-schemas --strict "$t/schemas"
export GSETTINGS_SCHEMA_DIR="$t/schemas" GSETTINGS_BACKEND=keyfile XDG_CONFIG_HOME="$t/config"

for f in palette.js theme.js contrast.js; do
	sed -E -e "s#'gi://(St|Cogl|Clutter)'#'./gi-\1.js'#" \
	    -e "s#'resource:///org/gnome/shell/misc/signals.js'#'./signals.js'#" "$src/$f" > "$t/$f"
done
# the tests import the stand-ins first: GNOME Shell's connectObject on every GObject, and its global.stage
for test in theme-colors theme-font; do
	cp "$here/$test.js" "$t/$test.js"
	sed -i "1i import './shell-env.js';" "$t/$test.js"
done
cat > "$t/shell-env.js" << 'EOF'
import GObject from 'gi://GObject';
const tracked = new Map();
GObject.Object.prototype.connectObject = function (...args) {
    const owner = args.pop();
    const ids = tracked.get(owner) ?? [];
    for (let i = 0; i < args.length; i += 2)
        ids.push([this, this.connect(args[i], args[i + 1])]);
    tracked.set(owner, ids);
};
GObject.Object.prototype.disconnectObject = function (owner) {
    for (const [obj, id] of tracked.get(owner) ?? [])
        if (obj === this)
            obj.disconnect(id);
};
EOF
cat > "$t/gi-St.js" << 'EOF'
export class Widget {
    constructor() {
        this.style = '';
        this.redraws = 0;
        this._children = [];
        this._destroy = [];
    }

    add_child(child) {
        this._children.push(child);
    }

    get_children() {
        return this._children;
    }

    queue_redraw() {
        this.redraws++;
    }

    connect(signal, handler) {
        if (signal === 'destroy')
            this._destroy.push(handler);
        return 0;
    }

    destroy() {
        this._destroy.forEach(h => h(this));
    }
}
export class DrawingArea extends Widget {
    constructor() {
        super();
        this.repaints = 0;
    }

    queue_repaint() {
        this.repaints++;
    }
}
export class Text extends Widget {
    constructor(fontName) {
        super();
        this.font_name = fontName;
    }
}
export const stage = new Widget();
globalThis.global = {stage};
export default {Widget, DrawingArea};
EOF
printf "export default {Color: class {\n    constructor(p) {\n        Object.assign(this, p);\n    }\n}};\n" > "$t/gi-Cogl.js"
printf "import {Text} from './gi-St.js';\nexport default {Text};\n" > "$t/gi-Clutter.js"
printf "export const sp = v => v;\n" > "$t/units.js"
printf "export class EventEmitter {\n    emit() {}\n}\n" > "$t/signals.js"

# vibeos-theme, counted: the real one, or a stand-in storing palettes made up from the seed
counter=$t/runs
if [ -n "${VIBEOS_THEME_TOOL:-}" ]; then
	real=real
	printf '#!/bin/sh\necho run >> "%s"\nexec "%s" "$@"\n' "$counter" "$VIBEOS_THEME_TOOL" > "$t/tool"
else
	real=stand-in
	cat > "$t/stand-in.js" << 'EOF'
// vibeos-theme --apply, made up: each palette's 101 tones from the seed, black at 0 and white at 100, its chroma the
// palette's share of the seed's; the inputs as `applied`
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
const s = new Gio.Settings({schema_id: 'vibeos.Theme'});
const seed = s.get_uint('seed') & 0xffffff;
const base = [(seed >> 16) & 255, (seed >> 8) & 255, seed & 255];
const SHARE = {accent1: 1, accent2: 0.5, accent3: 0.7, neutral1: 0.06, neutral2: 0.12, error: 0.9};
const tones = {};
for (const [name, f] of Object.entries(SHARE)) {
    tones[name] = [];
    for (let t = 0; t <= 100; t++) {
        const bell = 1 - Math.abs(t - 50) / 50;
        const c = base.map(v => Math.max(0, Math.min(255, Math.round(t * 2.55 + (v - 128) * f * bell))));
        tones[name].push(((0xff << 24) | (c[0] << 16) | (c[1] << 8) | c[2]) >>> 0);
    }
}
const variant = new GLib.Variant('a{sau}', tones);
s.delay();
s.set_value('dark-tones', variant);
s.set_value('light-tones', variant);
s.set_value('applied', new GLib.Variant('(usdb)', [seed, s.get_string('style'), s.get_double('contrast'),
    s.get_boolean('pure-black')]));
s.apply();
Gio.Settings.sync();
EOF
	printf '#!/bin/sh\necho run >> "%s"\nexec gjs -m "%s"\n' "$counter" "$t/stand-in.js" > "$t/tool"
fi
chmod +x "$t/tool"
gjs -m "$t/theme-colors.js" "$t/tool" "$real" "$counter"
gjs -m "$t/theme-font.js"

# the lint: a palette colour in an actor's construction properties
names='Color|SurfaceEffect|TabletShade|TabletTaskbar|SHADE_PANEL|BackGesture|CHIP_COLOUR|BUTTON_COLOUR|PILL_FILL|GLYPH_COLOR|SCRIM|TABLET_TILE'
fixed='Color\.(white|black|battery[A-Za-z]*)\b'
bad=$(cd "$src" && grep -nE "^\s*(style|color|background_color): .*(^|[^.[:alnum:]_])($names)\b" ./*.js |
	grep -vE "^\./pairdialog\.js:" | sed -E "s/$fixed//g" | grep -E "(^|[^.[:alnum:]_])($names)\b" || true)
if [ -n "$bad" ]; then
	printf 'theme-colors: FAIL: a palette colour baked into an actor as it is made (give it to themed()):\n%s\n' "$bad"
	exit 1
fi
echo "theme-colors: no palette colour is baked into an actor as it is made"
