import Cairo from 'cairo';
import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Pango from 'gi://Pango';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Dialog from 'resource:///org/gnome/shell/ui/dialog.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as ModalDialog from 'resource:///org/gnome/shell/ui/modalDialog.js';

const OBJECT_PATH = '/org/gnome/Shell/Extensions/MuteProfanity';
const INTERFACE_XML = `
<node>
  <interface name="org.gnome.Shell.Extensions.MuteProfanity">
    <method name="Show">
      <arg type="u" name="seconds" direction="in"/>
      <arg type="b" name="shown" direction="out"/>
    </method>
    <method name="Present">
      <arg type="u" name="seconds" direction="in"/>
      <arg type="a{sv}" name="details" direction="in"/>
      <arg type="b" name="shown" direction="out"/>
    </method>
    <method name="Hide"/>
  </interface>
</node>`;

const MAX_SECONDS = 60;

// The page is drawn for a monitor 900 pixels tall and scaled to the others.
const DESIGN_HEIGHT = 900;
const CREAM = [0.949, 0.965, 0.949];
// The ring and the strike label: hotter with every quick repeat.
const ACCENTS = [[1.000, 0.784, 0.341], [1.000, 0.624, 0.263], [1.000, 0.420, 0.290], [1.000, 0.302, 0.427]];
// The symbols a comic strip prints instead of a swear word.
const GLYPHS = '#@$%&!*?';
const BURST_GLYPHS = 18;
// What the page says under its title. The count of reactions picks the line,
// so two in a row never read the same. English on purpose, like the page.
const LINES = [
    'Profanity blocked. Take a breath and rephrase.',
    'That word didn\'t make it. Find a better one.',
    'Say what you mean, minus the swearing.',
    'Breathe out. Then type the clean version.',
    'You have sharper words than that one.',
    'Blocked. The sentence works without it.',
    'Count down, cool down, rephrase.',
];

function css(colour, alpha = 1) {
    const [red, green, blue] = colour.map(part => Math.round(part * 255));
    return `rgba(${red}, ${green}, ${blue}, ${alpha})`;
}

// A whole number sent with the cooldown, or zero: never trust the caller.
function count(details, name) {
    const value = details?.[name];
    const number = typeof value === 'number' ? value : value?.unpack?.();
    return Number.isFinite(number) ? Math.max(0, Math.min(1_000_000_000, Math.floor(number))) : 0;
}

// A repeatable number from 0 to 1 for each seed: the burst needs no random state.
function noise(seed) {
    seed = (Math.imul(seed, 747796405) + 2891336453) >>> 0;
    seed ^= seed >>> 16;
    seed = Math.imul(seed, 2246822519) >>> 0;
    seed ^= seed >>> 13;
    return (seed & 0xffffff) / 16777216;
}

const CooldownDialog = GObject.registerClass(
class CooldownDialog extends ModalDialog.ModalDialog {
    _init(details) {
        // GNOME's ModalDialog binds its outer actor and event-inhibiting
        // lightbox to the entire stage, including secondary monitors. open()
        // succeeds only when Main.pushModal acquired the full keyboard/pointer
        // seat grab. The page shown above it covers every monitor.
        super._init({
            shellReactive: false,
            actionMode: Shell.ActionMode.SYSTEM_MODAL,
            shouldFadeIn: false,
            shouldFadeOut: false,
            destroyOnClose: true,
        });
        this._timer = 0;
        this._frames = 0;
        this._deadline = 0;
        this._began = GLib.get_monotonic_time();
        this._maximumDeadline = this._began + MAX_SECONDS * 1_000_000;
        this._shownSeconds = -1;
        this._started = false;
        this._page = null;
        this._views = [];
        // The plain dialog stays underneath: it is what shows if the page
        // above it cannot be built on some version of the Shell.
        this.contentLayout.add_child(new Dialog.MessageDialogContent({
            title: 'Watch your language.',
            description: LINES[0],
        }));
        this._countdown = new St.Label({
            style_class: 'message-dialog-description',
            x_align: Clutter.ActorAlign.CENTER,
        });
        this.contentLayout.add_child(this._countdown);
        // The modal deliberately has no close/submit actions and no shortcut.
        // Only the countdown releases desktop input.
        this.connect('captured-event', () => Clutter.EVENT_STOP);
        this.connect('destroy', () => {
            this._stopTimers();
            // Whatever happens to the grab, the page never outlives the dialog.
            try {
                this.popModal();
            } finally {
                this._dropPage();
            }
        });
        try {
            this._buildPage(details);
        } catch (error) {
            logError(error, 'Mute cooldown page could not be drawn; the plain dialog is shown');
            this._dropPage();
        }
    }

    _dropPage() {
        const page = this._page;
        this._page = null;
        this._views = [];
        page?.destroy();
    }

    _buildPage(details) {
        const strikes = Math.max(1, count(details, 'strikes'));
        const accent = ACCENTS[Math.min(strikes, ACCENTS.length) - 1];
        const longer = count(details, 'seconds') > count(details, 'base') && count(details, 'base') > 0;
        const tallied = count(details, 'counted') > 0;
        const pick = tallied ? count(details, 'total') : Math.floor(GLib.get_monotonic_time() / 1000);
        const theme = St.ThemeContext.get_for_stage(global.stage).scale_factor;
        this._animated = St.Settings.get().enable_animations;
        this._accent = accent;

        // A sibling above the dialog, not a child of it: the dialog's own
        // children belong to its lightbox. Hidden until the grab is held.
        const page = new St.Widget({visible: false, style: 'background-color: #14201a;'});
        page.add_constraint(new Clutter.BindConstraint({
            source: global.stage,
            coordinate: Clutter.BindCoordinate.SIZE,
        }));
        this._page = page;
        Main.layoutManager.modalDialogGroup.insert_child_above(page, this);

        for (const monitor of Main.layoutManager.monitors) {
            // Style lengths are multiplied by the theme's scale; positions are not.
            const scale = Math.max(0.75, Math.min(1.6, monitor.height / theme / DESIGN_HEIGHT));
            const px = length => `${Math.round(length * scale)}px`;
            const column = new St.BoxLayout({
                x_align: Clutter.ActorAlign.CENTER,
                y_align: Clutter.ActorAlign.CENTER,
                x_expand: true,
                y_expand: true,
            });
            column.layout_manager.orientation = Clutter.Orientation.VERTICAL;
            const backdrop = new St.DrawingArea({
                x: monitor.x, y: monitor.y, width: monitor.width, height: monitor.height,
            });
            backdrop.connect('repaint', area => this._paintBackdrop(area));
            page.add_child(backdrop);
            page.add_child(new St.Bin({
                x: monitor.x, y: monitor.y, width: monitor.width, height: monitor.height,
                child: column,
            }));

            const hero = new St.Widget({
                layout_manager: new Clutter.BinLayout(),
                x_align: Clutter.ActorAlign.CENTER,
                style: `width: ${px(700)}; height: ${px(350)};`,
            });
            column.add_child(hero);
            const glyphs = [];
            for (let index = 0; index < BURST_GLYPHS; index++) {
                const glyph = new St.Label({
                    text: GLYPHS[index % GLYPHS.length],
                    opacity: 0,
                    x_align: Clutter.ActorAlign.CENTER,
                    y_align: Clutter.ActorAlign.CENTER,
                    x_expand: true,
                    y_expand: true,
                    style: `font-weight: bold; font-size: ${px(24 + 22 * noise(index * 7 + 5))}; ` +
                        `color: ${css(index % 3 ? CREAM : accent)};`,
                });
                glyph.set_pivot_point(0.5, 0.5);
                hero.add_child(glyph);
                glyphs.push(glyph);
            }
            const ring = new St.DrawingArea({
                x_align: Clutter.ActorAlign.CENTER,
                y_align: Clutter.ActorAlign.CENTER,
                x_expand: true,
                y_expand: true,
                style: `width: ${px(300)}; height: ${px(300)};`,
            });
            ring.set_pivot_point(0.5, 0.5);
            ring.connect('repaint', area => this._paintRing(area));
            hero.add_child(ring);
            const number = new St.Label({
                x_align: Clutter.ActorAlign.CENTER,
                y_align: Clutter.ActorAlign.CENTER,
                x_expand: true,
                y_expand: true,
                style: `font-weight: bold; font-size: ${px(80)}; color: ${css(CREAM)};`,
            });
            number.set_pivot_point(0.5, 0.5);
            hero.add_child(number);

            const texts = new St.BoxLayout({
                x_align: Clutter.ActorAlign.CENTER,
                style: `spacing: ${px(14)};`,
            });
            texts.layout_manager.orientation = Clutter.Orientation.VERTICAL;
            column.add_child(texts);
            // Spaced capitals are measured without their spacing: never cut them short.
            const whole = label => {
                label.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
                return label;
            };
            const line = (text, style) => {
                const label = whole(new St.Label({text, style, x_align: Clutter.ActorAlign.CENTER}));
                texts.add_child(label);
                return label;
            };
            if (strikes > 1) {
                line(`STRIKE ${strikes}${longer ? '  ·  LONGER WAIT' : ''}`,
                    `font-weight: bold; font-size: ${px(12)}; letter-spacing: ${px(1.4)}; ` +
                    `padding: ${px(6)} ${px(18)}; border-radius: ${px(16)}; ` +
                    `color: ${css(accent)}; background-color: ${css(accent, 0.16)};`);
            }
            line('Watch your language.', `font-weight: bold; font-size: ${px(46)}; color: ${css(CREAM)};`);
            line(LINES[pick % LINES.length], `font-size: ${px(19)}; color: ${css(CREAM)};`);
            const countdown = line('', `font-size: ${px(15)}; color: ${css(CREAM, 0.72)};`);
            if (tallied) {
                const tally = new St.BoxLayout({
                    x_align: Clutter.ActorAlign.CENTER,
                    style: `spacing: ${px(44)}; padding-top: ${px(16)};`,
                });
                texts.add_child(tally);
                // The number that just grew wears the colour of the ring.
                const items = [['today', 'TODAY', accent], ['week', 'LAST 7 DAYS', CREAM], ['best', 'CLEAN-DAY RECORD', CREAM]];
                for (const [name, caption, colour] of items) {
                    const item = new St.BoxLayout({style: `spacing: ${px(4)};`});
                    item.layout_manager.orientation = Clutter.Orientation.VERTICAL;
                    item.add_child(new St.Label({
                        text: `${count(details, name)}`,
                        x_align: Clutter.ActorAlign.CENTER,
                        style: `font-weight: bold; font-size: ${px(30)}; color: ${css(colour)};`,
                    }));
                    item.add_child(whole(new St.Label({
                        text: caption,
                        x_align: Clutter.ActorAlign.CENTER,
                        style: `font-weight: bold; font-size: ${px(11)}; letter-spacing: ${px(1.4)}; ` +
                            `padding: 0 ${px(8)}; color: ${css(CREAM, 0.72)};`,
                    })));
                    tally.add_child(item);
                }
            }
            this._views.push({ring, number, countdown, texts, glyphs, reach: 104 * scale * theme});
        }
        // An empty page would hide the plain dialog behind nothing.
        if (!this._views.length)
            throw new Error('there is no monitor to draw on');
    }

    // The dark green of the page, lighter in the middle of each monitor.
    _paintBackdrop(area) {
        const cr = area.get_context();
        try {
            const [width, height] = area.get_surface_size();
            const shade = new Cairo.RadialGradient(width / 2, height / 2, 0,
                width / 2, height / 2, Math.hypot(width, height) / 2);
            shade.addColorStopRGBA(0, 0.149, 0.259, 0.184, 1);
            shade.addColorStopRGBA(0.52, 0.086, 0.141, 0.110, 1);
            shade.addColorStopRGBA(1, 0.051, 0.082, 0.067, 1);
            cr.setSource(shade);
            cr.paint();
        } finally {
            cr.$dispose();
        }
    }

    // The ring that empties as the cooldown runs, over a glow that swells and
    // sinks like a slow breath.
    _paintRing(area) {
        const cr = area.get_context();
        try {
            const [width, height] = area.get_surface_size();
            const now = GLib.get_monotonic_time();
            const total = Math.max(1000, this._deadline - this._began);
            const fraction = Math.max(0, Math.min(1, (this._deadline - now) / total));
            const elapsed = (now - this._began) / 1_000_000;
            const breath = this._animated ? 0.5 - 0.5 * Math.cos(2 * Math.PI * elapsed / 5) : 0.5;
            const centreX = width / 2, centreY = height / 2;
            const radius = width * 104 / 300, stroke = width * 11 / 300;
            const [red, green, blue] = this._accent;
            const glow = radius * (1.28 + 0.2 * breath);
            const halo = new Cairo.RadialGradient(centreX, centreY, radius * 0.4, centreX, centreY, glow);
            halo.addColorStopRGBA(0, red, green, blue, 0.10 + 0.08 * breath);
            halo.addColorStopRGBA(1, red, green, blue, 0);
            cr.setSource(halo);
            cr.arc(centreX, centreY, glow, 0, 2 * Math.PI);
            cr.fill();
            cr.setLineWidth(stroke);
            cr.setSourceRGBA(1, 1, 1, 0.10);
            cr.arc(centreX, centreY, radius, 0, 2 * Math.PI);
            cr.stroke();
            if (fraction > 0) {
                // Time eats the ring clockwise from twelve o'clock.
                const from = -Math.PI / 2 + 2 * Math.PI * (1 - fraction), to = 1.5 * Math.PI;
                cr.setLineCap(Cairo.LineCap.ROUND);
                cr.setLineWidth(stroke * 2.4);
                cr.setSourceRGBA(red, green, blue, 0.16);
                cr.arc(centreX, centreY, radius, from, to);
                cr.stroke();
                cr.setLineWidth(stroke);
                cr.setSourceRGBA(red, green, blue, 1);
                cr.arc(centreX, centreY, radius, from, to);
                cr.stroke();
            }
        } finally {
            cr.$dispose();
        }
    }

    // The swear word flies apart into symbols, the ring lands, the texts follow.
    _playEntrance() {
        for (const view of this._views) {
            view.glyphs.forEach((glyph, index) => {
                const angle = (index + 0.8 * noise(index * 3 + 1)) * (2 * Math.PI / BURST_GLYPHS);
                const distance = view.reach * (1.45 + 1.25 * noise(index * 3 + 2));
                glyph.opacity = 230;
                glyph.ease({
                    translation_x: Math.cos(angle) * distance,
                    translation_y: Math.sin(angle) * distance * 0.62,
                    rotation_angle_z: (noise(index * 3 + 3) - 0.5) * 140,
                    duration: 1250,
                    mode: Clutter.AnimationMode.EASE_OUT_CUBIC,
                });
                glyph.ease({
                    opacity: 0,
                    delay: 600,
                    duration: 650,
                    mode: Clutter.AnimationMode.EASE_IN_QUAD,
                });
            });
            view.ring.set_scale(0.7, 0.7);
            view.ring.ease({
                scale_x: 1,
                scale_y: 1,
                duration: 400,
                mode: Clutter.AnimationMode.EASE_OUT_BACK,
            });
            view.texts.opacity = 0;
            view.texts.ease({
                opacity: 255,
                delay: 120,
                duration: 400,
                mode: Clutter.AnimationMode.EASE_OUT_QUAD,
            });
        }
    }

    showFor(seconds) {
        this._deadline = Math.min(this._maximumDeadline,
            Math.max(this._deadline, GLib.get_monotonic_time() + seconds * 1_000_000));
        if (!this.open())
            return false;
        this._updateCountdown();
        if (this._page && !this._started) {
            this._started = true;
            try {
                this._page.show();
                this._playEntrance();
                if (this._animated) {
                    this._frames = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 16, () => {
                        for (const view of this._views)
                            view.ring.queue_repaint();
                        return GLib.SOURCE_CONTINUE;
                    });
                }
            } catch (error) {
                logError(error, 'Mute cooldown page could not be animated');
            }
        }
        if (!this._timer) {
            this._timer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 250, () => {
                try {
                    if (this._updateCountdown())
                        return GLib.SOURCE_CONTINUE;
                } catch (error) {
                    logError(error, 'Mute cooldown was closed after a dialog error');
                }
                this._timer = 0;
                try {
                    this.dismiss();
                } catch (error) {
                    logError(error, 'Mute cooldown cleanup failed');
                }
                return GLib.SOURCE_REMOVE;
            });
        }
        return true;
    }

    _updateCountdown() {
        const remaining = Math.max(0, Math.ceil((this._deadline - GLib.get_monotonic_time()) / 1_000_000));
        const text = `Try again in ${remaining} ${remaining === 1 ? 'second' : 'seconds'}.`;
        this._countdown.text = text;
        const changed = remaining !== this._shownSeconds;
        this._shownSeconds = remaining;
        for (const view of this._views) {
            view.countdown.text = text;
            view.number.text = `${remaining}`;
            if (!this._animated) {
                view.ring.queue_repaint();
            } else if (changed) {
                // Each new second lands a little larger than it stays.
                view.number.set_scale(1.14, 1.14);
                view.number.ease({
                    scale_x: 1,
                    scale_y: 1,
                    duration: 300,
                    mode: Clutter.AnimationMode.EASE_OUT_QUAD,
                });
            }
        }
        return remaining > 0;
    }

    _stopTimers() {
        if (this._timer) {
            GLib.Source.remove(this._timer);
            this._timer = 0;
        }
        if (this._frames) {
            GLib.Source.remove(this._frames);
            this._frames = 0;
        }
    }

    dismiss() {
        this._stopTimers();
        // Always release the seat before actor destruction, including when
        // open() could not acquire it or the extension is disabled mid-pause.
        try {
            this.popModal();
        } finally {
            this.destroy();
        }
    }
});

export default class MuteProfanityExtension extends Extension {
    enable() {
        this._dialog = null;
        this._dbus = null;
        this._searchEntryText = null;
        this._searchEntryWasSensitive = false;
        try {
            this._markSearchEntry();
            this._dbus = Gio.DBusExportedObject.wrapJSObject(INTERFACE_XML, this);
            this._dbus.export(Gio.DBus.session, OBJECT_PATH);
        } catch (error) {
            try {
                this._dbus?.unexport();
            } finally {
                this._dbus = null;
                this._restoreSearchEntryHints();
            }
            throw error;
        }
    }

    _markSearchEntry() {
        // Shell search needs each key immediately to update application
        // results. Mark this one entry private so IBus bypasses composition;
        // its visible text and every other Shell/application entry are intact.
        const entry = Main.overview.searchEntry.clutter_text;
        const sensitive = Clutter.InputContentHintFlags.SENSITIVE_DATA;
        const hints = entry.get_input_hints();
        this._searchEntryText = entry;
        this._searchEntryWasSensitive = Boolean(hints & sensitive);
        // Use the typed accessors: Mutter 46's flags GObject property is
        // marshalled as an enum, while these methods preserve the flags.
        entry.set_input_hints(hints | sensitive);
    }

    _restoreSearchEntryHints() {
        const entry = this._searchEntryText;
        const wasSensitive = this._searchEntryWasSensitive;
        this._searchEntryText = null;
        this._searchEntryWasSensitive = false;
        if (entry) {
            const sensitive = Clutter.InputContentHintFlags.SENSITIVE_DATA;
            const hints = entry.get_input_hints();
            // Other extensions may have changed unrelated hints meanwhile.
            entry.set_input_hints(wasSensitive
                ? hints | sensitive
                : hints & ~sensitive);
        }
    }

    Show(seconds) {
        return this.Present(seconds, {});
    }

    // The cooldown with what the page shows besides its countdown: the strike
    // within a quick run and the block counters. Numbers only, never text.
    Present(seconds, details) {
        const duration = Math.max(1, Math.min(MAX_SECONDS, Math.ceil(seconds)));
        try {
            if (!this._dialog) {
                const dialog = new CooldownDialog({...details, seconds: duration});
                this._dialog = dialog;
                dialog.connect('destroy', () => {
                    if (this._dialog === dialog)
                        this._dialog = null;
                });
            }
            if (this._dialog.showFor(duration))
                return true;
            this.Hide();
            return false;
        } catch (error) {
            this.Hide();
            throw error;
        }
    }

    Hide() {
        const dialog = this._dialog;
        this._dialog = null;
        dialog?.dismiss();
    }

    disable() {
        try {
            this.Hide();
        } finally {
            try {
                this._dbus?.unexport();
            } finally {
                this._dbus = null;
                this._restoreSearchEntryHints();
            }
        }
    }
}
