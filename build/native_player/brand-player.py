"""Embed the original Android app icon in local Windows executables, and the launcher's version information."""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
from io import BytesIO
from pathlib import Path
import shutil
import struct
import tempfile
import zipfile


def icon_images(apk):
    from PIL import Image  # only the icons need Pillow
    with zipfile.ZipFile(apk) as source:
        images = {}
        for density in ('ldpi', 'mdpi', 'hdpi', 'xhdpi', 'xxhdpi', 'xxxhdpi'):
            with Image.open(BytesIO(source.read(f'res/mipmap-{density}-v4/app_icon.png'))) as icon:
                images[icon.width] = icon.convert('RGBA')
    result = {}
    for size in (16, 24, 32, 48, 64, 96, 128, 192, 256):
        original = images[next((n for n in sorted(images) if n >= size), max(images))]
        image = original.resize((size, size), Image.Resampling.LANCZOS)
        stream = BytesIO()
        image.save(stream, format='PNG')
        result[size] = stream.getvalue()
    return result


def version_resource(version, name='reincomp.exe'):
    """A VS_VERSIONINFO resource naming re[in]comp VERSION ("0.6.6"), so the EXE's properties say what it is."""
    numbers = ([int(part) for part in version.split('.')] + [0, 0, 0, 0])[:4]
    if any(not 0 <= n <= 0xffff for n in numbers):
        raise ValueError(f'Unexpected version {version!r}')
    def block(key, value=b'', text=False, children=b''):
        # wLength, wValueLength (characters for text, bytes otherwise), wType, the key, then the value and the
        # children, each starting on a 32-bit boundary.
        head = key.encode('utf-16-le') + b'\0\0'
        head += b'\0' * (-(6 + len(head)) % 4)
        body = value + b'\0' * (-len(value) % 4) if children else value
        size = 6 + len(head) + len(body) + len(children)
        packed = struct.pack('<3H', size, len(value) // 2 if text else len(value), int(text)) + head + body + children
        return packed + b'\0' * (-len(packed) % 4)
    def string(key, value):
        return block(key, (value + '\0').encode('utf-16-le'), text=True)
    packed = numbers[0] << 16 | numbers[1], numbers[2] << 16 | numbers[3]
    # VS_FIXEDFILEINFO: signature, structure version, file and product versions, flags, VOS_NT_WINDOWS32, VFT_APP.
    fixed = struct.pack('<13I', 0xFEEF04BD, 0x10000, *packed, *packed, 0x3f, 0, 0x40004, 1, 0, 0, 0)
    dotted = '.'.join(map(str, numbers))
    strings = block('040904B0', children=b''.join(string(key, value) for key, value in (
        ('CompanyName', 're[in]comp'), ('FileDescription', 're[in]comp launcher'), ('FileVersion', dotted),
        ('InternalName', Path(name).stem), ('LegalCopyright', 'MIT License. Copyright (c) 2026 veritr1x'),
        ('OriginalFilename', name), ('ProductName', 're[in]comp'), ('ProductVersion', version))))
    translation = block('VarFileInfo', children=block('Translation', struct.pack('<2H', 0x409, 1200)))
    return block('VS_VERSION_INFO', fixed, children=block('StringFileInfo', children=strings) + translation)


def embed(executable, images, version=None):
    """Embed IMAGES as EXECUTABLE's icons. With VERSION, an executable that has no version information (the
    launcher; Unity's player keeps its own) also gets re[in]comp's."""
    kernel = ct.WinDLL('kernel32', use_last_error=True)
    def api(name, result, *args):
        proc = getattr(kernel, name)
        proc.argtypes, proc.restype = args, result
        return proc
    begin = api('BeginUpdateResourceW', wt.HANDLE, wt.LPCWSTR, wt.BOOL)
    update = api('UpdateResourceW', wt.BOOL, wt.HANDLE, ct.c_void_p, ct.c_void_p, wt.WORD, ct.c_void_p, wt.DWORD)
    end = api('EndUpdateResourceW', wt.BOOL, wt.HANDLE, wt.BOOL)
    load = api('LoadLibraryExW', wt.HMODULE, wt.LPCWSTR, wt.HANDLE, wt.DWORD)
    free = api('FreeLibrary', wt.BOOL, wt.HMODULE)
    name_callback = ct.WINFUNCTYPE(wt.BOOL, wt.HMODULE, ct.c_void_p, ct.c_void_p, ct.c_ssize_t)
    lang_callback = ct.WINFUNCTYPE(wt.BOOL, wt.HMODULE, ct.c_void_p, ct.c_void_p, wt.WORD, ct.c_ssize_t)
    names = api('EnumResourceNamesW', wt.BOOL, wt.HMODULE, ct.c_void_p, name_callback, ct.c_ssize_t)
    langs = api('EnumResourceLanguagesW', wt.BOOL, wt.HMODULE, ct.c_void_p, ct.c_void_p, lang_callback, ct.c_ssize_t)
    find = api('FindResourceExW', wt.HRSRC, wt.HMODULE, ct.c_void_p, ct.c_void_p, wt.WORD)
    find_any = api('FindResourceW', wt.HRSRC, wt.HMODULE, ct.c_void_p, ct.c_void_p)
    resource_size = api('SizeofResource', wt.DWORD, wt.HMODULE, wt.HRSRC)
    resource_load = api('LoadResource', wt.HANDLE, wt.HMODULE, wt.HRSRC)
    resource_lock = api('LockResource', ct.c_void_p, wt.HANDLE)
    def check(result):
        if not result:
            raise ct.WinError(ct.get_last_error())
        return result
    def data(module, kind, name, lang):
        resource = find(module, kind, name, lang)
        if not resource:
            return None
        return ct.string_at(check(resource_lock(check(resource_load(module, resource)))), resource_size(module, resource))
    # Keep Unity's group IDs and languages. The launcher can start without resources.
    groups = set()
    @name_callback
    def group(module, kind, name, unused):
        @lang_callback
        def language(_module, _kind, _name, lang, _):
            groups.add((ct.wstring_at(name) if name > 65535 else name, lang))
            return True
        return langs(module, kind, name, language, 0)
    def key(name):
        return ct.cast(ct.c_wchar_p(name), ct.c_void_p) if isinstance(name, str) else name
    def resources():
        for group_name, lang in groups:
            rows = []
            for i, (size, image) in enumerate(images.items(), 30000):
                yield 3, i, lang, image
                rows.append(struct.pack('<4B2HIH', size % 256, size % 256, 0, 0, 1, 32, len(image), i))
            yield 14, group_name, lang, struct.pack('<3H', 0, 1, len(rows)) + b''.join(rows)
        if identity:
            yield 16, 1, 0x409, identity
    def matches(module):
        return all(data(module, kind, key(name), lang) == value for kind, name, lang, value in resources())
    identity = None
    with tempfile.TemporaryDirectory(dir=executable.parent) as staging:
        temp = Path(staging) / executable.name
        shutil.copy2(executable, temp)
        module = check(load(str(temp), None, 2))
        try:
            names(module, 14, group, 0)
            groups.add((101, 0))
            if version and (not find_any(module, 1, 16) or data(module, 16, 1, 0x409) == version_resource(version)):
                identity = version_resource(version)
            if matches(module):
                return
        finally:
            free(module)
        handle = check(begin(str(temp), False))
        try:
            for kind, name, lang, value in resources():
                check(update(handle, kind, key(name), lang, value, len(value)))
        except BaseException:
            end(handle, True)
            raise
        check(end(handle, False))
        module = check(load(str(temp), None, 2))
        try:
            if not matches(module):
                raise ValueError(f'Embedded icon verification failed for {executable.name}')
        finally:
            free(module)
        temp.replace(executable)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('apk', type=Path)
    parser.add_argument('executables', type=Path, nargs='+')
    parser.add_argument('--version', help="re[in]comp's version, for an executable without version information")
    args = parser.parse_args()
    icons = icon_images(args.apk)
    for exe in args.executables:
        embed(exe.resolve(strict=True), icons, args.version)
        print(f'{exe.name}: verified {len(icons)} APK icon sizes')
