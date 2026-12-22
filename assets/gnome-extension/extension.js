import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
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
    <method name="Hide"/>
  </interface>
</node>`;

const MAX_SECONDS = 60;

const CooldownDialog = GObject.registerClass(
class CooldownDialog extends ModalDialog.ModalDialog {
    _init() {
        // GNOME's ModalDialog binds its outer actor and event-inhibiting
        // lightbox to the entire stage, including secondary monitors. open()
        // succeeds only when Main.pushModal acquired the full keyboard/pointer
        // seat grab. The card itself follows GNOME's current monitor policy.
        super._init({
            shellReactive: false,
            actionMode: Shell.ActionMode.SYSTEM_MODAL,
            shouldFadeIn: false,
            shouldFadeOut: false,
            destroyOnClose: true,
        });
        this._timer = 0;
        this._deadline = 0;
        this._maximumDeadline = GLib.get_monotonic_time() + MAX_SECONDS * 1_000_000;
        this.contentLayout.add_child(new Dialog.MessageDialogContent({
            title: 'Watch your language.',
            description: 'Profanity blocked. Take a breath and rephrase.',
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
            this._stopTimer();
            this.popModal();
        });
    }

    showFor(seconds) {
        this._deadline = Math.min(this._maximumDeadline,
            Math.max(this._deadline, GLib.get_monotonic_time() + seconds * 1_000_000));
        if (!this.open())
            return false;
        this._updateCountdown();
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
        this._countdown.text = `Continue in ${remaining} ${remaining === 1 ? 'second' : 'seconds'}.`;
        return remaining > 0;
    }

    _stopTimer() {
        if (this._timer) {
            GLib.Source.remove(this._timer);
            this._timer = 0;
        }
    }

    dismiss() {
        this._stopTimer();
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
        const duration = Math.max(1, Math.min(MAX_SECONDS, Math.ceil(seconds)));
        try {
            if (!this._dialog) {
                const dialog = new CooldownDialog();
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
