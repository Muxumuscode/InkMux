#!/usr/bin/env python3
"""Export the language and hyphenation downloads a reader asks for, as plain files.

CrossInk publishes these to its own storage with publish_language_assets.py.
A fork has no access to that, and CrossInk's language packs would not fit it
anyway: a reader only accepts packs made from the English texts it was built
with. This writes the same tree to a folder instead, so it can be served from
anywhere that serves static files over HTTPS, such as a branch of the fork's
repository:

    catalogs/<channel>/hyphenation.json            readers up to CrossInk 2.0.0
    catalogs/<channel>/hyphenation/fi.json         readers up to CrossInk 2.0.0
    catalogs/<channel>/hyphenation-v2.json         readers from CrossInk 2.1.0 on
    catalogs/<channel>/hyphenation-supplement.json readers from CrossInk 2.1.0 on
    catalogs/<channel>/translation/<english source sha256>/<keyset sha256>.json
    snapshots/<revision>/...          packs, license notices and their sources

The firmware finds it through ASSET_DOWNLOAD_BASE_URL (see the Metalio E-Ink 4
Plus environment in platformio.ini), which must be the URL of this folder and
end in "/".

Run it again for every release whose interface texts changed: the language
catalog's place depends on those texts, so the old one stays for the readers
that still run the old firmware. Nothing already in the folder is removed, and
a snapshot that exists is never rewritten.

The builders are CrossInk's (publish_language_assets.py). They use POSIX
paths, so run this on Linux, macOS or WSL, not from a Windows Python.
"""
import argparse
import json
import re
import sys
from pathlib import Path
from types import SimpleNamespace

import publish_language_assets as publisher

# AssetCatalog::MAX_CATALOG_BYTES: the reader rejects a larger catalog.
MAX_CATALOG_BYTES = 8192


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--output', required=True, type=Path, help='Folder the reader\'s base URL points at')
    parser.add_argument('--version', required=True, help='Firmware version the language packs are made for')
    parser.add_argument('--source-commit', required=True, help='Full commit of the source they are made from')
    parser.add_argument('--channel', choices=['stable', 'rc'], default='stable')
    args = parser.parse_args()
    if not re.fullmatch(r'[0-9a-f]{40}', args.source_commit):
        parser.error('--source-commit must be the full lowercase commit')

    # release_tag only switches the builders' provenance text to "release-build".
    publisher.args = SimpleNamespace(channel=args.channel, release_tag=args.version, prepare_release=None)
    # The same bundles, in the same order, as publish_language_assets.main().
    bundles = [publisher.build_languages(args.version, args.source_commit), publisher.build_hyphenation(),
               publisher.build_hyphenation(extended=True), publisher.build_supplemental_hyphenation(),
               publisher.build_supplemental_hyphenation(finnish_only=True)]

    files = {}
    for catalog, payloads in bundles:
        publisher.validate_companions(catalog, payloads)
        key = publisher.catalog_key(catalog)
        existing = args.output / key
        if existing.exists():
            if catalog['kind'] == 'hyphenation' and catalog['schema'] == 1:
                # As publish_language_assets does: the catalogs of released
                # firmware stay as they were published.
                print(f'{key}: kept as it is, for released firmware')
                continue
            # Lets a reader tell an older pack of ours from a file of its owner's.
            publisher.previous_entries(catalog, json.loads(existing.read_text(encoding='utf-8')))
        data = publisher.encode(catalog)
        # The limits publish_language_assets.main() holds a catalog to.
        most = {1: 9, 2: 10, 3: 18}[catalog['schema']] if catalog['kind'] == 'hyphenation' else 48
        if not 0 < len(catalog['entries']) <= most:
            raise RuntimeError(f"{key} has {len(catalog['entries'])} entries; the reader accepts {most}")
        if len(data) > MAX_CATALOG_BYTES:
            raise RuntimeError(f'{key} is {len(data)} bytes; the reader accepts {MAX_CATALOG_BYTES}')
        files.update(payloads)
        files[key] = data
        print(f"{key}: revision {catalog['revision']}, {len(catalog['entries'])} entries, {len(data)} bytes")

    # Check every snapshot before changing any catalog.
    for name, data in files.items():
        path = args.output / name
        if name.startswith('snapshots/') and path.exists() and path.read_bytes() != data:
            raise RuntimeError('a snapshot of that name exists with other contents: ' + name)
    written = 0
    for name, data in files.items():
        path = args.output / name
        if path.exists() and path.read_bytes() == data:
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        written += 1
    print(f'{len(files)} files, {sum(len(v) for v in files.values())} bytes; {written} written to {args.output}')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, RuntimeError, KeyError) as exc:
        sys.exit(f'Error: {exc}')
