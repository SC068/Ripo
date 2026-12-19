"""Frozen-helper boundaries: restore DLL state and never leak it to system browsers."""
import os
import subprocess
import ctypes
from ctypes import wintypes
import pytest
from scripts import external_process as external


def directory_api():
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.GetDllDirectoryW.argtypes=(wintypes.DWORD,wintypes.LPWSTR)
    kernel.SetDllDirectoryW.argtypes=(wintypes.LPCWSTR,)
    def get():
        buffer=ctypes.create_unicode_buffer(32768)
        kernel.GetDllDirectoryW(len(buffer),buffer)
        return buffer.value
    return kernel,get


@pytest.mark.parametrize('fail',[False,True])
def test_external_launch_clears_dll_search_and_restores_it(tmp_path,monkeypatch,fail):
    kernel,get=directory_api();before=get()
    assert kernel.SetDllDirectoryW(str(tmp_path))
    monkeypatch.setenv('_PYI_APPLICATION_HOME_DIR',str(tmp_path))
    monkeypatch.setenv('QT_PLUGIN_PATH','bundled-plugins')
    monkeypatch.setenv('PYTHONHOME','bundled-python')
    monkeypatch.setenv('RIPO_PROBE_KEEP','preserved')
    def launch(command,**kwargs):
        assert get()==''
        assert kwargs['env']['RIPO_PROBE_KEEP']=='preserved'
        assert all(key not in kwargs['env'] for key in ('_PYI_APPLICATION_HOME_DIR','QT_PLUGIN_PATH','PYTHONHOME'))
        if fail:raise OSError('probe failure')
        return 'started'
    monkeypatch.setattr(subprocess,'Popen',launch)
    try:
        if fail:
            with pytest.raises(OSError):external.start_external(['chrome.exe','--new-window','chrome://extensions/'])
        else:assert external.start_external(['chrome.exe'])=='started'
        assert get()==str(tmp_path)
    finally:kernel.SetDllDirectoryW(before or None)
