"""Load only precompiled modules shipped in the NRO and use libnx paths."""
import importlib.machinery
import marshal
import os
import sys
import zlib


class Packages:
    def __init__(self):
        with open("romfs:/packages.bin", "rb") as source:
            self.packages = marshal.load(source)

    def find_spec(self, fullname, path=None, target=None):
        pair = self.packages.get(fullname)
        if pair is None:
            return None
        source, _ = pair
        spec = importlib.machinery.ModuleSpec(fullname, self, origin=source, is_package=source.endswith("/__init__.py"))
        spec.has_location = True
        return spec

    def create_module(self, spec):
        return None

    def exec_module(self, module):
        _, data = self.packages[module.__spec__.name]
        exec(marshal.loads(zlib.decompress(data)), module.__dict__)


sys.meta_path.insert(0, Packages())

# libnx paths have a device prefix. CPython's posixpath would otherwise
# resolve romfs:/app against the current save's directory on SD.
_abspath = os.path.abspath
_realpath = os.path.realpath


def device_path(value):
    path = os.fsdecode(value)
    return path.startswith(("sdmc:/", "romfs:/"))


def absolute(value):
    return os.path.normpath(value) if device_path(value) else _abspath(value)


def resolved(value, *, strict=False):
    if device_path(value):
        if strict:
            os.stat(value)
        return os.path.normpath(value)
    return _realpath(value, strict=strict)


os.path.abspath = absolute
os.path.realpath = resolved

# AF_UNIX is unavailable. Use CPython's own loopback pair for asyncio.
import socket
socket.socketpair = socket._fallback_socketpair

# BSD calls have a bounded transfer buffer. A larger request can come
# back as an empty read on Ryujinx. Let asyncio perform its normal partial
# transfer handling, just as the game network adapter does.
class LoopbackSocket(socket.socket):
    def recv(self, size, flags=0):
        return super().recv(min(size, 16384), flags)

    def send(self, data, flags=0):
        return super().send(memoryview(data)[:16384], flags)


socket.socket = LoopbackSocket

# The SD filesystem can rename a file but cannot replace an existing one.
# Preserve the prior version until the new file has its destination name.
_replace = os.replace


def replace(source, target, **kwargs):
    try:
        return _replace(source, target, **kwargs)
    except OSError:
        if kwargs or not os.path.isfile(target) or not os.path.isfile(source):
            raise
        backup = os.fsdecode(target) + ".nx-old"
        if os.path.lexists(backup) or os.path.abspath(source) == os.path.abspath(target):
            raise
        os.rename(target, backup)
        try:
            os.rename(source, target)
        except BaseException:
            os.rename(backup, target)
            raise
        os.unlink(backup)


os.replace = replace
