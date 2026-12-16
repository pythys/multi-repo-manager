# Development

## tools

- [clang-format](https://clang.llvm.org/docs/ClangFormat.html) linter
- [clang-tidy](https://clang.llvm.org/extra/clang-tidy/) static analyzer
- [clang](https://clang.llvm.org/) compiler
- [cmake](https://cmake.org) build generator
- [conan](https://conan.io) package manager
- [docker](https://docs.docker.com/engine/install/) containerization
- [gcc](https://gcc.gnu.org/git/?p=gcc.git) compiler
- [gdb](git://sourceware.org/git/binutils-gdb.git) debugger (gcc)
- [lldb](https://lldb.llvm.org) debugger (clang)
- [make](https://www.gnu.org/software/make) orchestrator and builder
- [rumdl](https://github.com/rvben/rumdl) markdown linter
- [zensical](https://zensical.org/) documentation generator
- [ninja](https://github.com/ninja-build/ninja) builder

`Dockerfile` can be used as a reference for steps to build the project

## installing tools

Most tools are available through standard package managers (`apt`, `brew`,
`dnf`, `pacman`). Some tools may not be packaged or require specific
installation:

```sh
# conan
mise use -g conan@latest

# rumdl
pipx install rumdl

# zensical
pipx install zensical
```

## development setup

```sh
make clean
make build
make lint
make test
```

To get help on tasks `make help`

## documentation

Documentation is built with `make docs` and published from `build/docs` to
GitHub Pages on pushes to `master`.

## compile options

```sh
make COMPILER=gcc build
make COMPILER=clang BUILDTYPE=Debug build
```

## static linux build

Linux release binaries are fully static, built against musl in the Alpine
based `Dockerfile`. CMake links with `-static` when it detects a non-glibc C
library; glibc builds keep dynamic libc.

- release packages into `build/`: `make static`
- docker image `mrm`: `make dockerize`

Both use docker or podman (override with `CONTAINER=podman`).

## test options

- all tests: `make test`
- unit tests: `make TESTTYPE=unit test`
- integration tests: `make TESTTYPE=integration test`

## static analysis

- all files:    `make scan`
- single file:  `make SCANFILTER='src/main\.cpp$' scan`
- pattern:      `make SCANFILTER='src/.*\.cpp$' scan`

## debugging

- Using gdb: `gdb build/mrm/mrm`
- Using lldb: `lldb build/mrm/mrm`

## versioning

Single source of truth is the `VERSION` file. To propagate the version to all
other files:

```sh
make version
```

To update the version and propagate it:

```sh
make VERSION=1.2.3 version
```

This updates all versioned files including:

- `VERSION`
- `CMakeLists.txt`
- `mkdocs.yml`
- `conanfile.py`
- `docs/install.md`
- `README.md`

## libraries

All libraries fetched using Conan.

- [boost](https://github.com/boostorg/boost)
- [cli11](https://github.com/CLIUtils/CLI11)
- [ftxui](https://github.com/ArthurSonzogni/FTXUI)
- [googletest](https://github.com/google/googletest)
- [libgit2](https://github.com/libgit2/libgit2)
- [yaml-cpp](https://github.com/jbeder/yaml-cpp)
