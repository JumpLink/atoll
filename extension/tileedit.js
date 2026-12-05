// A phone's quick settings edit mode (the pencil in the quick settings' footer, upright and sideways): the tiles shown,
// in order, the first LARGE large (tileorder.js), and under them the tiles available to add. A long press lifts a tile
// and a drag moves it: the others make room where it would go, with a tick at each new place (the owner's strength,
// haptics.js DOT_TICK); let go among the available tiles it is removed, and an available one dragged up is added. The
// － and ＋ on each tile do the same with a tap. Each change is saved at once (vibeos.Shell's qs-tiles); Reset goes back
// to the default tiles, Done leaves. Upright the page has the screen under the status bar's line, sideways the quick
// settings' column; it turns with the phone. A tile that is not there now (Ethernet without an adapter) is not shown
// and keeps its place.
import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Pango from 'gi://Pango';
import St from 'gi://St';

import {DOT_TICK, vibrateRaw} from './haptics.js';
import {Canvas, VectorIcon} from './icons.js';
import {_, pgettext} from './l10n.js';
import {animate, Animator, clamp, FAST_OUT_SLOW_IN, lerp} from './motion.js';
import {Color, cogl, font, fontName, rgba, setSource, SurfaceEffect, themed} from './palette.js';
import {SpongyList} from './spongy.js';
import {arrangement, editGeometry, HINT_ROW, NAME_GAP, placeTiles, previewOrder, SECTION_LINE,
    SECTION_ROW} from './tilegrid.js';
import {placeAt, remove} from './tileorder.js';
import {px, SCALE, screenPixels} from './units.js';

// screen px
const DP = 3;
const BUTTON_H = 40 * DP;
const BUTTON_PAD = 20 * DP;             // a button's words this far in from its ends
const BUTTON_GAP = 8 * DP;
const BADGE = 22 * DP;                  // the － or ＋: a circle...
const BADGE_INSET = 14 * DP;            // ... its centre this far in from the tile's top and end
const BADGE_TOUCH = 48 * DP;            // ... and the square that takes its tap
const LIFT_SCALE = 1.08;                // a lifted tile
const LIFT_OPACITY = 0.9;
const MOVE_MS = 200;                    // the tiles to their new places
const FADE_MS = 200;                    // the page in and out

const TITLE_FONT = font(22, 600);
const HINT_FONT = font(14, 500);
const SECTION_FONT = font(14, 600);
const BUTTON_FONT = font(14, 600);
const NAME_FONT = font(12, 500);
const LABEL_FONT = font(14, 600);

// the finger of a touch @event (its slot: each get_event_sequence() is a new wrapper, never === the last one), null
// for the pointer's
function slotOf(event) {
    return event?.get_event_sequence()?.get_slot() ?? null;
}

function textButton(text, primary) {
    const button = new St.Button({reactive: true, can_focus: true, button_mask: St.ButtonMask.PRIMARY,
        accessible_name: text, height: px(BUTTON_H)});
    const box = new St.Widget({layout_manager: new Clutter.BinLayout()});
    const label = new Clutter.Text({font_name: fontName(BUTTON_FONT), text,
        x_align: Clutter.ActorAlign.CENTER, y_align: Clutter.ActorAlign.CENTER});
    box.add_child(label);
    button.set_child(box);
    themed(button, () => {
        label.color = cogl(primary ? Color.onPrimary : Color.onSurface);
        button.style = `background-color: ${primary ? rgba(Color.primary) : rgba(...SurfaceEffect[1])}; ` +
            `border-radius: ${px(BUTTON_H / 3).toFixed(2)}px;`;
    });
    button.fit = () => {
        const [, w] = label.get_preferred_width(-1);
        button.width = w + px(2 * BUTTON_PAD);
    };
    return button;
}

// a tile as the edit mode shows it: its icon and name, large with them side by side, small with the name under it, and
// its － or ＋
const EditTile = GObject.registerClass(
class EditTile extends St.Widget {
    constructor(spec, state, look, onBadge) {
        super({reactive: true});
        this.id = spec.id;
        this._spec = spec;
        this._state = state;
        this._look = look;
        this._kind = null;
        this._w = this._h = 0;
        this.tileName = _(spec.label);

        this._bg = new St.Widget();
        this.add_child(this._bg);
        this._target = new St.Widget();
        this.add_child(this._target);
        this._icon = new VectorIcon(spec.icon(state), px(look.icon), Color.onSurface);
        this.add_child(this._icon);
        this._label = new Clutter.Text({font_name: fontName(LABEL_FONT), text: this.tileName,
            ellipsize: Pango.EllipsizeMode.END});
        this.add_child(this._label);
        this._nameText = new Clutter.Text({font_name: fontName(NAME_FONT), text: this.tileName,
            line_alignment: Pango.Alignment.CENTER, line_wrap: true, line_wrap_mode: Pango.WrapMode.WORD_CHAR,
            ellipsize: Pango.EllipsizeMode.END});
        this.add_child(this._nameText);

        this._badge = new St.Button({reactive: true, can_focus: true, button_mask: St.ButtonMask.PRIMARY,
            width: px(BADGE_TOUCH), height: px(BADGE_TOUCH)});
        this._badgeAdd = false;
        this._badgeCanvas = new Canvas({width: px(BADGE_TOUCH), height: px(BADGE_TOUCH)});
        this._badgeCanvas.draw = cr => {
            screenPixels(cr);
            const c = BADGE_TOUCH / 2, r = BADGE / 2, arm = BADGE * 0.27, line = 2.5 * DP;
            cr.arc(c, c, r, 0, 2 * Math.PI);
            setSource(cr, this._badgeAdd ? Color.primary : Color.onSurfaceVariant);
            cr.fill();
            cr.rectangle(c - arm, c - line / 2, 2 * arm, line);
            if (this._badgeAdd)
                cr.rectangle(c - line / 2, c - arm, line, 2 * arm);
            setSource(cr, this._badgeAdd ? Color.onPrimary : Color.surface);
            cr.fill();
        };
        this._badge.set_child(this._badgeCanvas);
        this._badge.connect('clicked', () => onBadge(this));
        this.add_child(this._badge);

        themed(this, () => this._style(), false);
        state.connectObject('changed', () => {
            this._icon.name = spec.icon(state);
        }, this);
    }

    get kind() {
        return this._kind;
    }

    // @kind: 'large', 'small' (shown) or 'available'; @w, @h the tile's size; @nameW the room for a small one's name;
    // @round: a small one as the sideways toggles are, its corners a third of its height
    setLook(kind, w, h, nameW, round) {
        if (kind === this._kind && w === this._w && h === this._h && nameW === this._nameW && round === this._round)
            return;
        this._round = round;
        this._kind = kind;
        this._w = w;
        this._h = h;
        this._nameW = nameW;
        const look = this._look, large = kind === 'large';
        this._bg.set_size(px(w), px(h));
        this._target.visible = large;
        this._label.visible = large;
        this._nameText.visible = !large;
        if (large) {
            const cy = h / 2;
            this._target.set_size(px(look.target), px(look.target));
            this._target.set_position(px(look.targetInset), px(cy - look.target / 2));
            this._icon.set_size(px(look.largeIcon), px(look.largeIcon));
            this._icon.set_position(px(look.largeIconCX - look.largeIcon / 2), px(cy - look.largeIcon / 2));
            this._label.line_wrap = false;
            this._label.width = px(Math.max(w - look.textX - look.textEnd - BADGE_TOUCH / 2, 0));
            const [, labelH] = this._label.get_preferred_height(-1);
            this._label.set_position(px(look.textX), px(cy) - labelH / 2);
        } else {
            const icon = Math.min(look.icon, h * 0.5);
            this._icon.set_size(px(icon), px(icon));
            this._icon.set_position(px((w - icon) / 2), px((h - icon) / 2));
            this._nameText.width = px(nameW);
            this._nameText.x = px((w - nameW) / 2);
            this._nameText.y = px(h + NAME_GAP);
        }
        this._badgeAdd = kind === 'available';
        this._badge.accessible_name = (this._badgeAdd
            /* TRANSLATORS: the quick settings' edit mode: the button that adds a tile; %s is its name */
            ? _('Add %s')
            /* TRANSLATORS: the quick settings' edit mode: the button that removes a tile; %s is its name */
            : _('Remove %s')).replace('%s', this.tileName);
        this._badge.set_position(px(w - BADGE_INSET - BADGE_TOUCH / 2), px(BADGE_INSET - BADGE_TOUCH / 2));
        this._badgeCanvas.queue_repaint();
        this._style();
    }

    _style() {
        const look = this._look;
        const round = this._kind !== 'large' && this._round;
        const radius = round ? this._h / 3 : look.radius;
        const fill = round ? look.toggle : look.tile;
        this._bg.style = `background-color: ${rgba(...fill)}; border-radius: ${px(radius).toFixed(2)}px;`;
        this._target.style = `background-color: ${rgba(...look.toggle)}; ` +
            `border-radius: ${px(look.targetRadius).toFixed(2)}px;`;
        this._icon.setColor(Color.onSurface);
        this._label.color = cogl(Color.onSurface);
        this._nameText.color = cogl(Color.onSurfaceVariant);
        this._badgeCanvas.queue_repaint();
    }
});

export const TileEditPage = GObject.registerClass(
class TileEditPage extends St.Widget {
    // @specs: the phone's tiles' specs (qs.js), each {id, label, icon(state), present?(state)}; @order the setting
    // (tileorder.js TileOrder); @look the tiles' sizes and colours (qs.js); @onDone: Done tapped
    constructor({specs, state, order, look, onDone}) {
        super({reactive: true, visible: false, opacity: 0});
        this._specs = specs;
        this._state = state;
        this._order = order;
        this._look = look;
        this._known = specs.map(spec => spec.id);
        this._shown = order.get().shown;
        this._g = null;
        this._scroll = 0;
        this._list = new SpongyList();
        this._scrollAnim = null;
        this._moveAnim = null;
        this._drag = null;
        this._open = false;

        // what scrolls: the hint, the tiles and the available ones' heading
        this._content = new St.Widget();
        this.add_child(this._content);
        // on up to two lines
        const wrapped = {line_wrap: true, line_wrap_mode: Pango.WrapMode.WORD_CHAR, ellipsize: Pango.EllipsizeMode.END};
        this._hint = new Clutter.Text({font_name: fontName(HINT_FONT), text: _('Hold and drag to rearrange tiles'),
            ...wrapped});
        this._content.add_child(this._hint);
        this._section = new Clutter.Text({font_name: fontName(SECTION_FONT), text: _('Hold and drag to add tiles'),
            ...wrapped});
        this._content.add_child(this._section);
        this._divider = new St.Widget();
        this._content.add_child(this._divider);

        this._tiles = new Map();
        for (const spec of specs) {
            const tile = new EditTile(spec, state, look, t => this._badgeTapped(t));
            const press = new Clutter.LongPressGesture({required_button: Clutter.BUTTON_PRIMARY});
            press.connect('recognize', g => this._lift(tile, g));
            tile.add_action(press);
            this._content.add_child(tile);
            this._tiles.set(spec.id, tile);
        }

        // the title's row stays where it is
        this._title = new Clutter.Text({font_name: fontName(TITLE_FONT), text: _('Edit tiles'),
            ellipsize: Pango.EllipsizeMode.END});
        this.add_child(this._title);
        /* TRANSLATORS: the quick settings' edit mode: the default tiles again */
        this._reset = textButton(pgettext('tiles', 'Reset'), false);
        this._reset.connect('clicked', () => this._order.reset());
        this.add_child(this._reset);
        /* TRANSLATORS: the quick settings' edit mode: leave it */
        this._done = textButton(pgettext('tiles', 'Done'), true);
        this._done.connect('clicked', () => onDone?.());
        this.add_child(this._done);

        // during a drag every move comes here (the grab's actor, as GNOME Shell's dnd.js has it)
        this._catcher = new Clutter.Actor({reactive: true, width: 0, height: 0});
        this._catcher.connect('event', (_a, event) => this._dragEvent(event));
        this.add_child(this._catcher);

        themed(this, () => this._style());
        order.connectChanged(({shown}) => {
            if (this._drag)
                return;
            this._shown = shown;
            this._relayout(true);
        });
        state.connectObject('changed', () => {
            if (this._presentKey() !== this._presentWas)
                this._relayout(true);
        }, this);
        this.connect('destroy', () => {
            this._endDrag(true);
            this._moveAnim?.stop();
            this._scrollAnim?.stop();
            this._fadeAnim?.stop();
        });
    }

    get isOpen() {
        return this._open;
    }

    _style() {
        this._title.color = cogl(Color.onSurface);
        this._hint.color = cogl(Color.onSurfaceVariant);
        this._section.color = cogl(Color.onSurface);
        this._divider.style = `background-color: ${rgba(Color.onSurface, 0.12)};`;
    }

    _present(id) {
        const spec = this._specs.find(s => s.id === id);
        return spec?.present?.(this._state) ?? true;
    }

    _presentKey() {
        return this._known.map(id => this._present(id)).join();
    }

    // the screen as it is now (shadelayout.js), the page laid out for it
    setLayout(layout) {
        this._layout = layout;
        this._g = editGeometry(layout, this._look);
        this.set_size(px(layout.width), px(layout.height));
        const g = this._g;
        this._content.set_size(px(layout.width), px(layout.height));
        // the title at the column's start, Done at its end and Reset before it
        this._reset.fit();
        this._done.fit();
        const end = px(g.left + g.width);
        this._done.set_position(end - this._done.width, px(g.titleCY - BUTTON_H / 2));
        this._reset.set_position(this._done.x - px(BUTTON_GAP) - this._reset.width, px(g.titleCY - BUTTON_H / 2));
        this._title.width = Math.max(this._reset.x - px(g.left) - px(BUTTON_GAP), 0);
        const [, titleH] = this._title.get_preferred_height(-1);
        this._title.set_position(px(g.left), px(g.titleCY) - titleH / 2);
        this._hint.visible = g.hint;
        this._hint.width = px(g.width);
        const [, hintH] = this._hint.get_preferred_height(this._hint.width);
        this._hint.set_position(px(g.left), px(g.top - HINT_ROW / 2) - hintH / 2);
        this._relayout(false);
    }

    // a small tile's name: two lines
    _nameH() {
        const probe = new Clutter.Text({font_name: fontName(NAME_FONT), text: 'Ag'});
        const [, h] = probe.get_preferred_height(-1);
        probe.destroy();
        return 2 * h * SCALE;
    }

    // the tiles shown and available now, with what a drag would do (@preview: {shown} instead of the saved order)
    _arrangement(shown = this._shown) {
        return arrangement(shown, this._known, id => this._present(id));
    }

    _relayout(animated) {
        if (!this._g)
            return;
        this._presentWas = this._presentKey();
        const shown = this._drag?.preview ?? this._shown;
        const {current, available} = this._arrangement(shown);
        this._nameHeight ??= this._nameH();
        const placed = placeTiles(this._g, current, available, this._nameHeight);
        this._placed = placed;
        const g = this._g;

        // the heading under a line, centred in the room over the available tiles
        this._section.width = px(g.width);
        const [, sectionH] = this._section.get_preferred_height(this._section.width);
        this._divider.set_size(px(g.width), Math.max(px(DP / 3), 1));
        this._divider.set_position(px(g.left), px(placed.sectionY + SECTION_LINE));
        this._section.set_position(px(g.left), px(placed.sectionY + (SECTION_LINE + SECTION_ROW) / 2) - sectionH / 2);

        const from = new Map(), to = new Map();
        for (const [id, tile] of this._tiles) {
            const p = placed.pos.get(id);
            tile.visible = !!p;
            if (!p)
                continue;
            // the lifted tile keeps its look under the finger until it is let go
            if (this._drag?.tile === tile)
                continue;
            tile.setLook(p.kind, p.w, p.h, g.cellW - g.gap / 2, g.smallRound);
            tile.set_size(px(p.w), px(p.h));
            // one shown for the first time starts where it goes
            to.set(tile, [px(p.x), px(p.y)]);
            from.set(tile, tile.placed ? [tile.x, tile.y] : to.get(tile));
            tile.placed = true;
        }
        this._moveAnim?.stop();
        this._moveAnim = null;
        const place = t => {
            for (const [tile, [x1, y1]] of to) {
                const [x0, y0] = from.get(tile);
                tile.set_position(lerp(x0, x1, t), lerp(y0, y1, t));
            }
        };
        if (animated && this.visible) {
            this._moveAnim = animate(this, {
                from: 0, to: 1, duration: MOVE_MS, interpolator: FAST_OUT_SLOW_IN,
                onUpdate: place,
                onDone: () => {
                    this._moveAnim = null;
                },
            });
        } else {
            place(1);
        }
        this._syncRange();
        this._scroll = this._list.offset = clamp(this._scroll, 0, this._maxScroll());
        this._showScroll(false);
    }

    // --- opening and closing

    open() {
        this._shown = this._order.get().shown;
        this._open = true;
        this._scroll = this._list.offset = 0;
        this.visible = true;
        this._relayout(false);
        this._fade(1);
    }

    close(animated = true) {
        this._open = false;
        this._endDrag(true);
        this.stopScroll();
        if (animated && this.visible)
            this._fade(0);
        else {
            this._fadeAnim?.stop();
            this.opacity = 0;
            this.visible = false;
        }
    }

    _fade(to) {
        this._fadeAnim?.stop();
        this._fadeAnim = animate(this, {
            from: this.opacity / 255, to, duration: FADE_MS,
            onUpdate: v => {
                this.opacity = Math.round(255 * v);
            },
            onDone: () => {
                this._fadeAnim = null;
                if (to === 0)
                    this.visible = false;
            },
        });
    }

    // the page down by @slide as the shade is pulled (sideways), at @alpha
    layoutFor({alpha, slide = 0}) {
        this.translation_y = px(slide);
        if (!this._fadeAnim && this._open)
            this.opacity = Math.round(255 * alpha);
    }

    // --- a tap on a tile's － or ＋

    _badgeTapped(tile) {
        if (this._drag)
            return;
        if (tile.kind === 'available')
            this._save(placeAt(this._shown, tile.id, Infinity, id => this._present(id)));
        else
            this._save(remove(this._shown, tile.id));
    }

    _save(shown) {
        this._shown = shown;
        this._relayout(true);
        this._order.set(shown);
    }

    // --- a long press lifts a tile, a drag moves it

    _lift(tile, gesture) {
        if (this._drag || !this._open)
            return;
        gesture.cancel_threshold = -1;
        const event = gesture.get_point_event(0);
        const [sx, sy] = event ? event.get_coords() : tile.get_transformed_position();
        const [, cx, cy] = this._content.transform_stage_point(sx, sy);
        this._moveAnim?.stop();
        this._moveAnim = null;
        this._drag = {
            tile, slot: slotOf(event),
            dx: cx - tile.x, dy: cy - tile.y,
            preview: [...this._shown], key: this._previewKey(this._shown, tile.kind === 'available'),
            fromAvailable: tile.kind === 'available',
        };
        this._content.set_child_above_sibling(tile, null);
        tile.set_pivot_point(0.5, 0.5);
        tile.ease?.({scale_x: LIFT_SCALE, scale_y: LIFT_SCALE, opacity: Math.round(255 * LIFT_OPACITY),
            duration: 150, mode: Clutter.AnimationMode.EASE_OUT_QUAD});
        this._grab = global.stage.grab(this._catcher);
        vibrateRaw(DOT_TICK);
    }

    _dragEvent(event) {
        const drag = this._drag;
        if (!drag)
            return Clutter.EVENT_PROPAGATE;
        const slot = slotOf(event);
        if (drag.slot !== null && slot !== null && slot !== drag.slot)
            return Clutter.EVENT_STOP;
        switch (event.type()) {
        case Clutter.EventType.MOTION:
        case Clutter.EventType.TOUCH_UPDATE: {
            const [sx, sy] = event.get_coords();
            this._dragTo(sx, sy);
            return Clutter.EVENT_STOP;
        }
        case Clutter.EventType.BUTTON_RELEASE:
        case Clutter.EventType.TOUCH_END:
            this._endDrag(false);
            return Clutter.EVENT_STOP;
        case Clutter.EventType.TOUCH_CANCEL:
            this._endDrag(true);
            return Clutter.EVENT_STOP;
        default:
            return Clutter.EVENT_STOP;
        }
    }

    // the finger at stage (@sx, @sy): the tile under it, and the order it would make
    _dragTo(sx, sy) {
        const drag = this._drag;
        const [, cx, cy] = this._content.transform_stage_point(sx, sy);
        drag.tile.set_position(cx - drag.dx, cy - drag.dy);
        const preview = this.previewFor(drag.tile.id, (cx - drag.dx) * SCALE + drag.tile.width * SCALE / 2,
            (cy - drag.dy) * SCALE + drag.tile.height * SCALE / 2);
        const removing = !preview.includes(drag.tile.id);
        const key = this._previewKey(preview, removing);
        if (key === drag.key)
            return;
        drag.key = key;
        drag.preview = preview;
        vibrateRaw(DOT_TICK);
        this._relayout(true);
    }

    _previewKey(shown, removing) {
        return `${removing}:${shown.join()}`;
    }

    // the order a drop of tile @id with its centre at (@x, @y), screen px of the content, would make (tilegrid.js)
    previewFor(id, x, y) {
        return previewOrder({g: this._g, shown: this._shown, known: this._known, present: other => this._present(other),
            nameH: this._nameHeight}, id, x, y);
    }

    // let go (@cancelled: put back where it was)
    _endDrag(cancelled) {
        const drag = this._drag;
        if (!drag)
            return;
        this._drag = null;
        this._grab?.dismiss();
        this._grab = null;
        drag.tile.ease?.({scale_x: 1, scale_y: 1, opacity: 255, duration: 150,
            mode: Clutter.AnimationMode.EASE_OUT_QUAD});
        if (!drag.tile.ease) {
            drag.tile.set_scale(1, 1);
            drag.tile.opacity = 255;
        }
        if (cancelled || drag.preview.join() === this._shown.join())
            this._relayout(true);
        else
            this._save(drag.preview);
    }

    // --- scrolling: the shade hands its drags over while the page is open (QSPanel.canScroll)

    _maxScroll() {
        if (!this._placed)
            return 0;
        return Math.max(0, this._placed.end - this._g.end);
    }

    canScroll() {
        return this._open && !this._drag;
    }

    beginScroll() {
        this.stopScroll();
        this._syncRange();
        this._list.begin(0, this._scroll, this._now());
    }

    dragScroll(dy) {
        this._syncRange();
        this._list.move(dy, this._now());
        this._showScroll(true);
    }

    flingScroll(velocity) {
        this._syncRange();
        this._list.end(velocity, this._now());
        this._showScroll(true);
    }

    cancelScroll() {
        this._list.cancel(this._now());
        this._showScroll(true);
    }

    stopScroll() {
        this._scrollAnim?.stop();
        this._scrollAnim = null;
        this._list.fling = null;
        this._list.top.finish();
        this._list.bottom.finish();
        this._list.down_ = false;
    }

    _now() {
        return GLib.get_monotonic_time() / 1000;
    }

    _syncRange() {
        if (!this._g)
            return;
        this._list.setRange(Math.max(this._g.end - this._g.titleBottom, 1), this._maxScroll());
    }

    // the content up by the scroll, cut under the title's row
    _place() {
        const g = this._g;
        this._content.translation_y = -px(this._scroll);
        const top = px(g.titleBottom + this._scroll);
        this._content.set_clip(0, top, px(this._layout.width), px(g.height) - px(g.titleBottom));
    }

    _showScroll(animating) {
        if (!this._g)
            return;
        const frame = this._list.frame(this._now());
        this._scroll = this._list.offset;
        this._place();
        if (animating && frame.animating && !this._scrollAnim) {
            this._scrollAnim = new Animator(this, () => {
                const f = this._list.frame(this._now());
                this._scroll = this._list.offset;
                this._place();
                return f.animating;
            }, () => {
                this._scrollAnim = null;
            });
        }
    }
});
