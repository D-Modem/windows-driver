# Building

We build the driver with the toolchain of
[clang-retro](https://github.com/clang-retro), not with a Microsoft DDK.
One `dmodem.sys` operates on 2000, XP, 98 SE and ME.

```sh
make test                              # the tests of the shared code (cc, ASan/UBSan)
make driver CLANG_RETRO=/opt/clang-retro # dmodem.sys
make check  CLANG_RETRO=/opt/clang-retro # the imports of dmodem.sys: 2000, 98 SE, ME
make inf DMODEM=../D-Modem             # the modem INF files, from the INF of D-Modem
make inf-check DMODEM=../D-Modem       # make sure that these INF files agree with the INF of D-Modem
make engine DMODEM=../D-Modem          # dmodem-svc.exe, and its imports: 98, 2000
make engine-test DMODEM=../D-Modem     # the loopback line, on this machine
```

CMake builds all of these targets (`CMakeLists.txt`). The `Makefile` only
calls CMake. The build directory is `build`. CMake builds the driver and
the engine in their own build directories (`build/driver`, `build/engine`),
because each one uses clang-retro with a different config file
(`nt4-ddk`, `win32-picolibc`). The output goes into `build`:
`build/dmodem.sys`, `build/dmodem.pdb` and `build/dmodem-svc.exe`.

You can also use CMake directly:

```sh
cmake -S . -B build -DCLANG_RETRO=/opt/clang-retro -DDMODEM=../D-Modem
cmake --build build --target driver
ctest --test-dir build
```

The engine needs a D-Modem checkout (`DMODEM`) that has
D-Modem/D-Modem#148 (libdmodem on 98 to XP).

CI (`.github/workflows/ci.yml`) does all of these steps with the
`setup-toolchain` action of clang-retro. It uploads the driver, the
engine and the INF files.
