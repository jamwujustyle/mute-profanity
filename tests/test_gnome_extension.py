import json
from pathlib import Path
import re
import shutil
import subprocess
import unittest
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets" / "gnome-extension"


def client_constant(name: str) -> str:
    """A name the C client of the cooldown uses, from src/linux/modal.h."""
    header = (ROOT / "src/linux/modal.h").read_text(encoding="utf-8")
    return re.search(rf'^#define {name} "([^"]+)"$', header, re.MULTILINE).group(1)


class GnomeExtensionTests(unittest.TestCase):
    def _run_search_entry_case(self, scenario):
        source = (ASSETS / "extension.js").read_text()
        # Run the actual extension lifecycle/methods in GJS. Only imported
        # Shell/transport objects are replaced; no live desktop is contacted.
        source = re.sub(r"^import .+;\n", "", source, flags=re.M)
        source = source.replace("export default class MuteProfanityExtension", "class MuteProfanityExtension")
        prefix = r'''
const sensitive = 0x40;
const entry = {
    _hints: 0x04, text: 'browser', password_char: 0,
    get_input_hints() { return this._hints; },
    set_input_hints(value) { this._hints = value; },
    connect() { throw new Error('Search marking must not add focus listeners'); },
};
Object.defineProperty(entry, 'input_hints', {
    get() { throw new Error('Use typed flags getter, not the broken Mutter 46 property'); },
    set(_value) { throw new Error('Use typed flags setter, not the broken Mutter 46 property'); },
});
const unrelatedEntry = {input_hints: 0x02};
const Main = {overview: {searchEntry: {clutter_text: entry}}};
const Clutter = {InputContentHintFlags: {SENSITIVE_DATA: sensitive}};
const GObject = {registerClass(klass) { return klass; }};
const ModalDialog = {ModalDialog: class {}};
const Dialog = {}, Shell = {}, St = {};
let failExport = false, failUnexport = false;
const calls = {exports: 0, unexports: 0};
const Gio = {
    DBus: {session: {}},
    DBusExportedObject: {wrapJSObject() { return {
        export() { calls.exports++; if (failExport) throw new Error('export failed'); },
        unexport() { calls.unexports++; if (failUnexport) throw new Error('cleanup failed'); },
    }; }},
};
const GLib = {};
class Extension {}
function equal(actual, expected, message) {
    if (actual !== expected)
        throw new Error(message + ': got ' + actual + ', expected ' + expected);
}
'''
        result = subprocess.run(["gjs", "-c", prefix + source + scenario],
                                capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)

    @unittest.skipUnless(shutil.which("gjs"), "GJS runtime is not installed")
    def test_search_privacy_marker_is_narrow_static_and_does_not_mask_text(self):
        self._run_search_entry_case('''
const extension = new MuteProfanityExtension();
extension.enable();
equal(entry.get_input_hints(), 0x04 | sensitive, 'search sensitivity');
equal(entry.text, 'browser', 'search text');
equal(entry.password_char, 0, 'search must remain visible');
equal(unrelatedEntry.input_hints, 0x02, 'unrelated entry hints');
entry.set_input_hints(entry.get_input_hints() | 0x200);
extension.disable();
equal(entry.get_input_hints(), 0x204, 'restore only the sensitive bit');
equal(extension._searchEntryText, null, 'entry reference cleanup');
''')

    @unittest.skipUnless(shutil.which("gjs"), "GJS runtime is not installed")
    def test_disable_restores_original_sensitive_bit_and_preserves_other_hint_changes(self):
        self._run_search_entry_case('''
entry.set_input_hints(0x04 | sensitive);
const extension = new MuteProfanityExtension();
extension.enable();
entry.set_input_hints(0x200);
extension.disable();
equal(entry.get_input_hints(), 0x200 | sensitive, 'original sensitive bit');
extension.disable();
equal(entry.get_input_hints(), 0x200 | sensitive, 'repeated disable');
''')

    @unittest.skipUnless(shutil.which("gjs"), "GJS runtime is not installed")
    def test_enable_failure_restores_search_hints_even_if_transport_cleanup_fails(self):
        self._run_search_entry_case('''
failExport = true;
failUnexport = true;
const extension = new MuteProfanityExtension();
let failed = false;
try { extension.enable(); } catch (_error) { failed = true; }
equal(failed, true, 'enable must report failure');
equal(entry.get_input_hints(), 0x04, 'failed enable search hints');
equal(extension._searchEntryText, null, 'failed enable entry cleanup');
equal(extension._dbus, null, 'failed enable transport cleanup');
''')

    @unittest.skipUnless(shutil.which("gjs"), "GJS runtime is not installed")
    def test_disable_restores_search_hints_when_dialog_cleanup_raises(self):
        self._run_search_entry_case('''
const extension = new MuteProfanityExtension();
extension.enable();
extension.Hide = () => { throw new Error('dialog cleanup failed'); };
try { extension.disable(); } catch (_error) {}
equal(entry.get_input_hints(), 0x04, 'disable after dialog error');
equal(extension._searchEntryText, null, 'disable after error entry cleanup');
equal(calls.unexports, 1, 'transport must still be unexported');
''')

    def test_nothing_dismisses_the_cooldown_and_no_program_is_started(self):
        source = (ASSETS / "extension.js").read_text()
        # Every event stops at the modal, whatever the key: there is no shortcut.
        self.assertIn("this.connect('captured-event', () => Clutter.EVENT_STOP);", source)
        for absent in ("F12", "Subprocess", "bridge.json", "load_contents", "get_key_symbol"):
            self.assertNotIn(absent, source)

    def test_extension_metadata_and_dbus_contract_match_client(self):
        metadata = json.loads((ASSETS / "metadata.json").read_text())
        self.assertEqual(metadata["uuid"], client_constant("MUTE_MODAL_UUID"))
        self.assertIn("46", metadata["shell-version"])
        source = (ASSETS / "extension.js").read_text()
        xml = re.search(r"const INTERFACE_XML = `(.+?)`;", source, re.S).group(1)
        root = ET.fromstring(xml)
        interface = root.find("interface")
        self.assertEqual(interface.get("name"), client_constant("MUTE_MODAL_INTERFACE"))
        self.assertIn(f"'{client_constant('MUTE_MODAL_OBJECT_PATH')}'", source)
        methods = {method.get("name"): [(arg.get("type"), arg.get("direction"))
                                        for arg in method.findall("arg")]
                   for method in interface.findall("method")}
        self.assertEqual(methods, {"Show": [("u", "in"), ("b", "out")],
                                   "Present": [("u", "in"), ("a{sv}", "in"), ("b", "out")], "Hide": []})
        # The client sends the details first and falls back to the plain call.
        client = (ROOT / "src/linux/modal.c").read_text(encoding="utf-8")
        self.assertIn('"Present", g_variant_new("(ua{sv})"', client)
        self.assertIn('"Show", g_variant_new("(u)"', client)

    @unittest.skipUnless(shutil.which("gjs"), "GJS parser is not installed")
    def test_the_page_is_dropped_with_the_dialog_even_if_the_grab_fails(self):
        source = (ASSETS / "extension.js").read_text()
        handler = source.split("this.connect('destroy', () => {", 1)[1].split("});", 1)[0]
        self.assertRegex(handler, r"try \{\s+this\.popModal\(\);\s+\} finally \{\s+this\._dropPage\(\);\s+\}")
        # It is shown only once the grab is held, and an empty one is refused.
        self.assertIn("new St.Widget({visible: false,", source)
        self.assertIn("throw new Error('there is no monitor to draw on');", source)

    def test_the_page_is_still_and_its_shades_are_painted_small(self):
        # The Shell paints it in the thread that draws the whole desktop: a
        # picture for every frame, or one the size of the monitor, stops it.
        source = (ASSETS / "extension.js").read_text()
        for absent in (".ease(", "AnimationMode", "new-frame", "Clutter.Timeline"):
            self.assertNotIn(absent, source)
        self.assertEqual(re.findall(r"timeout_add\(GLib\.PRIORITY_DEFAULT, (\d+)", source), ["250"])
        self.assertEqual(source.count("queue_repaint()"), 1)
        self.assertRegex(source, r"if \(remaining !== this\._shownSeconds\) \{[^}]*\$\{[\s\S]*?queue_repaint\(\)")
        self.assertIn("Math.ceil(side / SHADE_SHRINK)", source)

    def test_both_cooldown_pages_say_the_same_lines(self):
        window = (ROOT / "src/linux/settings.c").read_text(encoding="utf-8")
        table = window.split("static const char *const COOLDOWN_LINES[] = {", 1)[1].split("};", 1)[0]
        in_window = [json.loads(line.strip().rstrip(",")) for line in table.splitlines() if line.strip().startswith('"')]
        shell = (ASSETS / "extension.js").read_text(encoding="utf-8")
        table = shell.split("const LINES = [", 1)[1].split("];", 1)[0]
        in_shell = [line.strip().rstrip(",")[1:-1].replace("\\'", "'") for line in table.splitlines() if line.strip()]
        self.assertEqual(in_shell, in_window)
        self.assertEqual(len(set(in_window)), len(in_window))
        self.assertGreaterEqual(len(in_window), 5)

    @unittest.skipUnless(shutil.which("gjs"), "GJS runtime is not installed")
    def test_details_of_the_cooldown_are_read_as_bounded_whole_numbers(self):
        self._run_search_entry_case('''
equal(count({today: 3}, 'today'), 3, 'a plain number');
equal(count({today: {unpack() { return 7; }}}, 'today'), 7, 'a packed number');
equal(count({today: {unpack() { return 'seven'; }}}, 'today'), 0, 'text is not a count');
equal(count({today: -4}, 'today'), 0, 'never negative');
equal(count({today: 5e12}, 'today'), 1000000000, 'never beyond the limit');
equal(count({today: 2.9}, 'today'), 2, 'whole');
equal(count({}, 'today'), 0, 'missing');
equal(count(undefined, 'today'), 0, 'no details at all');
''')

    def test_extension_is_valid_gjs_es_module_syntax(self):
        # Parse with the installed SpiderMonkey/GJS engine without importing or
        # executing Shell modules. This verifies syntax, not a live modal grab.
        result = subprocess.run([
            "gjs", "-c",
            "const [, bytes] = imports.gi.GLib.file_get_contents(ARGV[0]); "
            "Reflect.parse(new TextDecoder().decode(bytes), {target: 'module'});",
            str(ASSETS / "extension.js"),
        ], capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
