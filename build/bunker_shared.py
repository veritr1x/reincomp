"""Keep the files Bunker owns equal to Bunker's.

bunker.shared.json lists them: where each one is here, where it is in Bunker, and its
checksum. A path in native/ leaves out Bunker's group folders, as its scripts/flat_native.py
does. Change such a file in Bunker, then bring it here with --bunker CHECKOUT.
Without arguments this checks that none was changed here.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
LOCK = ROOT / "bunker.shared.json"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def changed(files):
    return [name for name, entry in files.items()
            if not (ROOT / name).is_file() or digest((ROOT / name).read_bytes()) != entry["sha256"]]


def update(files, bunker):
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run([sys.executable, str(bunker / "scripts/flat_native.py"), folder + "/native"], check=True)
        sources = {name: ((Path(folder) if entry["from"].startswith("native/") else bunker) / entry["from"]).read_bytes()
                   for name, entry in files.items()}
    for name, entry in files.items():
        data = sources[name]
        if entry["sha256"] != digest(data):
            entry["sha256"] = digest(data)
            (ROOT / name).write_bytes(data)
            print(name)
    LOCK.write_bytes((json.dumps(files, indent=2) + "\n").encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bunker", type=Path, help="Bunker checkout to copy the files from")
    args = parser.parse_args()
    files = json.loads(LOCK.read_bytes())
    if args.bunker:
        update(files, args.bunker)
    names = changed(files)
    if names:
        sys.exit("Owned by Bunker but different here (see build/bunker_shared.py):\n  " + "\n  ".join(names))


if __name__ == "__main__":
    main()
