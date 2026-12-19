"""Keep the public product name consistent across entry points and translations."""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def test_nine_language_catalogs_use_one_brand():
    source = json.loads((ROOT / 'cpp/resources/i18n/source.json').read_text(encoding='utf-8'))
    for locale in source['locales']:
        catalog = json.loads((ROOT / 'cpp/resources/i18n' / (locale + '.json')).read_text(encoding='utf-8'))
        assert 'Ripo' in catalog['ui.a2a6b3f0ef9d']
        assert not any(key.startswith(('license.', 'trial.')) for key in catalog)
        assert '\u6620\u96c6' not in json.dumps(catalog, ensure_ascii=False)
        assert 'Foldera' not in json.dumps(catalog, ensure_ascii=False)

def test_installer_shortcuts_and_publisher_use_ripo():
    script = (ROOT / 'installer/ripo.iss').read_text(encoding='utf-8')
    assert 'AppName=Ripo' in script and 'AppPublisher=Ripo' in script
    icons = script.split('[Icons]')[1].split('[Code]')[0]
    assert 'Name: "{autodesktop}\\Ripo"' in icons
    assert 'Name: "{autoprograms}\\Ripo"' in icons
    assert '\u6620\u96c6' not in icons
    assert 'Shortcut.TargetPath' in script  # Never remove another app's same-named shortcut.

def test_launcher_and_native_metadata_use_ripo():
    launcher = (ROOT / 'scripts/launcher.cs').read_text(encoding='utf-8')
    assert 'AssemblyTitle("Ripo")' in launcher
    assert 'AssemblyProduct("Ripo")' in launcher
    native = (ROOT / 'cpp/resources/windows.rc').read_text(encoding='utf-8')
    assert '"ProductName", "Ripo' in native
    assert '/Ripo.exe' in (ROOT / 'cpp/src/deployment.h').read_text(encoding='utf-8')

def test_browser_signed_payload_remains_current():
    from scripts.firefox_extension import verify
    assert verify(ROOT).is_file()
