"""Put the offline reading voice on the reader's SD card.

    python scripts/metalio/get_offline_voice.py E:\\

Downloads two files (8.5 MB) from Hugging Face, checks them, and writes them to .crossmux/voice on the card
(src/tts/VoiceFiles.h). The voice speaks English only. Credits: licenses/read-aloud.txt.
"""

import hashlib
import os
import sys
import urllib.request

BASE = (
    "https://huggingface.co/remixerdec/Inflect-Atom-v3-GGUF/resolve/"
    "5cf3c2807b82f302ea9c7f4dc1501d0410469852/"
)
# (name on the card, name in the repository, SHA-256)
FILES = (
    ("atom.gguf", "inflect_atom_v3_q4_0.gguf", "231ed3c681947168ee7d567d5c67cc97499f5bcfc3d14730db18284e40f9c22a"),
    ("lexicon.alx", "lexicon.alx", "f2cc8df1ef9c3960c8e53d36d6081ded60e331cf851a3d9f2d7a22b52bc75999"),
)


def good(path, sha):
    if not os.path.isfile(path):
        return False
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest() == sha


def main():
    if len(sys.argv) != 2 or not os.path.isdir(sys.argv[1]):
        sys.exit(__doc__)
    folder = os.path.join(sys.argv[1], ".crossmux", "voice")
    os.makedirs(folder, exist_ok=True)
    for name, remote, sha in FILES:
        path = os.path.join(folder, name)
        if good(path, sha):
            print(name, "is already there")
            continue
        print("Downloading", name)
        with urllib.request.urlopen(BASE + remote, timeout=60) as response, open(path + ".part", "wb") as out:
            while block := response.read(1 << 20):
                out.write(block)
        if not good(path + ".part", sha):
            os.remove(path + ".part")
            sys.exit(name + " arrived damaged; nothing was kept. Try again.")
        os.replace(path + ".part", path)
    print("The offline voice is on the card.")


if __name__ == "__main__":
    main()
