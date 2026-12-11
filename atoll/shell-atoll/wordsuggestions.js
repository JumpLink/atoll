// Word suggestions in GNOME's own on-screen keyboard: the strip above the keys (Suggestions in js/ui/keyboard.js, three
// buttons, the middle one the best) that today only IBus fills. This part fills it from VibeOS's keyboard/suggest.js
// (the word being typed completed or corrected by one slip, or between words the next one, from a language's list and
// the words this user types) and keeps GNOME's strip as it is: no strip of our own, no look of our own.
//
// suggest.js and the word lists (keyboard/words/<locale>.txt.gz) are VibeOS's, imported from the installed shell@vibeos
// and read from there, not copied (extension.js hands both in). Where VibeOS's own keyboard (keyboard/keyboard.js,
// _kbSuggest and _kbPick) has the logic, this follows it: the same fields get none, the same picking.
//
// Not in this part, since both need the keys a finger presses (GNOME's keyboard gives an extension no hook there):
//   - auto-correction on space (suggest.js's autocorrection()) and taking it back with backspace
//   - the correction in the strip's middle, in bold: GNOME's strip has no bold
// The `word-suggestions` key of org.gnome.shell.extensions.atoll switches them off, live: the strip is cleared and
// stays empty while it is false (the strip itself is left to GNOME's keyboard).
export const KEY = 'word-suggestions';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';

// an input source's XKB layout -> the language whose word list is used (VibeOS's keyboard has the same table)
export const LOCALES = {us: 'en_US', gb: 'en_GB', de: 'de', fr: 'fr', it: 'it', es: 'es', pl: 'pl', ru: 'ru', ua: 'uk', il: 'iw'};
const FALLBACK = 'en_US';

// A language's word list is read this many lines at a time, between frames
const WORDS_SLICE = 6000;
// what this user types is kept here, a file per language, written this long after the last word learnt
const LEARNT_SAVE_MS = 10000;
// typed after a suggestion was picked (and its space added), these go before that space: "word, " not "word ,"
const SPACE_SWALLOWERS = /^[.,!?;:)\]}%]$/;
// typed after a word, these end it
const SEPARATORS = /^[ .,!?;:)\]}"\u2026\n]$/u;
const LETTER = /^[\p{L}\p{M}]/u;

// The locales that have a word list in @wordsDir
export function listedLocales(wordsDir) {
    const found = [];
    try {
        const children = Gio.File.new_for_path(wordsDir).enumerate_children('standard::name',
            Gio.FileQueryInfoFlags.NONE, null);
        for (const info of children) {
            const m = info.get_name().match(/^(.+)\.txt\.gz$/);
            if (m)
                found.push(m[1]);
        }
    } catch {
        // no lists: the strip has only the words this user types
    }
    return found.sort();
}

// The language the strip suggests in: the one of the input source's XKB layout (without a list of its own, as for
// Polish today, the strip has only the words this user types, not another language's), and for a layout that is not
// in LOCALES the language the session runs in (@languageNames, as GLib.get_language_names(): de_DE.UTF-8, de_DE, de,
// C) where it has a list, a list of the same language in another country being as good (en_AU: en_GB), else English.
// @listed: listedLocales().
export function localeFor(xkbId, languageNames, listed) {
    const layout = LOCALES[(xkbId ?? '').split('+')[0]];
    if (layout)
        return layout;
    for (const name of languageNames) {
        const c = name.split(/[.@]/)[0];
        if (!c || c === 'C' || c === 'POSIX')
            continue;
        if (listed.includes(c))
            return c;
        const language = c.split('_')[0];
        const same = listed.filter(l => l.split('_')[0] === language);
        if (same.length)
            return same.includes(`${language}_${language.toUpperCase()}`) ? `${language}_${language.toUpperCase()}` : same[0];
    }
    return FALLBACK;
}

export class WordSuggestions {
    // suggest: VibeOS's keyboard/suggest.js, imported; wordsDir: its keyboard/words; learntDir: where what this user
    // types is kept; inputMethod, keyboard (GNOME's Main.keyboard), inputSources (the input source manager, or null):
    // the shell's; purposes, hints: Clutter's InputContentPurpose and InputContentHintFlags; languageNames: the
    // session's languages. All of them handed in, so that the glue runs outside the shell (tests/wordsuggestions-test.js).
    // settings: shell@atoll's (get_boolean, connect), or null for always on.
    constructor({suggest, wordsDir, learntDir, inputMethod, keyboard, inputSources = null, purposes, hints,
        languageNames = GLib.get_language_names(), settings = null}) {
        this._settings = settings;
        this._suggest = suggest;
        this._wordsDir = wordsDir;
        this._learntDir = learntDir;
        this._im = inputMethod;
        this._keyboard = keyboard;
        this._sources = inputSources;
        this._hints = hints;
        this._languageNames = languageNames;
        this._listed = listedLocales(wordsDir);
        // fields that get none: not passwords or PINs, numbers, addresses (web or mail) or a terminal's prompt, as the
        // AOSP keyboard offers none there either
        this._none = ['DIGITS', 'NUMBER', 'PHONE', 'URL', 'EMAIL', 'PASSWORD', 'PIN', 'TERMINAL', 'DATE', 'TIME',
            'DATETIME'].map(k => purposes[k]).filter(v => v !== undefined);
        this._words = {locale: null, lexicon: null, learnt: null, loadId: 0, saveId: 0, generation: 0};
        this._updateId = 0;
        // what the strip was worked out for: {typed, previous, before}
        this._suggestion = null;
        // a picked word, until the next text shows whether a mark followed its space
        this._picked = null;
        this._ids = [
            [this._im, this._im.connect('surrounding-text-set', () => this._soon())],
            [this._im, this._im.connect('notify::content-purpose', () => this._soon())],
            [this._im, this._im.connect('notify::content-hints', () => this._soon())],
        ];
        if (this._sources)
            this._ids.push([this._sources, this._sources.connect('current-source-changed', () => this._soon())]);
        if (this._settings)
            this._ids.push([this._settings, this._settings.connect(`changed::${KEY}`, () => this._soon())]);
        this._soon();
    }

    destroy() {
        for (const [object, id] of this._ids.splice(0))
            object.disconnect(id);
        if (this._updateId)
            GLib.source_remove(this._updateId);
        this._updateId = 0;
        this._saveLearnt();
        if (this._words.loadId)
            GLib.source_remove(this._words.loadId);
        this._words.loadId = 0;
        this._words.generation++;
        this._suggestion = null;
        this._picked = null;
        this._hide();
    }

    // once the events now pending are handled: the field reports its text after each key
    _soon() {
        if (this._updateId || !this._ids.length)
            return;
        this._updateId = GLib.idle_add(GLib.PRIORITY_DEFAULT_IDLE, () => {
            this._updateId = 0;
            this.update();
            return GLib.SOURCE_REMOVE;
        });
    }

    _fieldOn() {
        const hints = this._im.content_hints ?? 0;
        return !this._none.includes(this._im.content_purpose) &&
            !(hints & (this._hints.HIDDEN_TEXT | this._hints.SENSITIVE_DATA)) && !!this._im.currentFocus;
    }

    // GNOME's strip fills its three places from the middle one, then the left, then the right
    _show(words) {
        // filled again each time, not only on a change: GNOME's keyboard may have been made anew since (a monitor change)
        this._keyboard.resetSuggestions();
        for (const word of words)
            this._keyboard.addSuggestion(word, () => this._pick(word));
        this._keyboard.setSuggestionsVisible(true);
    }

    _hide() {
        this._keyboard.resetSuggestions();
        this._keyboard.setSuggestionsVisible(false);
    }

    // The words for the strip, from the field's text before the cursor: the word being typed completed or corrected, or
    // between words the next one. None in the middle of a word or with text selected, nor where the field does not tell
    // its text.
    update() {
        const source = this._sources?.currentSource;
        // an IBus engine (not an XKB layout) fills the strip itself
        if (source && source.type !== 'xkb')
            return;
        const previousBefore = this._suggestion;
        this._suggestion = null;
        if (this._settings && !this._settings.get_boolean(KEY)) {
            this._picked = null;
            this._hide();
            return;
        }
        const [text, cursor, anchor] = this._im.getSurroundingText();
        if (!this._fieldOn() || typeof text !== 'string' || cursor === null || cursor === undefined) {
            this._picked = null;
            this._hide();
            return;
        }
        if (typeof text === 'string' && (anchor ?? cursor) !== cursor) {
            this._picked = null;
            this._show([]);
            return;
        }
        const before = GLib.utf8_substring(text, 0, cursor);
        const after = GLib.utf8_substring(text, cursor, -1);
        if (this._takeMarkBeforeSpace(before))
            return;
        this._learnEnded(previousBefore, before);
        if (LETTER.test(after)) {
            this._show([]);
            return;
        }
        const {wordsBefore, atSentenceStart, placeInStrip} = this._suggest;
        const words = this._wordsFor(localeFor(source?.xkbId ?? source?.id, this._languageNames, this._listed));
        const [typed, previous] = wordsBefore(before);
        const start = !previous && atSentenceStart(before.slice(0, before.length - typed.length));
        const capitalise = !typed && start && !!((this._im.content_hints ?? 0) & this._hints.AUTO_CAPITALIZATION);
        const found = this._suggest.suggest(words.lexicon, words.learnt, typed, previous, 3, capitalise, {start});
        this._suggestion = {typed, previous, before};
        // [left, middle, right] -> the order GNOME's strip is filled in
        const [left, middle, right] = placeInStrip(found);
        this._show([middle, left, right].filter(w => w !== null));
    }

    // A suggestion picked: it takes the place of the word being typed, and a space follows (taken back if the next
    // text is a full stop or a comma, which then goes before it)
    _pick(word) {
        const s = this._suggestion;
        if (!s)
            return;
        const n = [...s.typed].length;
        if (n > 0)
            this._im.delete_surrounding(-n, n);
        this._learn(s.previous, word);
        this._picked = word;
        this._im.commit(`${word} `);
    }

    // The mark typed after a picked word's space goes before that space. Where the text shows it: true, with the text
    // put right (the field then reports it again)
    _takeMarkBeforeSpace(before) {
        const word = this._picked;
        if (word === null)
            return false;
        if (before.endsWith(`${word} `))
            return false;
        this._picked = null;
        const mark = before.slice(-1);
        if (!SPACE_SWALLOWERS.test(mark) || !before.slice(0, -1).endsWith(`${word} `))
            return false;
        this._im.delete_surrounding(-2, 2);
        this._im.commit(`${mark} `);
        return true;
    }

    // a space or a mark typed right after a word makes it a word this user types
    _learnEnded(was, before) {
        if (!was?.typed || before.length !== was.before.length + 1 || !before.startsWith(was.before))
            return;
        if (SEPARATORS.test(before.slice(-1)))
            this._learn(was.previous, was.typed);
    }

    _learn(previous, word) {
        const words = this._words;
        if (!words.learnt)
            return;
        // a word capitalised only for starting a sentence is learnt as the list has it
        const lower = word.toLowerCase();
        if (word === lower.charAt(0).toUpperCase() + lower.slice(1) && words.lexicon?.freqOf.has(lower))
            word = lower;
        words.learnt.add(previous, word);
        words.learnt.dirty = true;
        if (!words.saveId) {
            words.saveId = GLib.timeout_add(GLib.PRIORITY_LOW, LEARNT_SAVE_MS, () => {
                words.saveId = 0;
                this._saveLearnt();
                return GLib.SOURCE_REMOVE;
            });
        }
    }

    _learntPath(locale) {
        return GLib.build_filenamev([this._learntDir, `learnt-${locale}.json`]);
    }

    _saveLearnt() {
        const words = this._words;
        if (words.saveId) {
            GLib.source_remove(words.saveId);
            words.saveId = 0;
        }
        if (!words.learnt?.dirty)
            return;
        words.learnt.dirty = false;
        try {
            GLib.mkdir_with_parents(this._learntDir, 0o700);
            GLib.file_set_contents(this._learntPath(words.locale), new TextEncoder().encode(JSON.stringify(words.learnt)));
        } catch (e) {
            console.error(`Atoll: the learnt words were not saved: ${e}`);
        }
    }

    _readLearnt(locale) {
        try {
            const [ok, bytes] = GLib.file_get_contents(this._learntPath(locale));
            if (ok)
                return new this._suggest.Learnt(JSON.parse(new TextDecoder().decode(bytes)));
        } catch {
            // none yet
        }
        return new this._suggest.Learnt(null);
    }

    // The words of @locale's language: {lexicon (null while it loads, or where the language has no list), learnt}, the
    // list read in slices off the main loop's idle time; the strip is worked out again once it is in
    _wordsFor(locale) {
        const words = this._words;
        if (words.locale !== locale) {
            this._saveLearnt();
            if (words.loadId)
                GLib.source_remove(words.loadId);
            words.generation++;
            Object.assign(words, {locale, lexicon: null, learnt: this._readLearnt(locale), loadId: 0});
            if (this._listed.includes(locale))
                this._loadLexicon(locale, words.generation);
        }
        return words;
    }

    _loadLexicon(locale, generation) {
        const words = this._words;
        const file = Gio.File.new_for_path(GLib.build_filenamev([this._wordsDir, `${locale}.txt.gz`]));
        file.load_contents_async(null, (_f, result) => {
            if (generation !== words.generation)
                return;
            let lines;
            try {
                const [, bytes] = file.load_contents_finish(result);
                const gz = Gio.ConverterInputStream.new(Gio.MemoryInputStream.new_from_bytes(new GLib.Bytes(bytes)),
                    Gio.ZlibDecompressor.new(Gio.ZlibCompressorFormat.GZIP));
                const out = Gio.MemoryOutputStream.new_resizable();
                out.splice(gz, Gio.OutputStreamSpliceFlags.CLOSE_SOURCE | Gio.OutputStreamSpliceFlags.CLOSE_TARGET, null);
                lines = new TextDecoder().decode(out.steal_as_bytes().toArray()).split('\n');
            } catch (e) {
                console.error(`Atoll: no words for ${locale}: ${e}`);
                return;
            }
            const lexicon = new this._suggest.Lexicon();
            let at = 0;
            words.loadId = GLib.idle_add(GLib.PRIORITY_LOW, () => {
                if (generation !== words.generation)
                    return GLib.SOURCE_REMOVE;
                const to = Math.min(lines.length, at + WORDS_SLICE);
                lexicon.add(lines, at, to);
                at = to;
                if (at < lines.length)
                    return GLib.SOURCE_CONTINUE;
                words.loadId = 0;
                words.lexicon = lexicon.done();
                this._soon();
                return GLib.SOURCE_REMOVE;
            });
        });
    }
}
