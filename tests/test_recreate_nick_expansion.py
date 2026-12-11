"""Headless reconstruction tests; only programmatically generated fixtures."""

import argparse
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import warnings
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("nick_import", ROOT / "tools/recreate_nick_expansion.py")
nick = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(nick)
CONVERTER = ROOT / "build/studio-portable-x64" / ("nick-expansion.exe" if os.name == "nt" else "nick-expansion")
FIXTURES = CONVERTER.with_name("nick-expansion-test.exe" if os.name == "nt" else "nick-expansion-test")
STUDIO_PACKS = None


def record(name, sector, size, directory=False):
    name = name if isinstance(name, bytes) else name.encode("ascii")
    result = bytearray(33 + len(name) + (len(name) % 2 == 0))
    result[0] = len(result)
    struct.pack_into("<I", result, 2, sector)
    struct.pack_into(">I", result, 6, sector)
    struct.pack_into("<I", result, 10, size)
    struct.pack_into(">I", result, 14, size)
    result[25] = 2 if directory else 0
    result[28:32] = b"\x01\x00\x00\x01"
    result[32] = len(name)
    result[33:33 + len(name)] = name
    return result


def make_iso(path, sources, folder="NICK3D"):
    image = bytearray(128 * nick.SECTOR)
    descriptor = bytearray(nick.SECTOR)
    descriptor[:7] = b"\x01CD001\x01"
    struct.pack_into("<I", descriptor, 80, 128)
    struct.pack_into(">I", descriptor, 84, 128)
    descriptor[128:132] = b"\x00\x08\x08\x00"
    descriptor[156:190] = record(b"\0", 20, nick.SECTOR, True)
    image[16 * nick.SECTOR:17 * nick.SECTOR] = descriptor
    root = record(b"\0", 20, nick.SECTOR, True) + record(folder, 21, nick.SECTOR, True)
    image[20 * nick.SECTOR:20 * nick.SECTOR + len(root)] = root
    entries = bytearray()
    sector = 22
    for name, data in sources.items():
        entries.extend(record(name + ";1", sector, len(data)))
        image[sector * nick.SECTOR:sector * nick.SECTOR + len(data)] = data
        sector += (len(data) + nick.SECTOR - 1) // nick.SECTOR
    if sector > 128:
        raise ValueError("Synthetic disc fixture is too large")
    image[21 * nick.SECTOR:21 * nick.SECTOR + len(entries)] = entries
    path.write_bytes(image)


class PrimitiveTests(unittest.TestCase):
    def test_residual_modes_and_different_dimensions(self):
        rng = random.Random(37)
        for source_size, target_size in [(0, 10), (10, 4), (10, 20), (10000, 10000)]:
            source, target = rng.randbytes(source_size), rng.randbytes(target_size)
            for mode in ("xor", "add"):
                self.assertEqual(nick.restore(source, nick.residual(source, target, mode), mode), target)
        with self.assertRaises(ValueError):
            nick.restore(b"a", b"b", "unknown")

    def test_image_identities_cannot_address_geometry_or_paths(self):
        self.assertTrue(nick.IMAGE_NAME.fullmatch("9-544d4150-00000001.bin"))
        for name in ["../escape", "0-424d444c-00000001.bin", "10-544d4150-00000001.bin"]:
            self.assertFalse(nick.IMAGE_NAME.fullmatch(name))


@unittest.skipUnless(CONVERTER.exists() and FIXTURES.exists(), "Build nick-expansion and nick-expansion-test")
class ReconstructionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        subprocess.run([str(FIXTURES), "--fixtures", str(self.root)], check=True, capture_output=True)
        self.reference = self.root / "reference"
        self.iso, self.base_iso = self.root / "nick.iso", self.root / "base.iso"
        self.sources = {p.name: p.read_bytes() for p in (self.root / "disc").iterdir()}
        make_iso(self.iso, self.sources)
        make_iso(self.base_iso, {"3DMOVIE.CHK": (self.root / "base.chk").read_bytes()}, "3DMOVIE")
        self.fixups, self.output = self.root / "fixups.zip", self.root / "output"
        quiet = mock.patch.object(nick, "run", side_effect=lambda converter, *args:
                                  subprocess.run([str(converter), *map(str, args)], check=True, capture_output=True))
        quiet.start()
        self.addCleanup(quiet.stop)

    def build(self):
        with contextlib.redirect_stdout(io.StringIO()):
            nick.build_fixups(self.iso, self.base_iso, CONVERTER, self.reference, self.fixups)

    def convert(self):
        with contextlib.redirect_stdout(io.StringIO()):
            nick.import_expansion(self.iso, self.base_iso, CONVERTER, self.fixups, self.output)

    def import_studio_pack(self):
        return subprocess.run([str(STUDIO_PACKS), "--nick-fixture", str(self.iso), str(self.base_iso),
                               str(self.fixups), str(self.reference), str(self.root / "studio")],
                              capture_output=True, text=True)

    def studio_rejects(self, message):
        studio = self.import_studio_pack()
        self.assertNotEqual(studio.returncode, 0)
        self.assertIn(message, studio.stderr)
        self.assertFalse(list((self.root / "studio").glob("run-*/store/.imports/*")))
        self.assertFalse(list((self.root / "studio").glob("run-*/store/.pending/*")))

    def rewrite_fixups(self, modify):
        with zipfile.ZipFile(self.fixups) as archive:
            members = {name: archive.read(name) for name in archive.namelist()}
        modify(members)
        with zipfile.ZipFile(self.fixups, "w") as archive:
            for name, data in members.items():
                nick.zip_write(archive, name, data)

    def modify_manifest(self, modify):
        def update(members):
            manifest = json.loads(members["manifest.json"])
            modify(manifest)
            members["manifest.json"] = json.dumps(manifest).encode()
        self.rewrite_fixups(update)

    def force_residual_modes(self):
        predictors = self.root / "predictors"
        predictors.mkdir()
        nick.run(CONVERTER, "export-images", self.root / "baseline", predictors)

        def update(members):
            manifest = json.loads(members["manifest.json"])
            rows = [row for row in manifest["images"] if "mode" in row]
            self.assertEqual(len(rows), 2)
            modes = set()
            for row in rows:
                name = row["name"]
                predictor = (predictors / name).read_bytes()
                expected = (self.root / "images" / name).read_bytes()
                self.assertNotEqual(len(predictor), len(expected))
                mode = "xor" if len(predictor) > len(expected) else "add"
                modes.add(mode)
                delta = nick.residual(predictor, expected, mode)
                row.update(mode=mode, delta_sha256=nick.digest(delta))
                members["images/" + name] = delta
            self.assertEqual(modes, {"xor", "add"})
            members["manifest.json"] = json.dumps(manifest).encode()
        self.rewrite_fixups(update)

    def test_historical_chunks_match_after_reopening(self):
        before_iso, before_base = self.iso.read_bytes(), self.base_iso.read_bytes()
        before_reference = {p.name: p.read_bytes() for p in self.reference.iterdir()}
        self.build()
        self.convert()
        subprocess.run([str(CONVERTER), "compare", str(self.output), str(self.reference)], check=True, capture_output=True)
        if STUDIO_PACKS:
            self.force_residual_modes()
            studio = self.import_studio_pack()
            self.assertEqual(studio.returncode, 0, studio.stdout + studio.stderr)
        self.assertEqual(self.iso.read_bytes(), before_iso)
        self.assertEqual(self.base_iso.read_bytes(), before_base)
        self.assertEqual(before_reference, {p.name: p.read_bytes() for p in self.reference.iterdir()})
        self.assertEqual({p.name for p in self.output.iterdir()}, {name for _, name in nick.FILES} | {"reconstruction.json"})

    def test_fixups_contain_only_two_changed_images(self):
        self.build()
        with zipfile.ZipFile(self.fixups) as archive:
            manifest = nick.read_manifest(archive)
            self.assertEqual(len([row for row in manifest["images"] if "mode" in row]), 2)
            self.assertEqual(len(archive.namelist()), 3)

    def test_fixups_are_deterministic(self):
        self.build()
        first = self.fixups.read_bytes()
        self.fixups.unlink()
        self.build()
        self.assertEqual(self.fixups.read_bytes(), first)

    def test_import_needs_no_reference(self):
        self.build()
        self.assertEqual(self.reference.resolve().parent, self.root.resolve())
        shutil.rmtree(self.reference)  # Synthetic files owned by this TemporaryDirectory.
        self.convert()
        self.assertTrue(json.loads((self.output / "reconstruction.json").read_text())["historical_decoded_images_verified"])

    def test_non_image_difference_cannot_be_hidden_by_fixups(self):
        path = self.reference / "NICKMTRLS.3CN"
        data = path.read_bytes()
        self.assertEqual(data.count(b"\x01\x03\x05\x07"), 1)
        path.write_bytes(data.replace(b"\x01\x03\x05\x07", b"\x01\x03\x05\x08"))
        with self.assertRaisesRegex(ValueError, "non-image"):
            self.build()
        self.assertFalse(self.fixups.exists())

    def test_wrong_iso_publishes_nothing(self):
        self.build()
        self.sources["SNDS.3CN"] = self.sources["SNDS.3CN"].replace(b"\x01\x03\x05\x07", b"\x01\x03\x05\x08")
        make_iso(self.iso, self.sources)
        with self.assertRaisesRegex(ValueError, "ISO content"):
            self.convert()
        self.assertFalse(self.output.exists())
        self.assertFalse(list(self.root.glob(".nick-import-*")))
        if STUDIO_PACKS:
            self.studio_rejects("The selected discs do not match these image fixups")

    def test_damaged_residual_is_rejected(self):
        self.build()
        def change(members):
            name = next(name for name in members if name.startswith("images/"))
            data = members[name]
            members[name] = bytes([data[0] ^ 1]) + data[1:]
        self.rewrite_fixups(change)
        with self.assertRaisesRegex(ValueError, "Damaged image correction"):
            self.convert()
        self.assertFalse(self.output.exists())
        if STUDIO_PACKS:
            self.studio_rejects("Damaged image residual")

    def test_studio_checks_predictor_digest(self):
        if not STUDIO_PACKS:
            self.skipTest("Studio pack importer unavailable")
        self.build()
        self.modify_manifest(lambda manifest: next(row for row in manifest["images"] if "mode" in row)
                             .update(source_sha256="0" * 64))
        self.studio_rejects("Image predictor does not match the fixups")

    def test_historical_image_hash_is_required(self):
        self.build()
        self.modify_manifest(lambda manifest: next(row for row in manifest["images"] if "mode" in row)
                             .update(sha256="0" * 64))
        with self.assertRaisesRegex(ValueError, "Historical image verification"):
            self.convert()
        self.assertFalse(self.output.exists())
        if STUDIO_PACKS:
            self.studio_rejects("Historical image verification failed")

    def test_rules_and_metadata_digest_are_required(self):
        self.build()
        self.modify_manifest(lambda manifest: manifest.update(non_image_state_sha256="0" * 64))
        with self.assertRaisesRegex(ValueError, "non-image"):
            self.convert()
        self.assertFalse(self.output.exists())
        if STUDIO_PACKS:
            self.studio_rejects("Chunk conversion changed non-image data or metadata")

    def test_studio_checks_reconstructed_image_set(self):
        if not STUDIO_PACKS:
            self.skipTest("Studio pack importer unavailable")
        self.build()
        self.modify_manifest(lambda manifest: manifest["images"].append(
            dict(name="9-544d4150-ffffffff.bin", size=1, sha256="0" * 64)))
        self.studio_rejects("Image identities differ from the fixup package")

    def test_paths_and_non_image_chunk_types_are_refused(self):
        self.build()
        self.modify_manifest(lambda manifest: manifest["images"][0].update(name="0-424d444c-00000001.bin"))
        with self.assertRaisesRegex(ValueError, "image chunk identity"):
            self.convert()
        self.assertFalse(self.output.exists())
        if STUDIO_PACKS:
            self.studio_rejects("Invalid image chunk identity, size or digest")

    def test_studio_manifest_admission(self):
        if not STUDIO_PACKS:
            self.skipTest("Studio pack importer unavailable")
        self.build()
        original = self.fixups.read_bytes()
        image_error = "Invalid image chunk identity, size or digest"
        for edit, diagnostic in (
            (lambda m: m["images"].append({"name": m["images"][0]["name"]}), image_error),
            (lambda m: m["images"][0].update(size=1 << 32), image_error),
            (lambda m: m["images"][0].update(sha256="A" * 64), image_error),
            (lambda m: m["images"][0].update(mode="multiply"), "Invalid image residual"),
        ):
            self.fixups.write_bytes(original)
            self.modify_manifest(edit)
            self.studio_rejects(diagnostic)

        def replace_member(members):
            name = next(name for name in members if name.startswith("images/"))
            members["images/replacement.bin"] = members.pop(name)
        self.fixups.write_bytes(original)
        self.rewrite_fixups(replace_member)
        self.studio_rejects("Unexpected or oversized image fixup members")

        def oversized(members):
            manifest = json.loads(members.pop("manifest.json"))
            members.clear()
            manifest["images"] = []
            for index, size in enumerate([128 * 1024 * 1024] * 4 + [1]):
                name = f"{index}-474c4352-00000000.bin"
                manifest["images"].append(dict(name=name, size=size, sha256="0" * 64, mode="xor",
                                               source_sha256="0" * 64, delta_sha256="0" * 64))
                members["images/" + name] = b"\0"
            members["manifest.json"] = json.dumps(manifest).encode()
        self.fixups.write_bytes(original)
        self.rewrite_fixups(oversized)
        self.studio_rejects("Unexpected or oversized image fixup members")

    def test_studio_fixup_manifest_preserves_json_field_semantics(self):
        if not STUDIO_PACKS:
            self.skipTest("Build studio-packs-test")
        self.build()

        def edit(members):
            manifest = members["manifest.json"].rstrip()
            manifest = manifest.replace(b'"schema":', b'"schema": false, "sch\\u0065ma":', 1)
            manifest = manifest.replace(b'"ACTOR.NTH":', b'"ACTOR.NTH": {}, "\\u0041CTOR.NTH":', 1)
            manifest = manifest.replace(b'"size":', b'"size": 1.0, "s\\u0069ze":', 1)
            manifest = manifest[:-1] + br', "ignored": "\u0000\ud834\udd1e"}'
            members["manifest.json"] = b"\xef\xbb\xbf" + manifest + b"\0trailing bytes"

        self.rewrite_fixups(edit)
        studio = self.import_studio_pack()
        self.assertEqual(studio.returncode, 0, studio.stderr)

    def test_studio_fixup_manifest_diagnostics(self):
        if not STUDIO_PACKS:
            self.skipTest("Build studio-packs-test")
        self.build()
        original = self.fixups.read_bytes()
        invalid_image = "Invalid image chunk identity, size or digest"
        wrong_source = "The selected discs do not match these image fixups"
        cases = [
            (lambda doc: doc.pop("schema"), "key 'schema' not found"),
            (lambda doc: doc.update(rules=False), "Unsupported image fixup package"),
            (lambda doc: doc.pop("images"), "key 'images' not found"),
            (lambda doc: doc["images"].__setitem__(0, []), "cannot use at() with array"),
            (lambda doc: doc["images"][0].update(name=None), "type must be string, but is null"),
            (lambda doc: doc["images"][0].pop("size"), "key 'size' not found"),
            (lambda doc: doc["images"][0].update(mode=None), "Invalid image residual"),
            (lambda doc: doc["inputs"].update({"ACTOR.NTH\0": doc["inputs"]["ACTOR.NTH"]}), wrong_source),
            (lambda doc: doc.update(inputs=[], images=[None]), wrong_source),
        ]
        cases.extend((lambda doc, size=size: doc["images"][0].update(size=size), invalid_image)
                     for size in (False, -1, 0, 4.0, 2**32, 2**64 - 1, 2**64))
        for modify, diagnostic in cases:
            self.fixups.write_bytes(original)
            self.modify_manifest(modify)
            self.studio_rejects(diagnostic)

        for raw in (b'{"schema":', br'{"ignored":"\ud800"}', b'{"ignored":1e400}', b'{"ignored":"\xff"}'):
            self.fixups.write_bytes(original)
            self.rewrite_fixups(lambda members: members.update({"manifest.json": raw}))
            self.studio_rejects("Invalid image fixup manifest JSON")

    def test_studio_fixup_zip_diagnostics(self):
        if not STUDIO_PACKS:
            self.skipTest("Studio pack importer unavailable")
        self.fixups.write_bytes(b"not a ZIP")
        self.studio_rejects("Cannot read image fixups ZIP")

        with zipfile.ZipFile(self.fixups, "w") as archive:
            archive.writestr("other.json", b"{}")
        self.studio_rejects("Missing image fixup member")

        with zipfile.ZipFile(self.fixups, "w") as archive:
            archive.writestr("manifest.json", b"{}")
            with warnings.catch_warnings():
                warnings.simplefilter("ignore", UserWarning)
                archive.writestr("manifest.json", b"{}")
        self.studio_rejects("Invalid or duplicate image fixup member")

        with zipfile.ZipFile(self.fixups, "w") as archive:
            archive.writestr("images/", b"")
        self.studio_rejects("Invalid or duplicate image fixup member")

        with zipfile.ZipFile(self.fixups, "w") as archive:
            archive.writestr("manifest.json", b"{}")
        data = bytearray(self.fixups.read_bytes())
        central = data.index(zipfile.stringCentralDir)
        struct.pack_into("<H", data, 6, 1)  # Local entry encrypted flag.
        struct.pack_into("<H", data, central + 8, 1)
        self.fixups.write_bytes(data)
        self.studio_rejects("Invalid or duplicate image fixup member")

        with zipfile.ZipFile(self.fixups, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("manifest.json", b" " * (8 * 1024 * 1024 + 1))
        self.studio_rejects("Image fixup member is too large")

        payload = b"synthetic manifest payload"
        with zipfile.ZipFile(self.fixups, "w", compression=zipfile.ZIP_STORED) as archive:
            archive.writestr("manifest.json", payload)
        data = bytearray(self.fixups.read_bytes())
        data[data.index(payload)] ^= 1
        self.fixups.write_bytes(data)
        self.studio_rejects("Damaged image fixup member")

    def test_studio_reads_expansion_and_base_discs_before_fixups(self):
        if not STUDIO_PACKS:
            self.skipTest("Studio pack importer unavailable")
        make_iso(self.iso, {name: data for name, data in self.sources.items() if name != "NICK3D.CHK"})
        make_iso(self.base_iso, {}, "3DMOVIE")
        self.studio_rejects("Missing or invalid ISO file: NICK3D.CHK")
        make_iso(self.iso, self.sources)
        self.studio_rejects("Missing or invalid ISO file: 3DMOVIE.CHK")
        make_iso(self.base_iso, {"3DMOVIE.CHK": (self.root / "base.chk").read_bytes()}, "3DMOVIE")
        self.fixups.write_bytes(b"not a ZIP")
        self.studio_rejects("Cannot read image fixups ZIP")

    def test_studio_doraemon_import_uses_catalogue_order(self):
        if not STUDIO_PACKS:
            self.skipTest("Studio pack importer unavailable")
        names = ["DORAACTR.3TH", "DORABKGD.3CN", "DORABKGD.3TH", "DORAPROP.3CN",
                 "DORAPROP.3TH", "DORASNDS.3CN", "DORASNDS.3TH", "DORATMPL.3CN"]
        dora = self.root / "dora.iso"
        scratch = self.root / "dora-studio"

        def stage(sources):
            make_iso(dora, sources, "CONTENTS")
            return subprocess.run([str(STUDIO_PACKS), "--dora", str(dora), str(scratch)],
                                  capture_output=True, text=True)

        archives = sorted(self.reference.glob("NICK*"))
        self.assertGreaterEqual(len(archives), len(names))
        sources = {name: archive.read_bytes() for name, archive in zip(reversed(names), archives)}
        trial = stage(sources)
        self.assertEqual(trial.returncode, 0, trial.stdout + trial.stderr)
        self.assertIn("all eight imported archives match", trial.stdout)
        del sources[names[7]]
        del sources[names[3]]
        trial = stage(sources)
        self.assertNotEqual(trial.returncode, 0)
        self.assertIn("Missing or invalid ISO file: DORAPROP.3CN", trial.stderr)
        self.assertFalse(list(scratch.glob("run-*/store/.imports/*")))
        self.assertFalse(list(scratch.glob("run-*/store/.pending/*")))

    def test_existing_files_are_preserved(self):
        self.build()
        original = self.fixups.read_bytes()
        with self.assertRaisesRegex(ValueError, "already exists"):
            self.build()
        self.assertEqual(self.fixups.read_bytes(), original)
        self.output.mkdir()
        marker = self.output / "keep"
        marker.write_bytes(b"original")
        with self.assertRaisesRegex(ValueError, "already exists"):
            self.convert()
        self.assertEqual(marker.read_bytes(), b"original")

    def test_iso_validation(self):
        self.iso.write_bytes(self.iso.read_bytes()[:17 * nick.SECTOR])
        with self.assertRaisesRegex(ValueError, "Truncated"):
            nick.Disc(self.iso)
        make_iso(self.iso, self.sources)
        data = bytearray(self.iso.read_bytes())
        data[16 * nick.SECTOR + 84] ^= 1
        self.iso.write_bytes(data)
        with self.assertRaisesRegex(ValueError, "Inconsistent"):
            nick.Disc(self.iso)
        make_iso(self.iso, {})
        with nick.Disc(self.iso) as disc, self.assertRaisesRegex(ValueError, "Missing"):
            disc.files("NICK3D", [name for name, _ in nick.FILES])
        with nick.Disc(self.iso) as disc, self.assertRaisesRegex(ValueError, "Unsafe"):
            disc.record(record("../escape", 22, 10))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("--converter", type=Path)
    parser.add_argument("--fixtures", type=Path)
    parser.add_argument("--studio-packs", type=Path)
    args, rest = parser.parse_known_args()
    if args.converter and args.fixtures:
        CONVERTER, FIXTURES = args.converter.resolve(), args.fixtures.resolve()
        ReconstructionTests.__unittest_skip__ = False
    if args.studio_packs:
        STUDIO_PACKS = args.studio_packs.resolve()
    unittest.main(argv=[sys.argv[0], *rest])
