# lang

Self-hosted 64-bit systems language. Compiles directly to machine code without LLVM or an external linker.

Arena allocation (no GC or manual free), explicit types, `T!Err` errors, bounds and overflow checks, modules, and direct C FFI. Work in progress, no real name or spec yet. See `examples/` and `compiler/`.

## Build

Requires Linux (`x86_64` builds without a C compiler; `arm64` and `riscv64` use `cc`).

```sh
./build.sh
./build/lang run examples/mandelbrot.lang
./build/lang build examples/wc.lang -o wc
./build/lang gpu examples/gpu.lang --backend spirv -o kernel.spv
```

Run `./build.sh test` for bootstrap verification and the test suite (uses `qemu`, `node`, and `wine` if installed).

## Bootstrap

The compiler is written in itself (`compiler/`) and can be built in three ways:

- `bootstrap/stage0/`: `x86_64` machine-code chain (`hex0 -> asm0 -> lang0`), no C compiler (`./build.sh`).
- `bootstrap/c/`: minimal C99 bootstrap compiler for `x86_64`, `arm64`, `riscv64` (`./build.sh c`).
- Existing `build/lang` binary (`./build.sh fast`).

After one self-recompilation, all three produce bit-for-bit identical binaries (`./build.sh verify`).

## Targets

| Target | Status | Notes |
| --- | --- | --- |
| `x86_64-linux` | Main | Optimizer, safety checks, threads, C FFI |
| `arm64-linux`, `riscv64-linux` | Self-hosting | No register allocator, overflow checks, FFI, or threads |
| `x86_64-windows` | Partial | Basic code and threads; no file I/O, CLI args, or FFI |
| `wasm64-wasi` | Partial | Runs on Node; no file I/O, CLI args, threads, or FFI |
| `*-freestanding` | Minimal | Flat binary or import-free `.wasm`, no OS runtime |
| GPU (`spirv`, `msl`, `ptx`, `wgsl`) | Codegen only | Emits compute shaders, no host dispatch |

Not done yet: file/line numbers in errors, `lang run` outside `x86_64-linux`, growable compiler buffers.

## Donations

| Coin | Address |
| --- | --- |
| BTC | `bc1q68ttx65e5sp4s4fqlmexpzfwvpqeqhsmj5evz5` |
| ETH | `0x5F6de567C02c81217558e44F281e13aEBB0b4479` |
| LTC | `ltc1q8kgpgd9pp3wcx7cy8plhl865v65uhyz0w340fu` |
| SOL | `4nMLD83679oUDPV8d9MzmeuSeGt32mAaaqCE5Ynd4R6E` |
| XMR | `4AwR9ct777WZiJFA7SYyC4J2v1zjNUPN67VYddJsMbzfXpGT7hheaRBZuRn8f5uj7d1XHThnBbUmcVbKpqdF534nDuNToZv` |
