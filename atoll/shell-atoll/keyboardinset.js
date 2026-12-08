// The keyboard makes room instead of covering the app (JumpLink/atoll#1; the contract is JumpLink/priel#7).
//
// GNOME Shell Mobile's keyboard resizes a maximized window to the height above the keyboard when the keyboard comes
// up: the app relays out under the animation, and its composer jumps. Here a maximized or fullscreen window is
// translated up with the keyboard, a compositor transform that costs the app nothing, and only when the animation has
// ended it is configured to the height above the keyboard and the translation dropped, as the new buffer arrives.
// Hiding does it the other way round: the window is configured to its full height, the translation -shift shows the
// new buffer where the old one was, and the translation then animates to 0. Windows that are neither maximized nor
// fullscreen are left to the keyboard as before, and so is the keyboard's look.
//
// An app that animates the keyboard's area itself registers its app id on eu.jumplink.Atoll.KeyboardInset1
// (keyboardinset-service.js); the shell neither translates nor resizes its windows, and sends the keyboard's height and
// animation instead.
//
// What this changes on gnome-shell-mobile 51.1.mobile.22 (patches/gnome-shell/0003 of VibeOS, which stays as it is): the
// Keyboard class's _animateWindow, and _animateShow and _animateHide around it for the signal. The fit after an
// unmaximize is 0003's: mutter applies the client's ack after the unmaximize and restores the floating rect, so the
// window is fitted again whenever it moves or resizes.
import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';
import Meta from 'gi://Meta';

import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Keyboard} from 'resource:///org/gnome/shell/ui/keyboard.js';

import {CURVE_IN_QUAD, CURVE_OUT_QUAD, KeyboardInsetService} from './keyboardinset-service.js';

// the keyboard's own duration (keyboard.js KEYBOARD_ANIMATION_TIME), which the window follows
const ANIMATION_TIME = 150;
// how long a new buffer is waited for: the client may never answer a configure
const SETTLE_TIMEOUT = 250;

export class KeyboardInset {
    constructor() {
        this._states = new Map();
        this._animating = false;
        this._keyboards = new Set();
        this._service = new KeyboardInsetService(() => this._registrationsChanged());
        this._service.start();

        const inset = this;
        const original = {
            _animateWindow: Keyboard.prototype._animateWindow,
            _animateShow: Keyboard.prototype._animateShow,
            _animateHide: Keyboard.prototype._animateHide,
        };
        this._original = original;
        Keyboard.prototype._animateWindow = function (window, show) {
            return inset._animateWindow(this, window, show, original._animateWindow);
        };
        Keyboard.prototype._animateShow = function () {
            inset._watch(this);
            inset._publish(this, true);
            inset._animating = true;
            try {
                return original._animateShow.call(this);
            } finally {
                inset._animating = false;
            }
        };
        Keyboard.prototype._animateHide = function () {
            inset._publish(this, false);
            inset._animating = true;
            try {
                return original._animateHide.call(this);
            } finally {
                inset._animating = false;
            }
        };
    }

    destroy() {
        Object.assign(Keyboard.prototype, this._original);
        for (const window of [...this._states.keys()])
            this._release(window);
        for (const [keyboard, id] of this._keyboards) {
            try {
                keyboard.disconnect(id);
            } catch (e) {
                // the keyboard is gone
            }
        }
        this._keyboards.clear();
        this._service.stop();
    }

    _height(keyboard) {
        return Math.round(keyboard.allocation.get_height());
    }

    _publish(keyboard, show) {
        const from = this._service.Height;
        const to = show ? this._height(keyboard) : 0;
        if (from !== to)
            this._service.publish(from, to, GLib.get_monotonic_time(), ANIMATION_TIME, show ? CURVE_OUT_QUAD : CURVE_IN_QUAD);
    }

    // a keyboard layout with another row: the new height at once, no animation
    _watch(keyboard) {
        if ([...this._keyboards.keys()].includes(keyboard))
            return;
        const id = keyboard.connect('notify::allocation', () => {
            const to = this._height(keyboard);
            if (keyboard._keyboardVisible && !this._animating && this._service.Height > 0 && to !== this._service.Height)
                this._service.publish(this._service.Height, to, GLib.get_monotonic_time(), 0, [0, 0, 1, 1]);
        });
        this._keyboards.set(keyboard, id);
    }

    _registered(window) {
        const ids = [window.get_gtk_application_id?.(), window.get_wm_class?.()];
        return ids.some(id => id && this._service.registrations.has(id));
    }

    _registrationsChanged() {
        for (const window of [...this._states.keys()]) {
            if (this._registered(window))
                this._release(window);
        }
    }

    _bounds(window) {
        if (window.is_fullscreen())
            return global.display.get_monitor_geometry(window.get_monitor());
        return window.get_work_area_current_monitor();
    }

    _animateWindow(keyboard, window, show, original) {
        const state = this._states.get(window);
        if (this._registered(window)) {
            if (state)
                this._release(window);
            return undefined;
        }
        if (show) {
            const eligible = (window.maximized_vertically || window.is_fullscreen()) && !window.is_alien();
            if (state || !eligible || !window.get_compositor_private())
                return state ? undefined : original.call(keyboard, window, show);
            this._show(keyboard, window);
        } else if (state) {
            this._hide(keyboard, window, state);
        } else {
            return original.call(keyboard, window, show);
        }
        this._listen(keyboard);
        return undefined;
    }

    // as the keyboard does after its own _animateWindow: a window maximized while the keyboard is up is moved again
    _listen(keyboard) {
        if (keyboard._windowMovedId)
            keyboard._focusTracker.disconnect(keyboard._windowMovedId);
        keyboard._windowMovedId = keyboard._focusTracker.connect('window-maximize-changed', () => {
            if (keyboard._focusWindow?.maximized_vertically && keyboard._keyboardVisible && !Main.overview.visible)
                keyboard._animateWindow(keyboard._focusWindow, true);
        });
    }

    _show(keyboard, window) {
        const actor = window.get_compositor_private();
        const state = {
            keyboard,
            actor,
            fullscreen: window.is_fullscreen(),
            shift: 0,
            settled: false,
            later: 0,
            timeout: 0,
            ids: [],
        };
        this._states.set(window, state);

        // the window's room above the keyboard's own top
        const room = () => {
            const bounds = this._bounds(window);
            const monitor = Main.layoutManager.keyboardMonitor;
            const top = monitor.y + monitor.height - keyboard.allocation.get_height();
            return {bounds, height: Math.max(1, Math.min(bounds.y + bounds.height, top) - bounds.y)};
        };
        const fit = () => {
            const {bounds, height} = room();
            const want = state.settled ? height : bounds.height;
            const rect = window.get_frame_rect();
            if (rect.x !== bounds.x || rect.y !== bounds.y || rect.width !== bounds.width || rect.height !== want)
                window.move_resize_frame(false, bounds.x, bounds.y, bounds.width, want);
        };
        const laters = global.compositor.get_laters();
        const fitLater = () => {
            state.later ||= laters.add(Meta.LaterType.BEFORE_REDRAW, () => {
                state.later = 0;
                fit();
                this._dropWhenFitted(window, state);
                return GLib.SOURCE_REMOVE;
            });
        };
        state.fit = fit;
        state.room = room;
        state.cancelLater = () => {
            if (state.later)
                laters.remove(state.later);
            state.later = 0;
        };
        state.ids = [
            [window, window.connect('position-changed', fitLater)],
            [window, window.connect('size-changed', fitLater)],
            [keyboard, keyboard.connect('notify::allocation', fitLater)],
            [window, window.connect('unmanaging', () => this._forget(window))],
        ];

        state.shift = room().bounds.height - room().height;
        if (state.fullscreen)
            window.unfullscreen();
        else
            window.unmaximize();
        fit();

        const done = () => {
            if (this._states.get(window) !== state)
                return;
            // from here on the window is configured to the height above the keyboard; the translation stays until
            // its new buffer is there
            state.shift = room().bounds.height - room().height;
            state.settled = true;
            fit();
            this._dropWhenFitted(window, state);
            state.timeout = GLib.timeout_add(GLib.PRIORITY_DEFAULT, SETTLE_TIMEOUT, () => {
                state.timeout = 0;
                this._dropTranslation(state);
                return GLib.SOURCE_REMOVE;
            });
        };
        if (!this._animating) {
            actor.translation_y = -state.shift;
            done();
            return;
        }
        actor.ease({
            translation_y: -state.shift,
            duration: ANIMATION_TIME,
            mode: Clutter.AnimationMode.EASE_OUT_QUAD,
            onStopped: isFinished => {
                if (isFinished)
                    done();
            },
        });
    }

    _dropWhenFitted(window, state) {
        if (!state.settled || state.translationDropped)
            return;
        const rect = window.get_frame_rect();
        if (rect.height === state.room().height)
            this._dropTranslation(state);
    }

    _dropTranslation(state) {
        if (state.timeout)
            GLib.source_remove(state.timeout);
        state.timeout = 0;
        state.translationDropped = true;
        state.actor.remove_all_transitions();
        state.actor.translation_y = 0;
    }

    _hide(keyboard, window, state) {
        state.cancelLater();
        state.ids.splice(0).forEach(([object, id]) => object.disconnect(id));
        if (state.timeout)
            GLib.source_remove(state.timeout);
        state.timeout = 0;
        const actor = state.actor;
        const slide = () => {
            this._states.delete(window);
            const end = () => {
                actor.remove_all_transitions();
                actor.translation_y = 0;
            };
            if (!this._animating) {
                end();
                return;
            }
            actor.ease({
                translation_y: 0,
                duration: ANIMATION_TIME,
                mode: Clutter.AnimationMode.EASE_IN_QUAD,
            });
        };

        // Hidden while the show's animation is still running: the window is at full height and translated, and
        // continues from there. Hidden after: it is configured to its full height first, and shown where it was.
        const sliding = !state.settled;
        if (sliding) {
            this._restore(window, state);
            slide();
            return;
        }
        const bounds = this._bounds(window);
        const id = window.connect('size-changed', () => {
            if (window.get_frame_rect().height === bounds.height)
                begin();
        });
        let began = false;
        const timeout = GLib.timeout_add(GLib.PRIORITY_DEFAULT, SETTLE_TIMEOUT, () => {
            begin();
            return GLib.SOURCE_REMOVE;
        });
        const begin = () => {
            if (began)
                return;
            began = true;
            window.disconnect(id);
            GLib.source_remove(timeout);
            actor.remove_all_transitions();
            actor.translation_y = -state.shift;
            slide();
        };
        this._restore(window, state);
        if (window.get_frame_rect().height === bounds.height)
            begin();
    }

    _restore(window, state) {
        if (state.fullscreen)
            window.make_fullscreen();
        else
            window.maximize();
    }

    // the window is gone, or no longer ours: nothing of it is left to restore
    _forget(window) {
        const state = this._states.get(window);
        if (!state)
            return;
        state.cancelLater();
        if (state.timeout)
            GLib.source_remove(state.timeout);
        state.ids.splice(0).forEach(([object, id]) => {
            try {
                object.disconnect(id);
            } catch (e) {
                // already gone
            }
        });
        this._states.delete(window);
    }

    // back to what the window was, at once
    _release(window) {
        const state = this._states.get(window);
        if (!state)
            return;
        this._forget(window);
        state.actor.remove_all_transitions();
        state.actor.translation_y = 0;
        this._restore(window, state);
    }
}
