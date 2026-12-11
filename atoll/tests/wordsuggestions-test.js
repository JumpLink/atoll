// wordsuggestions.sh's test: shell-atoll/wordsuggestions.js on gjs alone, with VibeOS's real keyboard/suggest.js and word
// lists, and stand-ins for the shell's input method, keyboard (the strip) and input source manager.
//   A  language: the XKB layout's, if it is a known one; else the session's language, else English
//   B  typing "hel" fills the strip (middle button first, as GNOME's strip is filled), the best word in the middle
//   C  a tap deletes the typed word, commits the word and a space, and learns it; the words are saved per locale
//   D  a mark typed after the picked word's space goes before it ("word, ")
//   E  fields that get none: password, PIN, number, URL, e-mail, terminal, hidden text, sensitive data, no focus
//   F  between words the strip offers the next word; text selected or the cursor inside a word: nothing offered
//   G  an IBus engine's input source: the strip is left to the engine
//   H  destroy() clears the strip and lets go of the signals
import GLib from 'gi://GLib';

import {WordSuggestions, localeFor, listedLocales} from '../shell-atoll/wordsuggestions.js';

const DIR = GLib.path_get_dirname(GLib.filename_from_uri(import.meta.url)[0]);
const VIBEOS = GLib.build_filenamev([DIR, '..', '..', 'extension']);
const suggest = await import(`file://${VIBEOS}/keyboard/suggest.js`);
const wordsDir = `${VIBEOS}/keyboard/words`;

let failures = 0;
function check(name, ok, detail = '') {
    console.log(`TEST ${ok ? 'PASS' : 'FAIL'} ${name} ${detail}`);
    if (!ok)
        failures++;
}

const PURPOSES = {NORMAL: 0, ALPHA: 1, DIGITS: 2, NUMBER: 3, PHONE: 4, URL: 5, EMAIL: 6, NAME: 7, PASSWORD: 8, PIN: 9,
    TERMINAL: 10};
const HINTS = {AUTO_CAPITALIZATION: 1 << 3, HIDDEN_TEXT: 1 << 6, SENSITIVE_DATA: 1 << 7};

class FakeSignals {
    constructor() {
        this.handlers = new Map();
        this.next = 1;
    }

    connect(name, fn) {
        this.handlers.set(this.next, [name, fn]);
        return this.next++;
    }

    disconnect(id) {
        this.handlers.delete(id);
    }

    emit(name) {
        for (const [n, fn] of [...this.handlers.values()]) {
            if (n === name)
                fn();
        }
    }
}

class FakeInputMethod extends FakeSignals {
    constructor() {
        super();
        this.currentFocus = {};
        this.content_purpose = PURPOSES.NORMAL;
        this.content_hints = 0;
        this.text = '';
        this.cursor = 0;
        this.anchor = 0;
        this.calls = [];
    }

    // the field's text, cursor at its end unless told
    type(text, cursor = null) {
        this.text = text;
        this.cursor = cursor ?? [...text].length;
        this.anchor = this.cursor;
    }

    getSurroundingText() {
        return [this.text, this.cursor, this.anchor];
    }

    // what the field does with the calls: its text follows
    delete_surrounding(offset, n) {
        this.calls.push(['delete', offset, n]);
        const chars = [...this.text];
        chars.splice(this.cursor + offset, n);
        this.cursor += offset;
        this.anchor = this.cursor;
        this.text = chars.join('');
    }

    commit(str) {
        this.calls.push(['commit', str]);
        const chars = [...this.text];
        chars.splice(this.cursor, 0, ...str);
        this.cursor += [...str].length;
        this.anchor = this.cursor;
        this.text = chars.join('');
    }
}

class FakeKeyboard {
    constructor() {
        this.buttons = [];
        this.visible = false;
    }

    resetSuggestions() {
        this.buttons = [];
    }

    addSuggestion(text, callback) {
        if (this.buttons.length === 3)
            throw new Error('Tried to add more than 3 buttons');
        this.buttons.push({text, callback});
    }

    setSuggestionsVisible(v) {
        this.visible = v;
    }

    get words() {
        return this.buttons.map(b => b.text);
    }
}

const context = GLib.MainContext.default();
function until(cond, ms = 20000) {
    const end = GLib.get_monotonic_time() + ms * 1000;
    while (!cond() && GLib.get_monotonic_time() < end)
        context.iteration(false);
    return cond();
}

const dataDir = GLib.dir_make_tmp('wordsuggestions-XXXXXX');
function make(sourceId = 'us', type = 'xkb') {
    const im = new FakeInputMethod();
    const keyboard = new FakeKeyboard();
    const sources = new FakeSignals();
    sources.currentSource = {type, id: sourceId, xkbId: type === 'xkb' ? sourceId : undefined};
    const part = new WordSuggestions({suggest, wordsDir, learntDir: `${dataDir}/learnt`, inputMethod: im, keyboard,
        inputSources: sources, purposes: PURPOSES, hints: HINTS, languageNames: ['de_DE.UTF-8', 'de_DE', 'de', 'C']});
    return {part, im, keyboard, sources};
}
// the list is read in slices: until the strip has what the list gives
function settle(t, cond) {
    t.part.update();
    return until(() => (t.part.update(), cond()));
}

// ---- A ----
const listed = listedLocales(wordsDir);
check('A the lists are found', listed.includes('de') && listed.includes('en_US'), listed.join(' '));
check('A us -> en_US', localeFor('us', ['de_DE.UTF-8', 'de'], listed) === 'en_US');
check('A de+nodeadkeys -> de', localeFor('de+nodeadkeys', ['en_US.UTF-8'], listed) === 'de');
check('A an unknown layout falls back to the session language', localeFor('xx', ['de_AT.UTF-8', 'de_AT', 'de'], listed) === 'de');
check('A en_AU takes an English list', localeFor(undefined, ['en_AU.UTF-8', 'en'], listed).startsWith('en_'));
check('A a layout without a list keeps its language (the user\'s words only)', localeFor('pl', ['de_DE.UTF-8', 'de'], listed) === 'pl');
check('A nothing known -> en_US', localeFor(undefined, ['C'], listed) === 'en_US');

// ---- B, C ----
let t = make('us');
t.im.type('I want to hel');
check('B the strip fills from the typed word', await settle(t, () => t.keyboard.buttons.length > 0), t.keyboard.words.join('|'));
check('B visible', t.keyboard.visible);
const [best, ...others] = t.keyboard.words;
check('B up to three words', t.keyboard.words.length >= 1 && t.keyboard.words.length <= 3, t.keyboard.words.join('|'));
check('B they complete the typed word', t.keyboard.words.every(w => suggest.fold(w).startsWith('hel')), t.keyboard.words.join('|'));
check('B the best word is in the middle (first added)', best === suggest.placeInStrip(suggest.suggest(t.part._words.lexicon,
    t.part._words.learnt, 'hel', 'to', 3, false, {start: false}))[1]);
t.keyboard.buttons[0].callback();
check('C a tap deletes the typed word and commits the word and a space',
    JSON.stringify(t.im.calls) === JSON.stringify([['delete', -3, 3], ['commit', `${best} `]]), JSON.stringify(t.im.calls));
check('C the field has the word', t.im.text === `I want to ${best} `, t.im.text);
check('C the word is learnt', t.part._words.learnt.words.get(best) === 1);

// ---- D ----
t.im.calls.length = 0;
t.im.type(`I want to ${best} ,`);
t.part.update();
check('D a comma after the picked word goes before its space',
    JSON.stringify(t.im.calls) === JSON.stringify([['delete', -2, 2], ['commit', ', ']]) , JSON.stringify(t.im.calls));
check('D the field has "word, "', t.im.text === `I want to ${best}, `, t.im.text);

// ---- C: saved per locale ----
t.part.destroy();
const saved = GLib.build_filenamev([dataDir, 'learnt', 'learnt-en_US.json']);
check('C the learnt words are saved for the locale on destroy', GLib.file_test(saved, GLib.FileTest.EXISTS));
const json = GLib.file_test(saved, GLib.FileTest.EXISTS) ? new TextDecoder().decode(GLib.file_get_contents(saved)[1]) : '';
check('C and hold the word', json.includes(`"${best}"`), json.slice(0, 80));

// ---- E ----
t = make('us');
await settle(t, () => t.part._words.lexicon);
for (const [name, purpose, hints, focus] of [
    ['password', 'PASSWORD', 0, true], ['PIN', 'PIN', 0, true], ['number', 'NUMBER', 0, true], ['URL', 'URL', 0, true],
    ['e-mail', 'EMAIL', 0, true], ['terminal', 'TERMINAL', 0, true], ['hidden text', 'NORMAL', HINTS.HIDDEN_TEXT, true],
    ['sensitive data', 'NORMAL', HINTS.SENSITIVE_DATA, true], ['no focus', 'NORMAL', 0, false],
]) {
    t.im.content_purpose = PURPOSES[purpose];
    t.im.content_hints = hints;
    t.im.currentFocus = focus ? {} : null;
    t.im.type('hel');
    t.part.update();
    check(`E ${name}: no words, strip hidden`, t.keyboard.buttons.length === 0 && !t.keyboard.visible,
        `${t.keyboard.words.join('|')} visible=${t.keyboard.visible}`);
}
t.im.content_purpose = PURPOSES.NORMAL;
t.im.content_hints = 0;
t.im.currentFocus = {};
t.im.type('hel');
t.part.update();
check('E a plain field gets them again', t.keyboard.buttons.length > 0 && t.keyboard.visible);
t.im.text = null;
t.im.cursor = null;
t.part.update();
check('E a field that tells no text: hidden', t.keyboard.buttons.length === 0 && !t.keyboard.visible);

// ---- F ----
t = make('de');
t.im.type('Ich bin ');
check('F between words the next words are offered', await settle(t, () => t.keyboard.buttons.length > 0), t.keyboard.words.join('|'));
check('F de list in use', t.part._words.locale === 'de', t.part._words.locale);
t.im.type('hello', 2);
t.part.update();
check('F the cursor inside a word: none, strip still shown', t.keyboard.buttons.length === 0 && t.keyboard.visible);
t.im.type('hello');
t.im.anchor = 1;
t.part.update();
check('F text selected: none', t.keyboard.buttons.length === 0);
t.part.destroy();

// ---- G ----
t = make('anthy', 'ibus');
t.keyboard.addSuggestion('engine', () => {});
t.im.type('hel');
t.part.update();
check('G an IBus engine keeps the strip', t.keyboard.words.join('|') === 'engine');
t.part.destroy();

// ---- H ----
t = make('us');
await settle(t, () => t.part._words.lexicon);
t.im.type('hel');
t.part.update();
const shown = t.keyboard.buttons.length > 0;
t.part.destroy();
check('H destroy clears and hides the strip', shown && t.keyboard.buttons.length === 0 && !t.keyboard.visible);
check('H and disconnects', t.im.handlers.size === 0 && t.sources.handlers.size === 0);

// ---- I ----
{
    const settings = new FakeSignals();
    settings.value = true;
    settings.get_boolean = () => settings.value;
    const im = new FakeInputMethod();
    const keyboard = new FakeKeyboard();
    const part = new WordSuggestions({suggest, wordsDir, learntDir: `${dataDir}/learnt`, inputMethod: im, keyboard,
        purposes: PURPOSES, hints: HINTS, languageNames: ['en_US'], settings});
    im.type('hel');
    check('I key on: words', await settle({part, im, keyboard}, () => keyboard.buttons.length > 0), keyboard.words.join('|'));
    settings.value = false;
    settings.emit('changed::word-suggestions');
    check('I key off live: strip cleared and hidden', await settle({part, im, keyboard}, () => keyboard.buttons.length === 0 && !keyboard.visible));
    im.type('help');
    part.update();
    check('I key off: nothing for new text', keyboard.buttons.length === 0 && !keyboard.visible);
    part.destroy();
    check('I destroy disconnects the key', settings.handlers.size === 0);
}

GLib.spawn_command_line_sync(`rm -rf ${dataDir}`);
console.log(failures === 0 ? 'TEST ALL PASSED' : `TEST ${failures} FAILED`);
imports.system.exit(failures === 0 ? 0 : 1);
