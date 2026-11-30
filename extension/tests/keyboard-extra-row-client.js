// keyboard-extra-row.js's window: a terminal's field (a GtkEntry whose input purpose is TERMINAL, as VTE's is) and a
// plain one. Run as `gjs -m keyboard-extra-row-client.js APP_ID`. Says "client up" once its window is shown, "field
// terminal|plain has the focus", "key NAME MODS" for each key pressed in the window but a modifier's own (MODS: ctrl,
// alt, shift joined by +, or -; the window keeps every key) and "text NAME TEXT" whenever a field's text changes.
// Driven by lines on stdin: focus-terminal, focus-plain, unfocus, clear, quit.
import Gdk from 'gi://Gdk?version=4.0';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Gtk from 'gi://Gtk?version=4.0';
import System from 'system';

const app = new Gtk.Application({application_id: System.programArgs[0] ?? 'test.vibeos.KeyboardRow'});

app.connect('activate', () => {
    const win = new Gtk.ApplicationWindow({application: app, title: 'keyboard-extra-row'});
    const box = new Gtk.Box({orientation: Gtk.Orientation.VERTICAL, margin_top: 24, margin_bottom: 24,
        margin_start: 24, margin_end: 24, spacing: 12});
    const terminal = new Gtk.Entry({placeholder_text: 'terminal', input_purpose: Gtk.InputPurpose.TERMINAL});
    const plain = new Gtk.Entry({placeholder_text: 'plain'});
    const page = new Gtk.Button({label: 'content', vexpand: true, focusable: true});
    box.append(terminal);
    box.append(plain);
    box.append(page);
    win.set_child(box);
    const fields = {terminal, plain};
    for (const [name, entry] of Object.entries(fields)) {
        // (the entry's text has the focus, not the entry: the controller hears it come into either)
        const focus = new Gtk.EventControllerFocus();
        focus.connect('enter', () => print(`field ${name} has the focus`));
        entry.add_controller(focus);
        entry.connect('changed', () => print(`text ${name} ${JSON.stringify(entry.text)}`));
    }
    // every key the window is sent, before the fields take it
    const keys = new Gtk.EventControllerKey({propagation_phase: Gtk.PropagationPhase.CAPTURE});
    keys.connect('key-pressed', (_c, keyval, _code, state) => {
        const name = Gdk.keyval_name(keyval);
        // (a modifier's own press, as a key sent with it is pressed first, is not a key of its own here)
        if (/^(Control|Alt|Shift|Meta|Super)_[LR]$|^ISO_Level3_Shift$/.test(name))
            return Gdk.EVENT_PROPAGATE;
        const mods = [[Gdk.ModifierType.CONTROL_MASK, 'ctrl'], [Gdk.ModifierType.ALT_MASK, 'alt'],
            [Gdk.ModifierType.SHIFT_MASK, 'shift']].filter(([m]) => state & m).map(([, n]) => n);
        print(`key ${name} ${mods.join('+') || '-'}`);
        // seen here and nothing more: the field keeps its text and the focus (Tab would move it on); what is typed
        // comes as the input method's text, not as keys
        return Gdk.EVENT_STOP;
    });
    win.add_controller(keys);
    win.maximize();
    win.present();
    page.grab_focus();
    print('client up');

    const input = new Gio.DataInputStream({base_stream: new Gio.UnixInputStream({fd: 0})});
    const read = () => input.read_line_async(GLib.PRIORITY_DEFAULT, null, (stream, res) => {
        const [line] = stream.read_line_finish_utf8(res);
        const command = line?.trim();
        if (command === 'focus-terminal' || command === 'focus-plain') {
            fields[command.slice(6)].grab_focus();
        } else if (command === 'unfocus') {
            page.grab_focus();
        } else if (command === 'clear') {
            terminal.text = '';
            plain.text = '';
        } else {
            app.quit();
            return;
        }
        read();
    });
    read();
});

app.run([]);
