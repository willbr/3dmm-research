"""Build real chunky input, including nested-header invalidation and failures."""
import argparse
import hashlib
import pathlib
import shutil
import subprocess
import time


def compiler_file_inputs(chomp, root):
    root.mkdir(parents=True, exist_ok=True)
    payload = bytes(range(256)) * 16 + b"\x13"
    (root / "payload.bin").write_bytes(payload)
    (root / "empty.bin").write_bytes(b"")
    cursor = pathlib.Path(__file__).resolve().parents[1] / "src/studio/cur/default.cur"
    shutil.copyfile(cursor, root / "cursor.cur")
    source = ("// " + "padding " * 14 + "\n") * 24 + '''CHUNK('DATA', 1)
FILE "payload.bin"
FILE "empty.bin"
ENDCHUNK
CHUNK('CURS', 2)
CURSOR "cursor.cur"
ENDCHUNK
CHUNK('SUBF', 3)
SUBFILE
CHUNK('TEXT', 4)
BYTE 70 81 92
ENDCHUNK
CHUNK('NEST', 8)
PARENT('TEXT', 4, 2)
SUBFILE
CHUNK('LEAF', 1)
BYTE 12 23 34
ENDCHUNK
ENDCHUNK
ENDCHUNK
CHUNK('SUBF', 4)
PACK
SUBFILE
CHUNK('TEXT', 5)
FILE "packed.bin"
ENDCHUNK
ENDCHUNK
CHUNK('SUBF', 6)
SUBFILE
ENDCHUNK
'''
    source = source.replace("\n", "\r\n")
    (root / "packed.bin").write_bytes(b"packed forest data\0" * 256)
    archives = []
    for name, content in [
        ("ansi", source.encode("ascii")),
        ("utf16le", b"\xff\xfe" + source.encode("utf-16-le")),
        ("utf16be", b"\xfe\xff" + source.encode("utf-16-be")),
    ]:
        (root / f"{name}.cht").write_bytes(content)
        subprocess.run([chomp, f"{name}.cht", f"{name}.chk"], cwd=root, check=True, capture_output=True)
        archives.append((root / f"{name}.chk").read_bytes())
    assert archives[0] == archives[1] == archives[2]
    assert payload in archives[0]

    (root / "broken.cur").write_bytes(b"\0\0\2\0")
    for name, failing_source in [
        ("missing-file", 'CHUNK(\'DATA\', 1)\nFILE "missing.bin"\nENDCHUNK\n'),
        ("broken-cursor", 'CHUNK(\'CURS\', 2)\nCURSOR "broken.cur"\nENDCHUNK\n'),
    ]:
        (root / f"{name}.cht").write_text(failing_source, encoding="ascii")
        archive = root / f"{name}.chk"
        result = subprocess.run([chomp, f"{name}.cht", archive.name], cwd=root, capture_output=True)
        assert result.returncode != 0 and not archive.exists(), result.stderr


def decompiler_named_output(chomp, root):
    listing = root / "listing.cht"
    command = [chomp, "-d", "ansi.chk", listing.name]
    subprocess.run(command, cwd=root, check=True, capture_output=True)
    expected = listing.read_bytes()
    plain = expected.split(b"CHUNK('SUBF', 3,", 1)[1].split(b"ENDCHUNK", 1)[0]
    packed = expected.split(b"CHUNK('SUBF', 4,", 1)[1].split(b"ENDCHUNK", 1)[0]
    assert b"PREPACKED" not in plain and b"PREPACKED" in packed
    assert b"0x0C 0x17 0x22" in plain, "The uncompressed listing lost the nested leaf bytes"
    listing.write_bytes(expected + b"\xff" * 1024)
    subprocess.run(command, cwd=root, check=True, capture_output=True)
    assert listing.read_bytes() == expected, "The decompiler did not truncate the previous listing"
    result = subprocess.run([chomp, "-d", "ansi.chk", "missing-dir/listing.cht"], cwd=root, capture_output=True)
    assert result.returncode != 0, "The decompiler accepted an unavailable destination"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cmake")
    parser.add_argument("compiler")
    parser.add_argument("chomp")
    parser.add_argument("module", type=pathlib.Path)
    parser.add_argument("artifacts", type=pathlib.Path)
    parser.add_argument("--msvc", default="")
    args = parser.parse_args()
    root = args.artifacts.resolve() / "project with spaces"
    root.mkdir(parents=True, exist_ok=True)
    (root / "include").mkdir(exist_ok=True)
    (root / "include" / "outer.chh").write_text('#include "inner.chh"\n', encoding="utf-8")
    header = root / "include" / "inner.chh"
    header.write_text("#define VALUE 21\n", encoding="utf-8")
    source = root / "fixture.cht"
    source.write_text('''#include "include/outer.chh"
#if SELECT_VALUE != 20
#error Target compile definitions did not reach the preprocessor
#endif
CHUNK('TEST', 1, "pipeline fixture")
BYTE VALUE
ENDCHUNK
''', encoding="utf-8")
    module = args.module.resolve().as_posix()
    compiler = pathlib.Path(args.compiler).resolve().as_posix()
    chomp = pathlib.Path(args.chomp).resolve().as_posix()
    (root / "CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.22)
project(ChompPipeline NONE)
set(CMAKE_CXX_COMPILER "{compiler}")
set(MSVC "{args.msvc}")
set(CHOMP_EXECUTABLE "{chomp}" CACHE FILEPATH "")
include("{module}")
add_custom_target(resources)
set_property(TARGET resources PROPERTY COMPILE_DEFINITIONS SELECT_VALUE=20)
target_chomp_sources(resources "${{CMAKE_CURRENT_SOURCE_DIR}}/fixture.cht")
''', encoding="utf-8")
    build = root / "build with spaces"
    subprocess.run([args.cmake, "-S", str(root), "-B", str(build), "-G", "Ninja"], check=True)
    command = [args.cmake, "--build", str(build), "--target", "resources"]
    subprocess.run(command, check=True)
    output = build / "3dmovie" / "fixture.chk"
    original = hashlib.sha256(output.read_bytes()).digest()
    timestamp = output.stat().st_mtime_ns
    subprocess.run(command, check=True)
    assert output.stat().st_mtime_ns == timestamp, "Unchanged inputs rebuilt the archive"
    time.sleep(0.02)
    header.write_text("#define VALUE 22\n", encoding="utf-8")
    subprocess.run(command, check=True)
    assert hashlib.sha256(output.read_bytes()).digest() != original, "Nested include edit did not rebuild the archive"
    source.write_text("THIS_IS_NOT_A_CHUNK\n", encoding="utf-8")
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    assert result.returncode != 0, "A failed chunky compilation reported success"
    file_inputs = args.artifacts.resolve() / "compiler file inputs"
    compiler_file_inputs(chomp, file_inputs)
    decompiler_named_output(chomp, file_inputs)
    print("Chomp pipeline: target definitions, paths with spaces, no-op build, nested includes and failure propagation passed")
    print("Chomp file input: matching ANSI and UTF-16 archives, binary and cursor imports, and subfile output")
    print("Chomp file output: same listing after truncation, unavailable destination rejected")


if __name__ == "__main__":
    main()
