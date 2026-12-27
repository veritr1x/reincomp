// SPDX-License-Identifier: MIT
// Optional AArch64 homebrew profile. Record offsets, never native code.
// Use only with trusted local NROs and private, per-application cache directories.
using ARMeilleure.Memory;
using ARMeilleure.State;
using Ryujinx.Memory;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Threading;

namespace ARMeilleure.Translation
{
    public sealed class Warmup : IDisposable
    {
        private static readonly ConditionalWeakTable<IMemoryManager, Warmup> ByMemory = new();
        private static readonly string DirectoryPath = Environment.GetEnvironmentVariable("NX_PROFILE_ROOT");
        private const int Limit = 250000;
        private const int HashLength = 32;
        private readonly Translator _translator;
        private readonly List<Image> _images = new();
        private readonly List<(ulong Start, ulong End, Func<string> Identity)> _sources = new();
        private readonly BlockingCollection<(Image Module, uint Offset)> _pending = new(Limit);
        private readonly ReaderWriterLockSlim _gate = new();
        private readonly Thread[] _workers;
        private bool _closed;

        [ThreadStatic]
        private static bool _warming;

        private static bool FileError(Exception e) =>
            e is IOException || e is UnauthorizedAccessException || e is NotSupportedException;

        private sealed class Image
        {
            public ulong Start;
            public ulong End;
            public string Path;
            public readonly HashSet<uint> Seen = new();
            public readonly List<uint> Plan = new();
            public volatile bool Stopped;
            public int Ahead;
            public int OnDemand;
            public int New;
            public long Spent;

            public void Read()
            {
                if (!File.Exists(Path)) return;
                using var file = File.OpenRead(Path);
                long length = file.Length;
                if (length <= HashLength || length > Limit * 4 + HashLength || (length & 3) != 0) return;
                byte[] bytes = new byte[length];
                file.ReadExactly(bytes);
                var offsets = bytes.AsSpan(HashLength);
                if (!bytes.AsSpan(0, HashLength).SequenceEqual(SHA256.HashData(offsets))) return;

                foreach (uint offset in MemoryMarshal.Cast<byte, uint>(offsets))
                {
                    if ((offset & 3) != 0 || offset > End - Start - 4 || !Seen.Add(offset))
                    {
                        Plan.Clear();
                        Seen.Clear();
                        return;
                    }
                    Plan.Add(offset);
                }
            }

            public void Write()
            {
                if (New == 0 || Path == null) return;
                string temporary = Path + "." + Environment.ProcessId + ".tmp";
                try
                {
                    byte[] bytes = new byte[HashLength + Plan.Count * 4];
                    var offsets = bytes.AsSpan(HashLength);
                    CollectionsMarshal.AsSpan(Plan).CopyTo(MemoryMarshal.Cast<byte, uint>(offsets));
                    SHA256.HashData(offsets, bytes.AsSpan(0, HashLength));
                    File.WriteAllBytes(temporary, bytes);
                    File.Move(temporary, Path, true);
                }
                catch (Exception e) when (FileError(e))
                {
                    Console.WriteLine("[warm] Profile unavailable, continuing without saving.");
                    Path = null;
                    try { File.Delete(temporary); }
                    catch (Exception inner) when (FileError(inner)) { }
                }
            }
        }

        internal static Warmup Attach(Translator translator)
        {
            if (string.IsNullOrWhiteSpace(DirectoryPath) || !Path.IsPathFullyQualified(DirectoryPath) ||
                !Directory.Exists(DirectoryPath)) return null;
            var instance = new Warmup(translator);
            ByMemory.Add(translator.Memory, instance);
            return instance;
        }

        public static bool TryGet(IMemoryManager memory, out Warmup warm)
        {
            warm = null;
            return DirectoryPath != null && ByMemory.TryGetValue(memory, out warm);
        }

        private Warmup(Translator translator)
        {
            _translator = translator;
            _workers = new Thread[Math.Clamp(Environment.ProcessorCount / 3, 1, 5)];
            for (int i = 0; i < _workers.Length; i++)
            {
                _workers[i] = new Thread(Compile)
                {
                    IsBackground = true,
                    Name = "NX.Translate." + i,
                    Priority = ThreadPriority.BelowNormal
                };
                _workers[i].Start();
            }
        }

        public void Ready(ulong address, ulong size, Func<string> digest)
        {
            if (size < 4 || address > ulong.MaxValue - size) return;
            lock (_images)
            {
                if (!_closed) _sources.Add((address, address + size, digest));
            }
        }

        private void Add(ulong start, ulong end, string digest)
        {
            string path = Path.Combine(DirectoryPath, digest + ".v1.offsets");
            var image = new Image { Start = start, End = end, Path = path };
            try
            {
                image.Read();
            }
            catch (Exception e) when (FileError(e))
            {
                return;
            }
            Console.WriteLine($"[warm] RX {start:X} length={end - start} profile={digest[..10]} count={image.Plan.Count}");
            _images.Add(image);
            foreach (uint offset in image.Plan)
            {
                if (!_pending.TryAdd((image, offset))) break;
            }
        }

        internal void Observe(ulong address, long started)
        {
            if (_warming || (address & 3) != 0) return;
            lock (_images)
            {
                if (_closed) return;
                for (int n = _sources.Count - 1; n >= 0; n--)
                {
                    var item = _sources[n];
                    if (address >= item.Start && address <= item.End - 4)
                    {
                        _sources.RemoveAt(n);
                        try
                        {
                            Add(item.Start, item.End, item.Identity());
                        }
                        catch (InvalidMemoryRegionException)
                        {
                            // The image stopped being readable before the first translation.
                        }
                        break;
                    }
                }
                foreach (var image in _images)
                {
                    if (address < image.Start || address > image.End - 4) continue;
                    image.OnDemand++;
                    image.Spent += System.Diagnostics.Stopwatch.GetTimestamp() - started;
                    uint offset = (uint)(address - image.Start);
                    if (image.Seen.Count < Limit && image.Path != null && image.Seen.Add(offset))
                    {
                        image.Plan.Add(offset);
                        if ((++image.New & 8191) == 0) image.Write();
                    }
                    return;
                }
            }
        }

        private static void Log(Image image)
        {
            long ms = image.Spent * 1000 / System.Diagnostics.Stopwatch.Frequency;
            Console.WriteLine($"[warm] segment={image.Start:X} took={ms}ms misses={image.OnDemand} new={image.New} prepared={image.Ahead}");
        }

        private void Compile()
        {
            _warming = true;
            foreach (var (image, offset) in _pending.GetConsumingEnumerable())
            {
                if (image.Stopped) continue;
                _gate.EnterReadLock();
                try
                {
                    if (image.Stopped) continue;
                    ulong address = image.Start + offset;
                    if (!_translator.Functions.TryGetValue(address, out _) && _translator.Memory.IsMapped(address))
                    {
                        _translator.GetOrTranslate(address, ExecutionMode.Aarch64);
                        Interlocked.Increment(ref image.Ahead);
                    }
                }
                catch (Exception e) when (e is ArgumentException || e is InvalidOperationException ||
                                           e is IndexOutOfRangeException || e is NotSupportedException ||
                                           e is InvalidMemoryRegionException)
                {
                    image.Stopped = true;
                    Console.WriteLine("[warm] Background translation stopped for this image.");
                }
                finally
                {
                    _gate.ExitReadLock();
                }
            }
        }

        // A single invalidation can touch several images. Pause every
        // background decoder while the translator removes old functions.
        internal IDisposable BeginInvalidate() => new Pause(_gate);

        private sealed class Pause : IDisposable
        {
            private readonly ReaderWriterLockSlim _gate;
            internal Pause(ReaderWriterLockSlim gate)
            {
                _gate = gate;
                gate.EnterWriteLock();
            }

            public void Dispose() => _gate.ExitWriteLock();
        }

        public void Remove(ulong va, ulong size)
        {
            ulong end = size > ulong.MaxValue - va ? ulong.MaxValue : va + size;
            lock (_images)
            {
                _sources.RemoveAll(item => item.Start < end && item.End > va);
                using var pause = BeginInvalidate();
                for (int n = _images.Count - 1; n >= 0; n--)
                {
                    var item = _images[n];
                    if (item.End > va && item.Start < end)
                    {
                        item.Stopped = true;
                        _images.RemoveAt(n);
                        item.Write();
                        Log(item);
                    }
                }
            }
        }

        public void Dispose()
        {
            lock (_images)
            {
                if (_closed) return;
                _closed = true;
            }
            ByMemory.Remove(_translator.Memory);
            Remove(0, ulong.MaxValue);
            _pending.CompleteAdding();
            foreach (var worker in _workers) worker.Join();
            _pending.Dispose();
        }
    }
}
