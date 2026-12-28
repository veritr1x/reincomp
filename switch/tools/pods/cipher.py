"""Map the CBC calls made by the existing app to the linked OpenSSL provider.

Horizon does not load the separate native modules used by PyCryptodome.
Padding and file handling stay in the original Bunker services.
"""
from _nxpods import cipher_open, cipher_update

MODE_CBC = 2
block_size = 16


class _Cipher:
    def __init__(self, key, iv):
        self._key = key
        self.iv = iv
        self._ctx = None
        self._encrypt = None

    def _run(self, data, encrypt):
        if self._ctx is None:
            self._ctx = cipher_open(bytes(self._key), bytes(self.iv), encrypt)
            self._encrypt = encrypt
        if encrypt != self._encrypt:
            raise TypeError("Direction changed on an active cipher")
        return cipher_update(self._ctx, bytes(data))

    def decrypt(self, data):
        return self._run(data, False)

    def encrypt(self, data):
        return self._run(data, True)


def new(key, mode, iv):
    if mode != MODE_CBC or len(iv) != block_size or len(key) not in (16, 24, 32):
        raise ValueError("Unsupported cipher parameters")
    return _Cipher(key, iv)
