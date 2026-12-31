# Direct branches into guest hooks

A translated ARM64 tail jump can enter another function without consulting the guest dispatch table. A probe on the destination can therefore miss some calls. For example, the frame-rate code probes FixedUpdate because FixedUpdate can jump directly to FixedProcess.

[The build check](../build/hook_check.py) reads the original executable ELF segments before Windows or Linux recompilation and when generating the portable plan. It compares unconditional immediate branches across trace boundaries with the desktop hook addresses and maps those addresses for Japanese builds. Local loops, calls with link and register jumps are outside this check.

To list the incoming branches for a local copy of both ARM64 libraries, run

```sh
python build/hook_check.py global path/to/data/native
python build/hook_check.py jp path/to/japanese/data/native
```

Each line gives the branch instruction and its destination. [The baseline](../game/hook-branches.json) records existing edges by region, then destination, with the space-separated instruction addresses in hexadecimal. The pinned Global libraries have 412 such paths and the Japanese libraries have 409. These are candidates for review. Some are optional acceleration paths and some have separate routing, such as the native GC stop adapter. A match alone cannot establish a gameplay bug.

The Global tail jump from `82c83454` to `AttachAbnormal` at `82c84454` can remain direct. Only the call from `CalculateAbnormal` at `83242ad4` has the hit record used by the real-time dodge hook. That instruction is a `BL` and the hook checks the return address `83242ad8`.

The build rejects a new caller even when the destination has other known callers. Inspect the calling trace and the hook's assumptions about arguments and the return address. If the hook must see that path, intercept a dispatched caller or route that edge explicitly and test it. Record only the reviewed address pair for the affected region. Avoid regenerating the entire baseline to silence a failure.

The source scan handles literal registrations, named addresses, and the current adapter tables. Extend the parser and its tests when introducing a new registration style. Runtime console addresses and dynamically computed destinations cannot be checked this way.
