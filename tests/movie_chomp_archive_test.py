from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def test(executable, folder):
    def run(*args):
        return subprocess.run([executable, *args], cwd=folder, capture_output=True, timeout=10)

    (folder / 'movie.bin').write_bytes(struct.pack('<4H', 1, 0x0303, 2, 2))
    (folder / 'roll-call.bin').write_bytes(struct.pack('<2H4I', 1, 0x0303, 4, 0, 0, 0xffffffff))
    (folder / 'input.cht').write_text(
        'CHUNK(\'MVIE\', 7, "Archive title") FILE "movie.bin" ENDCHUNK\n'
        'CHUNK(\'GST \', 1) PARENT(\'MVIE\', 7, 0) FILE "roll-call.bin" ENDCHUNK\n',
        encoding='ascii',
    )
    compiled = run('-c', 'input.cht', 'named movie.3mm')
    assert compiled.returncode == 0, compiled
    archive = folder / 'named movie.3mm'
    original = archive.read_bytes()

    listed = run('-d', archive.name)
    assert listed.returncode == 0 and not listed.stderr, listed
    assert b'\tname="Archive title",' in listed.stdout.splitlines(), listed
    assert archive.read_bytes() == original

    reordered = run('-c', archive.name, '-M', '-D')
    assert (reordered.returncode, reordered.stdout, reordered.stderr) == (0, listed.stdout, b''), reordered
    for option in ('-', '-dd'):
        rejected = run('-d', archive.name, option)
        assert rejected.returncode == 1 and not rejected.stdout, rejected
        assert b'Bad command line option' in rejected.stderr, rejected
    excess = run('-d', archive.name, 'listing.txt', 'extra.txt')
    assert excess.returncode == 1 and not excess.stdout, excess
    assert b'Too many files specified' in excess.stderr, excess

    output = folder / 'movie listing.txt'
    output.write_bytes(b'x' * (len(listed.stdout) + 100))
    redirected = run('-d', archive.name, output.name)
    assert redirected.returncode == 0 and not redirected.stdout and not redirected.stderr, redirected
    assert output.read_bytes() == listed.stdout

    same_file = run('-d', archive.name, archive.name)
    assert same_file.returncode == 1 and not same_file.stdout, same_file
    assert b"Couldn't create destination file" in same_file.stderr, same_file
    assert archive.read_bytes() == original

    (folder / 'empty.3mm').touch()
    for invalid in ('empty.3mm', 'missing.3mm'):
        rejected = run('-d', invalid)
        assert rejected.returncode == 1 and not rejected.stdout, rejected
        assert b"Couldn't open source file as a chunky file" in rejected.stderr, rejected


if __name__ == '__main__':
    executable = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix='movie-chomp-archive-') as temporary:
        test(executable, Path(temporary))
