"""Build publication removes history without deleting the last usable runtime."""
import json

import pytest

from scripts.build_cpp import build_output


def publish(build, output):
    runtime = output / 'RelWithDebInfo'
    runtime.mkdir(parents=True, exist_ok=True)
    (runtime / 'foldera_native.dll').write_bytes(b'runtime')
    (build / 'current.json').write_text(
        json.dumps({'library': str(runtime / 'foldera_native.dll')}), encoding='utf-8')


def test_success_keeps_only_published_runtime_and_incremental_cache(tmp_path):
    build = tmp_path / 'build'
    old = build / 'bin' / ('a' * 16)
    publish(build, old)
    cache = build / 'objects.obj'
    cache.write_bytes(b'incremental cache')
    with build_output(build, 'b' * 16) as output:
        assert old.exists()
        publish(build, output)
    assert list((build / 'bin').iterdir()) == [output]
    assert cache.read_bytes() == b'incremental cache'


@pytest.mark.parametrize('first_build', [False, True])
def test_failure_discards_candidate_and_preserves_published_runtime(tmp_path, first_build):
    build = tmp_path / 'build'
    old = build / 'bin' / ('a' * 16)
    if not first_build:
        publish(build, old)
        original_manifest = (build / 'current.json').read_bytes()
    with pytest.raises(RuntimeError, match='compile failed'):
        with build_output(build, 'a' * 16) as output:
            output.mkdir(parents=True)
            (output / 'partial.dll').write_bytes(b'incomplete')
            raise RuntimeError('compile failed')
    assert not output.exists()
    if not first_build:
        assert old.is_dir()
        assert (build / 'current.json').read_bytes() == original_manifest
    else:
        assert not (build / 'current.json').exists()


def test_redirected_output_cannot_delete_external_files(tmp_path):
    build = tmp_path / 'build'
    directory = build / 'bin'
    directory.mkdir(parents=True)
    outside = tmp_path / 'external'
    outside.mkdir()
    protected = outside / 'keep.txt'
    protected.write_bytes(b'keep')
    link = directory / ('a' * 16)
    try:
        link.symlink_to(outside, target_is_directory=True)
    except OSError:
        pytest.skip('Directory symlinks are unavailable')
    with pytest.raises(RuntimeError, match='redirected native build'):
        with build_output(build, 'b' * 16) as output:
            publish(build, output)
    assert protected.read_bytes() == b'keep'
    assert (output / 'RelWithDebInfo/foldera_native.dll').exists()
