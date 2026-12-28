"""The two read-only file views used by Bunker's static field validator."""
import os

ACCESS_READ = 1


class mmap(bytes):
    def __new__(cls, fileno, length, *, access):
        if access != ACCESS_READ:
            raise ValueError("Only read-only files can be mapped")
        size = os.fstat(fileno).st_size
        if not 0 < size <= 256 * 1024 * 1024 or not 0 <= length <= size:
            raise ValueError("Invalid file size")
        position = os.lseek(fileno, 0, os.SEEK_CUR)
        try:
            os.lseek(fileno, 0, os.SEEK_SET)
            with open(fileno, "rb", closefd=False) as source:
                data = source.read(length or size)
            if len(data) != (length or size):
                raise OSError("Short file read")
            return super().__new__(cls, data)
        finally:
            os.lseek(fileno, position, os.SEEK_SET)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        pass
