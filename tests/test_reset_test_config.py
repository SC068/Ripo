"""Only temporary test profiles are reset; originals and running sessions are protected."""
import os
from pathlib import Path
import pytest
from scripts.reset_test_config import reset_directory


def test_reset_keeps_a_complete_backup_and_leaves_library_alone(tmp_path):
    data=tmp_path/'profile';data.mkdir();(data/'settings.ini').write_text('custom settings');(data/'catalog.db').write_bytes(b'catalog');(data/'cache').mkdir();(data/'cache/layout.bin').write_bytes(b'layout')
    library=tmp_path/'library';library.mkdir();(library/'original.png').write_bytes(b'original')
    backup=reset_directory(data)
    assert not data.exists()
    assert (backup/'settings.ini').read_text()=='custom settings'
    assert (backup/'catalog.db').read_bytes()==b'catalog'
    assert (backup/'cache/layout.bin').read_bytes()==b'layout'
    assert (library/'original.png').read_bytes()==b'original'
    assert reset_directory(data) is None


def test_reset_refuses_live_or_unreadable_lock(tmp_path):
    data=tmp_path/'profile';data.mkdir();lock=data/'application.lock';lock.write_text(str(os.getpid())+'\nRipo\nhost\n')
    with pytest.raises(ValueError):reset_directory(data)
    assert lock.exists()
    lock.write_text('malformed')
    with pytest.raises(ValueError):reset_directory(data)
    assert data.exists()


def test_reset_can_backup_stale_state_and_rejects_protected_roots(tmp_path):
    data=tmp_path/'profile';data.mkdir();(data/'application.lock').write_text('12345\nRipo\nhost\n')
    backup=reset_directory(data,is_running=lambda pid:False)
    assert backup.exists() and not data.exists()
    with pytest.raises(ValueError):reset_directory(Path.home())


def test_reset_rejects_library_or_unrelated_directory(tmp_path):
    library=tmp_path/'library';library.mkdir();(library/'library.json').write_text('{}');(library/'settings.ini').write_text('test')
    with pytest.raises(ValueError):reset_directory(library)
    unrelated=tmp_path/'unrelated';unrelated.mkdir();(unrelated/'original.png').write_bytes(b'original')
    with pytest.raises(ValueError):reset_directory(unrelated)
    assert (unrelated/'original.png').read_bytes()==b'original'


def test_reset_keeps_the_selected_language_after_moving_settings(tmp_path,monkeypatch,capsys):
    from scripts import i18n_runtime
    from scripts.reset_test_config import main
    data=tmp_path/'profile';data.mkdir();(data/'settings.ini').write_text('[ui]\nlanguage=en\n')
    monkeypatch.setenv('FOLDERA_DATA_DIR',str(data));monkeypatch.delenv('FOLDERA_UI_LANGUAGE',raising=False);monkeypatch.setattr(i18n_runtime,'_active',None)
    assert main()==0
    output=capsys.readouterr().out
    assert 'Reset configuration' in output
    assert 'Configuration reset.' in output
    assert 'Previous configuration backed up to:' in output
