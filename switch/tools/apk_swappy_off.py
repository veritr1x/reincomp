"""nier_nx: turn off Unity's Android frame pacer (PlayerSettings.androidUseSwappy) in a copy of
the NieR Re[in]carnation 3.7.1 Global APK. Swappy waits for Choreographer callbacks from Java,
which the loader does not provide; the reincomp launcher clears the same byte for its players.
usage: python apk_swappy_off.py <original.apk> <out.apk>"""
import sys, zipfile
NAME, OFFSET = "assets/bin/Data/globalgamemanagers", 219900
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(src) as zi, zipfile.ZipFile(dst, "w") as zo:
    for info in zi.infolist():
        data = zi.read(info)
        if info.filename == NAME:
            b = bytearray(data)
            if b[OFFSET] not in (0, 1):
                sys.exit("unexpected value %d: not the expected APK" % b[OFFSET])
            print("androidUseSwappy", b[OFFSET], "-> 0")
            b[OFFSET] = 0
            data = bytes(b)
        zo.writestr(info, data, compress_type=info.compress_type)
