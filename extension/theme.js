// The system's colours in the shell: vibeos.Theme, which Settings' Wallpaper and style sets (a preset's seed), as the
// apps follow it (libvibeos). The apps compute their scheme from the seed themselves; the shell takes the palettes
// vibeos-theme --apply stores beside it (dark-tones: every tone of each palette), sets the colours it draws with from
// them (palette.js setThemeTones) and has everything that shows them take them at once (colorsChanged): no restart, as
// Android's system UI follows a new wallpaper colour.
//
// The stored palettes are the seed's only once vibeos-theme --apply has run for it: Settings runs it after it sets the
// seed. Where they are not (the seed set some other way, or a system updated from a version that stored less: the
// `applied` key says what they were computed from), the shell runs vibeos-theme --apply itself, once for each seed,
// and takes the colours when they are stored. Until then it draws with the ones it has.
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import St from 'gi://St';

import {runThemed, setThemeTones} from './palette.js';

const SCHEMA = 'vibeos.Theme';
const INPUTS = ['seed', 'style', 'contrast', 'pure-black'];
// how long after a change of the seed the shell waits for vibeos-theme --apply (Settings runs it) before it runs it
const APPLY_WAIT_MS = 1500;

// every drawing area under `actor` drawn again, and every actor painted again
function repaintAll(actor) {
    if (actor instanceof St.DrawingArea)
        actor.queue_repaint();
    else
        actor.queue_redraw();
    for (const child of actor.get_children())
        repaintAll(child);
}

// after the colours changed (the theme, High contrast): the colours baked into actors set again, then everything
// drawn again
export function colorsChanged() {
    runThemed();
    repaintAll(global.stage);
}

export class SystemTheme {
    // tool: vibeos-theme's path (the tests give theirs), null for none (the colours are then the stored ones only)
    constructor({tool = GLib.find_program_in_path('vibeos-theme'), wait = APPLY_WAIT_MS} = {}) {
        this._tool = tool;
        this._wait = wait;
        this._asked = null;             // the inputs vibeos-theme --apply was last run for
        this._waitId = 0;
        this._applying = null;
        const schema = Gio.SettingsSchemaSource.get_default()?.lookup(SCHEMA, true);
        if (!schema?.has_key('dark-tones') || !schema.has_key('applied')) {
            log('vibeos: theme: no vibeos.Theme with its tones: the default colours');
            return;
        }
        this._settings = new Gio.Settings({settings_schema: schema});
        this._settings.connectObject('changed', (s, key) => this._changed(key), this);
        // before anything is drawn: nothing to draw again yet
        this._load();
        this._check();
    }

    // the stored palettes taken, true when the colours changed
    _load() {
        return setThemeTones(this._settings.get_value('dark-tones').deepUnpack());
    }

    _changed(key) {
        if (key === 'dark-tones' && this._load()) {
            log('vibeos: theme: the colours of the stored theme');
            colorsChanged();
        }
        if (INPUTS.includes(key) || key === 'applied' || key === 'dark-tones')
            this._check();
    }

    // the inputs the stored colours should have been computed from, as a string
    _inputs() {
        const s = this._settings;
        return JSON.stringify([s.get_uint('seed') & 0xffffff, s.get_string('style'), s.get_double('contrast'),
            s.get_boolean('pure-black')]);
    }

    get stale() {
        const tones = this._settings.get_value('dark-tones').deepUnpack();
        return JSON.stringify(this._settings.get_value('applied').deepUnpack()) !== this._inputs() ||
            !tones.accent1?.length;
    }

    // stale: vibeos-theme --apply after a while (whoever set the seed may be running it), unless it ran for these
    _check() {
        if (this._waitId) {
            GLib.source_remove(this._waitId);
            this._waitId = 0;
        }
        if (!this.stale)
            return;
        this._waitId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, this._wait, () => {
            this._waitId = 0;
            this._apply();
            return GLib.SOURCE_REMOVE;
        });
    }

    _apply() {
        const inputs = this._inputs();
        if (!this.stale || this._applying || inputs === this._asked)
            return;
        if (!this._tool) {
            log('vibeos: theme: the stored colours are not the theme\'s, and there is no vibeos-theme to store them');
            return;
        }
        this._asked = inputs;
        log(`vibeos: theme: the stored colours are not the theme's (${inputs}): vibeos-theme --apply`);
        try {
            const proc = Gio.Subprocess.new([this._tool, '--apply'], Gio.SubprocessFlags.NONE);
            this._applying = proc;
            proc.wait_check_async(null, (p, result) => {
                this._applying = null;
                try {
                    p.wait_check_finish(result);
                } catch (e) {
                    log(`vibeos: theme: vibeos-theme --apply: ${e.message}`);
                }
            });
        } catch (e) {
            this._applying = null;
            log(`vibeos: theme: vibeos-theme --apply: ${e.message}`);
        }
    }

    destroy() {
        if (this._waitId)
            GLib.source_remove(this._waitId);
        this._waitId = 0;
        this._settings?.disconnectObject(this);
        this._settings = null;
        // as High contrast leaves them (contrast.js): what is left of the shell is being taken down
        setThemeTones(null);
    }
}
