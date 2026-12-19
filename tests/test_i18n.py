"""Shared language catalogs and enforcement, without contacting translation services."""
import json
from pathlib import Path
import pytest
from scripts import check_i18n as checker, i18n_runtime as runtime

ROOT = Path(__file__).resolve().parents[1]


def test_repository_catalogs_and_generated_resources():
    assert checker.check() == []


@pytest.fixture
def sandbox(tmp_path, monkeypatch):
    data = tmp_path / 'cpp/resources/i18n'
    data.mkdir(parents=True)
    for path in checker.DATA.glob('*.json'):
        (data / path.name).write_bytes(path.read_bytes())
    for directory in ('cpp/src', 'chrome-extension/native', 'scripts'):
        (tmp_path / directory).mkdir(parents=True, exist_ok=True)
    for name in ('launch.py','scripts/run_cpp.py','scripts/browser_support.py','chrome-extension/native/native_host.py'):
        (tmp_path / name).write_text('', encoding='utf-8')
    monkeypatch.setattr(checker, 'ROOT', tmp_path)
    monkeypatch.setattr(checker, 'DATA', data)
    return tmp_path, data


@pytest.mark.parametrize('damage,expected', [('missing', 'missing '), ('parameter', 'placeholder mismatch'), ('duplicate', 'Duplicate key'), ('glossary', 'glossary mismatch'), ('filter', 'file filter syntax changed'), ('csv', 'CSV header syntax changed')])
def test_catalog_regressions_are_blocked(sandbox, damage, expected):
    _, data = sandbox
    file = data / 'en.json'
    table = json.loads(file.read_text(encoding='utf-8'))
    if damage == 'missing':
        del table['settings.language']
    elif damage == 'parameter':
        table['task.result'] = '%1 finished'
    elif damage == 'glossary':
        table['ui.2cd0f3be8738'] = 'Unexpected wording'
    elif damage == 'filter':
        table['ui.fb36f6a8600c'] = 'JSON (*.json);CSV (*.csv)'
    elif damage == 'csv':
        table['ui.3e2681a3047f'] = 'OneColumn\r\n'
    if damage == 'duplicate':
        file.write_text('{"same":"a","same":"b"}', encoding='utf-8')
    else:
        file.write_text(json.dumps(table), encoding='utf-8')
    assert any(expected in error for error in checker.check(generated=False))


def test_bare_ui_literals_and_unknown_ids_are_blocked(sandbox):
    root, _ = sandbox
    (root / 'cpp/src/example.cpp').write_text('auto* button=Theme::button("Bare English");auto s=QStringLiteral("遗漏文案");auto v=I18n::text("library.unregistered");', encoding='utf-8')
    (root / 'scripts/run_cpp.py').write_text('raise ValueError("未登记错误")', encoding='utf-8')
    issues = checker.check(generated=False)
    assert any('English UI literal' in e for e in issues)
    assert any('unregistered literal' in e for e in issues)
    assert any('Unknown source ID' in e for e in issues)
    assert any('Python literal' in e for e in issues)


def test_registered_protocol_literals_are_allowed(sandbox):
    root, data = sandbox
    (root / 'cpp/src/example.cpp').write_text('auto s=QStringLiteral("输入协议");', encoding='utf-8')
    (data / 'non_ui_literals.json').write_text(json.dumps([{'path':'cpp/src/example.cpp','source':'输入协议','reason':'Fixed input protocol'}]), encoding='utf-8')
    assert checker.check(generated=False) == []


def test_python_locale_and_parameter_formatting(monkeypatch):
    monkeypatch.setattr(runtime, '_active', None)
    monkeypatch.setenv('FOLDERA_UI_LANGUAGE', 'ru-RU')
    assert runtime.locale() == 'ru'
    assert runtime.resolve_locale('zh_TW') == 'zh-Hant'
    assert runtime.resolve_locale('ja-JP') == 'ja'
    assert runtime.resolve_locale('unknown') == 'en'
    runtime.set_locale('en')
    assert 'chrome.exe' in runtime.text('python.browser_folder', 'chrome.exe')
    runtime.set_locale('zh-Hans')
    assert runtime.text('python.browser_folder', '%2') == '请选择包含 %2 的文件夹。'


def test_stale_generated_resources_are_blocked(sandbox, monkeypatch):
    from scripts import generate_i18n
    root, data = sandbox
    monkeypatch.setattr(generate_i18n, 'ROOT', root)
    monkeypatch.setattr(generate_i18n, 'DATA', data)
    assert any('Stale generated language resource' in e for e in checker.check())
