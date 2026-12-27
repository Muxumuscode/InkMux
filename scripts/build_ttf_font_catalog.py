#!/usr/bin/env python3
"""Build the TrueType/OpenType font downloads for readers with scalable fonts.

CrossInk's Download Fonts offers .cpfont packs: one bitmap file per point size,
8 to 20 pt. Readers built with CROSSINK_SCALABLE_FONTS draw static .ttf and
.otf faces at any size, which on a dense panel such as the Metalio E-Ink 4
Plus's is what makes the larger sizes possible. This writes the same families
CrossInk offers (lib/EpdFont/scripts/sd-fonts.yaml) as outline faces, then the
families of scripts/ttf-font-collections.yaml, which other people publish as
static faces, plus the catalog the reader reads, to a folder that can be served
as static files:

    fonts.json                         the catalog (manifest version 1)
    snapshots/<name>/<face files>      every face of every family, one folder
    snapshots/<name>/SHA256SUMS        the SHA-256 of every face
    snapshots/<name>/licenses/<Family>/  the family's license and SOURCES.txt

The firmware finds the catalog through FONT_MANIFEST_URL (see the Metalio
E-Ink 4 Plus environment in platformio.ini); the catalog's "baseUrl" names the
snapshot folder the faces come from. A snapshot that exists is never
rewritten: a new set of faces is a new snapshot, and fonts.json moves to it.
The catalog has one folder for all faces, so a new snapshot holds every
family again. A family the catalog already offers is carried over from the
snapshot it is in, byte for byte with its licenses folder, and not made again:
its sources may have moved on and fontTools stamps the time into an instance,
and a face that differs by one byte is an update to every reader that has it.
--refresh <family> makes one again from its sources, --refresh-all every one.

How each face is made:

* A static source is copied byte for byte.
* A variable source is instanced with fontTools at the axis values
  sd-fonts.yaml pins for that style (Bitter's Regular is weight 500, as in
  CrossInk's packs), and named as the static style it now is. None of these
  families reserves the name it is published under here.
* A style whose source does not match it is left out rather than faked: Lexend
  Deca has no bold italic, and CrossInk's packs draw it with the upright bold.
* Two faces that the reader would take for the same style are an error. The
  reader knows a face's style from its weight and italic flag, or from
  "Italic"/"Oblique" in its file name (HalScalableFont::inspectFile).

The reader's limits are checked here as well: a face of at most 2 MiB, a family
of at most 6 MiB, no variable font left.

Needs fontTools and PyYAML (pip install fonttools pyyaml). Network access is
needed to fetch the sources; --cache keeps them between runs.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import shutil
import sys
import time
import urllib.parse
import urllib.request
import zipfile
import zlib
from pathlib import Path, PurePosixPath

import yaml
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_CONFIG = ROOT / "lib" / "EpdFont" / "scripts" / "sd-fonts.yaml"
DEFAULT_COLLECTIONS = ROOT / "scripts" / "ttf-font-collections.yaml"
FONTS_MANIFEST_VERSION = 1

# HalScalableFont::MaxFileBytes and MaxFamilyBytes.
MAX_FACE_BYTES = 2 * 1024 * 1024
MAX_FAMILY_BYTES = 6 * 1024 * 1024
# HalScalableFont::Info::family holds 63 characters.
MAX_FAMILY_NAME = 63

STYLE_NAMES = {"regular": "Regular", "bold": "Bold", "italic": "Italic", "bolditalic": "BoldItalic"}
RIBBI_NAMES = {"regular": "Regular", "bold": "Bold", "italic": "Italic", "bolditalic": "Bold Italic"}

LICENSE_NAMES = ["OFL.txt", "OFL-1.1.txt", "LICENSE.txt", "LICENSE.md", "LICENSE", "LICENCE.txt", "OFL.md"]
# Where a license is not next to the source or at its repository's root.
LICENSE_OVERRIDES = {
    # Google Fonts moved Tinos from Apache to OFL in 2026 without an OFL.txt beside it.
    "Tinos": ["https://raw.githubusercontent.com/googlefonts/tinos/main/OFL.txt"],
    # Domitian may be used under the AGPL with a font exception, the LPPL 1.3c or the OFL.
    "Domitian": [
        "https://mirrors.ctan.org/fonts/domitian/COPYING",
        "https://ctan.math.utah.edu/ctan/tex-archive/fonts/domitian/COPYING",
    ],
}
# mirrors.ctan.org redirects to a mirror, and some mirrors time out.
CTAN_MIRRORS = ["https://ctan.math.utah.edu/ctan/tex-archive/", "https://ftp.fau.de/ctan/"]


def fetch(url: str) -> bytes:
    urls = [url]
    if url.startswith("https://mirrors.ctan.org/"):
        urls += [m + url[len("https://mirrors.ctan.org/"):] for m in CTAN_MIRRORS]
    last = None
    for candidate in urls:
        for attempt in range(3):
            try:
                request = urllib.request.Request(candidate, headers={"User-Agent": "build-ttf-font-catalog"})
                with urllib.request.urlopen(request, timeout=60) as response:
                    return response.read()
            except Exception as error:  # noqa: BLE001 - report the last one
                last = error
                if getattr(error, "code", None) == 404:
                    break
                time.sleep(2 * (attempt + 1))
    raise RuntimeError(f"cannot fetch {url}: {last}")


def cached(url: str, cache: Path) -> Path:
    """The file at url, fetched once. "<zip URL>!<member>" is a file inside a zip."""
    archive_url, _, member = url.partition(".zip!")
    name = PurePosixPath(member).name if member else urllib.parse.unquote(url.rsplit("/", 1)[1])
    path = cache / hashlib.sha256(url.encode()).hexdigest()[:16] / name
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        if member:
            with zipfile.ZipFile(cached(archive_url + ".zip", cache)) as archive:
                path.write_bytes(archive.read(member))
        else:
            path.write_bytes(fetch(url))
    return path


def load_collections(path: Path) -> list[dict]:
    """The families of ttf-font-collections.yaml, in the form sd-fonts.yaml gives them."""
    config = yaml.safe_load(path.read_text(encoding="utf-8"))
    sources = config.get("sources", {})
    families = []
    for family in config["families"]:
        family = dict(family)
        stem = family.pop("stem").format(**sources)
        family["styles"] = {style: {"url": f"{stem}-{STYLE_NAMES[style]}.ttf"} for style in family["styles"]}
        family["license"] = [entry.format(**sources) for entry in family["license"]]
        families.append(family)
    return families


def license_candidates(family: str, url: str) -> list[str]:
    if family in LICENSE_OVERRIDES:
        return LICENSE_OVERRIDES[family]
    if not url.startswith("https://raw.githubusercontent.com/"):
        return []
    parts = url.split("/")
    root, folders = "/".join(parts[:6]), parts[6:-1]
    candidates = []
    for depth in range(len(folders), -1, -1):
        base = "/".join([root] + folders[:depth])
        candidates += [f"{base}/{name}" for name in LICENSE_NAMES]
    return candidates


def find_license(family: str, url: str, cache: Path) -> tuple[str, bytes]:
    for candidate in license_candidates(family, url):
        try:
            return candidate, cached(candidate, cache).read_bytes()
        except RuntimeError:
            continue
    raise RuntimeError(f"{family}: no license found for {url}")


def license_files(family: dict, first_url: str, first_face: Path, cache: Path) -> list[tuple[str, bytes, str]]:
    """(file name, text, where it is from) for each license file of a family."""
    label = family["name"]
    if "license" not in family:
        url, text = find_license(label, first_url, cache)
        declared = [(url, text)]
    else:
        declared = [(entry, None) for entry in family["license"]]
    found = []
    for origin, text in declared:
        if origin == "embedded":
            embedded = TTFont(first_face, lazy=True)["name"].getDebugName(13) or ""
            if "PERMISSION & CONDITIONS" not in embedded:
                raise ValueError(f"{label}: {first_face.name} does not carry the text of its license")
            found.append(("LICENSE.txt", embedded.replace("\r\n", "\n").encode("utf-8"),
                          f"the license field (name ID 13) of {first_face.name}"))
            continue
        name = urllib.parse.unquote(origin.rsplit("/", 1)[1])
        if "." not in name:
            name += ".txt"
        found.append((name, text if text is not None else cached(origin, cache).read_bytes(), origin))
    names = [name for name, _, _ in found]
    if len(set(names)) != len(names):
        raise ValueError(f"{label}: two license files named alike: {names}")
    return found


def is_italic(font: TTFont) -> bool:
    return bool(font["head"].macStyle & 2) or bool(font["OS/2"].fsSelection & 1)


def reader_style(font: TTFont, file_name: str) -> int:
    """The style HalScalableFont::inspectFile gives this face: bit 0 bold, bit 1 italic."""
    lower = file_name.lower()
    italic = is_italic(font) or "italic" in lower or "oblique" in lower
    return (1 if font["OS/2"].usWeightClass >= 600 else 0) | (2 if italic else 0)


def make_static(source: Path, axes: dict, family_label: str, style: str, out: Path) -> None:
    font = TTFont(source)
    static = instancer.instantiateVariableFont(font, axes, updateFontNames=False)
    name = static["name"]
    family = name.getDebugName(16) or name.getDebugName(1)
    for name_id in (16, 17, 25):
        name.removeNames(nameID=name_id)
    name.removeNames(platformID=1)
    ribbi = RIBBI_NAMES[style]
    name.setName(family, 1, 3, 1, 0x409)
    name.setName(ribbi, 2, 3, 1, 0x409)
    name.setName(f"{family} {ribbi}; static instance at {axes}", 3, 3, 1, 0x409)
    name.setName(f"{family} {ribbi}", 4, 3, 1, 0x409)
    name.setName(f"{family_label.replace(' ', '')}-{STYLE_NAMES[style]}", 6, 3, 1, 0x409)
    weight = int(axes.get("wght", static["OS/2"].usWeightClass))
    bold, italic = weight >= 600, is_italic(static)
    os2 = static["OS/2"]
    os2.usWeightClass = weight
    selection = os2.fsSelection & ~0b1100001  # ITALIC (0), BOLD (5), REGULAR (6)
    os2.fsSelection = selection | (1 if italic else 0) | (0x20 if bold else 0) | (0 if bold or italic else 0x40)
    static["head"].macStyle = (1 if bold else 0) | (2 if italic else 0)
    static.save(out)


def build_family(family: dict, snapshot: Path, cache: Path) -> dict:
    label = family["name"]
    if len(label) > MAX_FAMILY_NAME:
        raise ValueError(f"{label}: family name longer than {MAX_FAMILY_NAME} characters")
    styles_seen: dict[int, str] = {}
    files, notes, styles = [], [], []
    first_url = None
    for style, spec in family["styles"].items():
        url = spec["url"]
        first_url = first_url or url
        source = cached(url, cache)
        axes = spec.get("variable")
        if axes:
            source_italic = is_italic(TTFont(source, lazy=True))
            if ("italic" in style) != source_italic:
                print(f"  {label}: {style} has an {'italic' if source_italic else 'upright'} source; left out")
                continue
            file_name = f"{label.replace(' ', '')}-{STYLE_NAMES[style]}.ttf"
            make_static(source, axes, label, style, snapshot / file_name)
            notes.append(f"{file_name}: static instance of {url} at {axes} (fontTools instancer)")
        else:
            file_name = source.name
            shutil.copyfile(source, snapshot / file_name)
            notes.append(f"{file_name}: unmodified copy of {url}")
        path = snapshot / file_name
        face = TTFont(path)
        if "fvar" in face:
            raise ValueError(f"{label}: {file_name} is still a variable font")
        reader = reader_style(face, file_name)
        if reader in styles_seen:
            raise ValueError(f"{label}: {file_name} and {styles_seen[reader]} are the same style to the reader")
        styles_seen[reader] = file_name
        data = path.read_bytes()
        if len(data) > MAX_FACE_BYTES:
            raise ValueError(f"{label}: {file_name} is {len(data)} bytes, over the reader's 2 MiB")
        files.append({"name": file_name, "size": len(data), "crc32": zlib.crc32(data) & 0xFFFFFFFF})
        styles.append(style)
    total = sum(f["size"] for f in files)
    if total > MAX_FAMILY_BYTES:
        raise ValueError(f"{label}: {total} bytes, over the reader's 6 MiB for a family")
    licenses = snapshot / "licenses" / label
    licenses.mkdir(parents=True, exist_ok=True)
    if family.get("note"):
        notes.insert(0, family["note"])
    for license_name, license_text, origin in license_files(family, first_url, snapshot / files[0]["name"], cache):
        (licenses / license_name).write_bytes(license_text)
        notes.append(f"{license_name}: {origin}")
    (licenses / "SOURCES.txt").write_text("\n".join(notes) + "\n", encoding="utf-8", newline="\n")
    print(f"{label:26} {total / 1048576:5.2f} MiB  {len(files)} faces")
    return {"name": label, "description": family.get("description", label),
            "languages": family.get("languages", ""), "styles": styles, "files": files}


def carry_over(entry: dict, previous: Path, snapshot: Path) -> dict:
    """Copy a family the catalog already offers from the snapshot it is in."""
    label = entry["name"]
    files = []
    for file in entry["files"]:
        data = (previous / file["name"]).read_bytes()
        if len(data) != file["size"] or zlib.crc32(data) & 0xFFFFFFFF != file["crc32"]:
            raise ValueError(f"{label}: {file['name']} in {previous} is not the face the catalog lists")
        (snapshot / file["name"]).write_bytes(data)
        files.append({"name": file["name"], "size": file["size"], "crc32": file["crc32"]})
    shutil.copytree(previous / "licenses" / label, snapshot / "licenses" / label)
    print(f"{label:26} {sum(f['size'] for f in files) / 1048576:5.2f} MiB  {len(files)} faces, carried over")
    return {**entry, "files": files}


def reader_key(name: str) -> str:
    """What the reader compares to tell families apart (normalizedFontFamilyName)."""
    return "".join(c for c in name.lower() if c.isascii() and c.isalnum())


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--config", type=Path, default=DEFAULT_CONFIG, help="CrossInk's font list")
    parser.add_argument("--collections", type=Path, default=DEFAULT_COLLECTIONS,
                        help="the families published elsewhere as static faces")
    parser.add_argument("--refresh", action="append", default=[], metavar="FAMILY",
                        help="make this family again from its sources; may be repeated")
    parser.add_argument("--refresh-all", action="store_true", help="make every family again from its sources")
    parser.add_argument("--output", type=Path, required=True, help="the folder served as <base URL>")
    parser.add_argument("--base-url", required=True, help="URL of --output, ending in /")
    parser.add_argument("--snapshot", default=datetime.date.today().isoformat())
    parser.add_argument("--cache", type=Path, help="keep downloaded sources here")
    args = parser.parse_args()
    if not args.base_url.endswith("/"):
        parser.error("--base-url must end in /")

    snapshot = args.output / "snapshots" / args.snapshot
    if snapshot.exists():
        print(f"{snapshot} exists; a snapshot is never rewritten. Pick another --snapshot.", file=sys.stderr)
        return 1
    cache = args.cache or args.output / ".source-cache"
    staging = snapshot.with_name(snapshot.name + ".partial")
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir(parents=True)

    wanted = yaml.safe_load(args.config.read_text(encoding="utf-8"))["families"] + load_collections(args.collections)
    keys = [reader_key(family["name"]) for family in wanted]
    alike = sorted({family["name"] for family, key in zip(wanted, keys) if keys.count(key) > 1})
    if alike:
        raise ValueError(f"families the reader cannot tell apart: {alike}")
    unknown = sorted(set(args.refresh) - {family["name"] for family in wanted})
    if unknown:
        raise ValueError(f"--refresh names no family of the lists: {unknown}")

    # What the catalog offers now, and the snapshot it is in.
    published, previous = {}, None
    catalog_path = args.output / "fonts.json"
    if catalog_path.exists() and not args.refresh_all:
        current = json.loads(catalog_path.read_text(encoding="utf-8"))
        previous = args.output / "snapshots" / urllib.parse.unquote(current["baseUrl"].rstrip("/").rsplit("/", 1)[1])
        published = {family["name"]: family for family in current["families"] if family["name"] not in args.refresh}

    families = [carry_over(published[family["name"]], previous, staging) if family["name"] in published
                else build_family(family, staging, cache) for family in wanted]
    names = [f["name"] for family in families for f in family["files"]]
    duplicates = {n for n in names if names.count(n) > 1}
    if duplicates:
        raise ValueError(f"face file names used twice: {sorted(duplicates)}")
    sums = "".join(f"{hashlib.sha256((staging / name).read_bytes()).hexdigest()}  {name}\n" for name in sorted(names))
    (staging / "SHA256SUMS").write_text(sums, encoding="utf-8", newline="\n")
    staging.rename(snapshot)

    catalog = {"version": FONTS_MANIFEST_VERSION,
               "baseUrl": f"{args.base_url}snapshots/{urllib.parse.quote(args.snapshot)}/",
               "families": families}
    catalog_path.write_text(json.dumps(catalog, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(families)} families, {len(names)} faces in {snapshot}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
