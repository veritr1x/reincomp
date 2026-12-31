"""Lift synthetic AArch64 instructions and run the resulting x86-64 code on Linux.

python3 recompiler/native/tests/test_aarch64_ir.py --tools TOOLS --llvm LLVM --semantics DIR
"""
import argparse
import ctypes
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
BASE = 0x100000
# Same State ABI checked by runtime.cpp.
V0, X0, PC = 16, 544, 1056
CASES = {
    'prefix': 'neg v16.4s, v1.4s',  # direct tail to the next head
    'tail': 'sshl v0.4s, v16.4s, v2.4s\nret',
    'bits': 'orr v0.4s, #0x80, lsl #24\nbic v0.4s, #0x40, lsl #8\nret',
    'narrow': 'sqxtun2 v0.16b, v1.8h\nret',
    'widen': 'sshll2 v0.4s, v1.8h, #3\nret',
    'sum': 'uqadd v0.16b, v1.16b, v2.16b\nret',
    'accumulate': 'umlal v0.4s, v1.4h, v2.4h\nret',
    'fixed': 'fcvtzs v0.4s, v1.4s, #14\nret',
    'round': 'frinta s0, s1\nfcvtpu x0, d2\nret',
    'max': 'fmaxnm s0, s1, s2\nret',
    'compare': 'msr nzcv, x0\nfccmp s1, s2, #10, eq\nmrs x1, nzcv\nret',
    'halves': 'fcvtl v1.4s, v0.4h\nfcvtn v0.4h, v1.4s\nret',
    'load': 'ldursh x0, [x1, #-3]\nret',
    'structure': 'ld3 {v31.4s, v0.4s, v1.4s}, [x0], #48\nst1 {v0.4s}, [x1], x2\nret',
}


class NativeInstructions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.work = Path(tmp.name)
        options = cls.options
        llvm = options.llvm / 'bin'

        def run(*args):
            subprocess.run(args, cwd=cls.work, check=True)

        program = ''.join(f'{name}:\n{code}\n' for name, code in CASES.items())
        (cls.work / 'test.s').write_text(program)
        run(llvm / 'llvm-mc', '-triple=aarch64', '-filetype=obj', 'test.s', '-o', 'test.o')
        run(llvm / 'llvm-objcopy', '-O', 'binary', '--only-section=.text', 'test.o', 'test.bin')
        symbols = subprocess.check_output([llvm / 'llvm-nm', '-n', 'test.o'], cwd=cls.work, text=True)
        cls.address = {name: BASE + int(pc, 16) for pc, kind, name in
                       (line.split() for line in symbols.splitlines()) if kind == 't' and name in CASES}
        (cls.work / 'heads').write_text(''.join(f'{addr:#x}\n' for addr in cls.address.values()))
        cls.lift = [options.tools / 'lift', '--arch', 'aarch64', '--os', 'linux', '--semantics_dir',
                    options.semantics, '--address', str(BASE), '--guest_call_transfer=true']
        run(*cls.lift, '--bytes_file', 'test.bin', '--entry_addresses_file', 'heads',
            '--trace_heads_file', 'heads', '--ir_out', 'test.ll')
        cls.ir = (cls.work / 'test.ll').read_text()
        run(options.tools / 'poll', '--speed', '--inline-poll=state', '--direct-calls=state',
            'test.ll', 'native.ll')
        run(os.environ.get('CLANG', 'clang-18'), '-Wno-override-module', '-O2', '-fPIC',
            '-c', 'native.ll', '-o', 'native.o')
        run(os.environ.get('CXX', 'c++'), '-std=c++17', '-O2', '-pthread', '-fPIC', '-shared', '-Wl,-z,defs',
            '-DADDRESS_SIZE_BITS=64', '-I' + str(ROOT / 'third_party/remill-include'),
            ROOT / 'runtime/runtime.cpp', ROOT / 'runtime/cooperative_poll.cpp',
            'native.o', '-latomic', '-o', 'native.so')
        cls.lib = ctypes.CDLL(str(cls.work / 'native.so'))

    def setUp(self):
        self.state = ctypes.create_string_buffer(1200)
        self.put(X0 + 16 * 30, 'Q', 0x76543210)

    def put(self, offset, fmt, *values):
        struct.pack_into('<' + fmt, self.state, offset, *values)

    def get(self, offset, fmt):
        return struct.unpack_from('<' + fmt, self.state, offset)

    def execute(self, name):
        pc = self.address[name]
        fn = getattr(self.lib, f'sub_{pc:x}')
        fn.argtypes = [ctypes.c_void_p, ctypes.c_uint64, ctypes.c_void_p]
        fn.restype = ctypes.c_void_p
        self.assertEqual(fn(self.state, pc + 0x100000000, 0x1234), 0x1234)
        self.assertEqual(self.get(PC, 'Q'), (0x76543210,))

    def test_native_control_flow(self):
        self.assertNotRegex(self.ir, r'@__remill_(?:error|missing_block|(?:a?sync)_hyper_call|jump)\(')
        self.assertIn(f'tail call ptr @sub_{self.address["tail"]:x}(', self.ir)
        self.put(V0 + 16, '4i', 4, 7, -8, -2)
        self.put(V0 + 32, '4i', -1, -128, 32, 257)
        self.execute('prefix')
        self.assertEqual(self.get(V0, '4i'), (-2, -1, 0, 4))

    def test_unknown_opcode_and_stale_ir_stop_compilation(self):
        (self.work / 'bad.bin').write_bytes(b'\xff' * 4)
        bad = subprocess.run([*self.lift, '--bytes_file', 'bad.bin', '--entry_address', str(BASE),
                              '--ir_out', 'bad.ll'], cwd=self.work, capture_output=True, text=True)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn('0xffffffff at 0x00100000', bad.stderr)
        (self.work / 'old.ll').write_text('declare ptr @__remill_error(ptr, i64, ptr)\n'
                                         'define ptr @sub_10(ptr %s, i64 %a, ptr %m) {\n'
                                         '  %r = tail call ptr @__remill_error(ptr %s, i64 %a, ptr %m)\n'
                                         '  ret ptr %r\n}\n')
        stale = subprocess.run([self.options.tools / 'poll', 'old.ll', 'out.ll'], cwd=self.work,
                               capture_output=True, text=True)
        self.assertNotEqual(stale.returncode, 0)
        self.assertIn('unresolved __remill_error', stale.stderr)

    def test_static_scratch_slots_follow_first_use_across_lifters(self):
        # Two lifts of the same trace can number their vector temporaries
        # differently. Keep the named slot and each temporary's actual type.
        def instrument(order):
            types = ['[16 x i8]', '[16 x i8]', '<4 x float>']
            ids = [order.index(i) for i in range(len(types))]
            slots = ''.join(f'  %{n} = alloca {types[i]}, align 16\n' for n, i in enumerate(order))
            (self.work / 'scratch.ll').write_text(
                'define ptr @sub_10(ptr %s, i64 %a, ptr %m) {\nentry:\n'
                '  %named = alloca i128, align 16\n' + slots +
                f'  store volatile i32 7, ptr %{ids[0]}\n'
                f'  store volatile i32 8, ptr %{ids[1]}\n'
                '  store volatile i64 %a, ptr %named\n'
                f'  store volatile <4 x float> zeroinitializer, ptr %{ids[2]}\n'
                f'  %later = load volatile i32, ptr %{ids[0]}\n'
                '  ret ptr %m\n}\n')
            subprocess.run([self.options.tools / 'poll', '--speed', 'scratch.ll', 'ordered.ll'],
                           cwd=self.work, check=True)
            return (self.work / 'ordered.ll').read_text()

        baseline = instrument([0, 1, 2])
        self.assertIn('%named = alloca i128', baseline)
        self.assertIn('alloca <4 x float>', baseline)
        self.assertEqual(baseline, instrument([1, 2, 0]))
        self.assertEqual(baseline, instrument([2, 0, 1]))



    def test_integer_vectors(self):
        self.put(V0, '4I', *([0x4040] * 4))
        self.execute('bits')
        self.assertEqual(self.get(V0, '4I'), (0x80000040,) * 4)
        self.put(V0 + 16, '8h', -32768, -1, 0, 1, 254, 255, 256, 32767)
        self.execute('narrow')
        self.assertEqual(self.get(V0, '2I8B'), (0x80000040, 0x80000040, 0, 0, 0, 1, 254, 255, 255, 255))
        self.execute('widen')
        self.assertEqual(self.get(V0, '4i'), (2032, 2040, 2048, 262136))
        self.put(V0 + 16, '16B', *range(16))
        self.put(V0 + 32, '16B', *([250] * 16))
        self.execute('sum')
        self.assertEqual(self.get(V0, '16B'), tuple(min(255, 250 + i) for i in range(16)))
        self.put(V0, '4I', 10, 20, 30, 40)
        self.put(V0 + 16, '4H', 2, 3, 4, 5)
        self.put(V0 + 32, '4H', 6, 7, 8, 9)
        self.execute('accumulate')
        self.assertEqual(self.get(V0, '4I'), (22, 41, 62, 85))

    def test_fp_edges_and_flags(self):
        self.put(V0 + 16, '4f', float('nan'), float('inf'), -float('inf'), -1.25)
        self.execute('fixed')
        self.assertEqual(self.get(V0, '4i'), (0, 2147483647, -2147483648, -20480))
        self.put(V0 + 16, 'f', -2.5)
        self.put(V0 + 32, 'd', 4294967296.125)
        self.execute('round')
        self.assertEqual(self.get(V0, 'f3I'), (-3.0, 0, 0, 0))
        self.assertEqual(self.get(X0, 'Q'), (4294967297,))
        for a, b, expected in [(0x80000000, 0, 0), (0x7fc01234, 0xbf800000, 0xbf800000),
                               (0x7fc01234, 0x7f801234, 0x7fc01234)]:
            self.put(V0 + 16, 'I', a)
            self.put(V0 + 32, 'I', b)
            self.execute('max')
            self.assertEqual(self.get(V0, '4I'), (expected, 0, 0, 0))
        for flags, expected in [(0, 10), (4, 3)]:
            self.put(X0, 'Q', flags << 28)
            self.execute('compare')
            self.assertEqual(self.get(X0 + 16, 'Q'), (expected << 28,))

    def test_all_half_values(self):
        for base in range(0, 65536, 4):
            values = range(base, base + 4)
            self.put(V0, '4H', *values)
            self.execute('halves')
            quiet = tuple(x | 0x200 if (x & 0x7fff) > 0x7c00 else x for x in values)
            self.assertEqual(self.get(V0, '8H'), quiet + (0,) * 4)
            for i, x in enumerate(values):
                if (x & 0x7fff) <= 0x7c00:
                    f, = struct.unpack('<e', struct.pack('<H', x))
                    self.assertEqual(self.get(V0 + 16 + 4 * i, 'I'), struct.unpack('<I', struct.pack('<f', f)))

    def test_memory_and_writeback(self):
        src = (ctypes.c_uint32 * 12)(*range(12))
        dst = (ctypes.c_uint32 * 4)()
        a, b = ctypes.addressof(src), ctypes.addressof(dst)
        self.put(X0, 'Q', a)
        self.put(X0 + 16, 'Q', b)
        self.put(X0 + 32, 'Q', 7)
        self.execute('structure')
        self.assertEqual(list(dst), [1, 4, 7, 10])
        self.assertEqual(self.get(V0 + 31 * 16, '4I'), (0, 3, 6, 9))
        self.assertEqual(self.get(V0 + 16, '4I'), (2, 5, 8, 11))
        self.assertEqual(self.get(X0, 'Q'), (a + 48,))
        self.assertEqual(self.get(X0 + 16, 'Q'), (b + 7,))
        src[0] = 0x800100
        self.put(X0 + 16, 'Q', a + 4)
        self.execute('load')
        self.assertEqual(self.get(X0, 'q'), (-32767,))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('tools', 'llvm', 'semantics'):
        parser.add_argument('--' + option, type=Path, required=True)
    args, rest = parser.parse_known_args()
    for name in vars(args):
        setattr(args, name, getattr(args, name).resolve())
    NativeInstructions.options = args
    unittest.main(argv=[sys.argv[0], *rest])
