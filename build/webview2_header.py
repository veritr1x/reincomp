"""Put Microsoft's WebView2.h where host/bunker_view.cpp includes it (third_party/webview2/)."""
import hashlib
import os
from pathlib import Path
import sys
import tempfile
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from portable_inputs import download

VERSION = "1.0.2903.40"
PACKAGE = (f"microsoft.web.webview2.{VERSION}.nupkg",
           "ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74")
SOURCE = f"https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/{VERSION}/"
HEADER = HERE.parent / "third_party/webview2/WebView2.h"
HEADER_SHA256 = "ae3fac056000f877360d7b991d888a2a9efe6e37d6716bb40f4130e297dbff86"


def ensure():
    if HEADER.is_file() and hashlib.sha256(HEADER.read_bytes()).hexdigest() == HEADER_SHA256:
        return HEADER
    with tempfile.TemporaryDirectory() as folder:
        with ZipFile(download(Path(folder), PACKAGE, SOURCE)) as package:
            text = package.read("build/native/include/WebView2.h")
    # MinGW-w64 names the header it includes eventtoken.h, and Linux build machines tell the two apart.
    text = text.replace(b"\r\n", b"\n").replace(b'#include "EventToken.h"', b'#include "eventtoken.h"')
    if hashlib.sha256(text).hexdigest() != HEADER_SHA256:
        raise ValueError("Unexpected WebView2.h in " + PACKAGE[0])
    pending = HEADER.with_name(f"{HEADER.name}.{os.getpid()}.partial")
    pending.write_bytes(text)
    pending.replace(HEADER)
    return HEADER


if __name__ == "__main__":
    print(ensure())
