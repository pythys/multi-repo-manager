# Development

## tools

- [clang-format](https://clang.llvm.org/docs/ClangFormat.html) linter
- [clang-tidy](https://clang.llvm.org/extra/clang-tidy/) static analyzer
- [clang](https://clang.llvm.org/) compiler
- [cmake-format](https://github.com/cheshirekow/cmake_format) cmake linter
- [cmake](https://cmake.org) build generator
- [conan](https://conan.io) package manager
- [curl](https://curl.se) installer test, which is skipped without it
- [docker](https://docs.docker.com/engine/install/) or
  [podman](https://podman.io) containerization
- [gcc](https://gcc.gnu.org/git/?p=gcc.git) compiler
- [gdb](git://sourceware.org/git/binutils-gdb.git) debugger (gcc)
- [lldb](https://lldb.llvm.org) debugger (clang)
- [make](https://www.gnu.org/software/make) orchestrator and builder
- [rumdl](https://github.com/rvben/rumdl) markdown linter
- [zensical](https://zensical.org/) documentation generator
- [ninja](https://github.com/ninja-build/ninja) builder

`make scan` also needs `run-clang-tidy`, which some distributions package apart
from clang-tidy, for example in `clang-tools`.

`Dockerfile` can be used as a reference for steps to build the project

## installing tools

Most tools are available through standard package managers (`apt`, `brew`,
`dnf`, `pacman`). Some tools may not be packaged or require specific
installation:

```sh
# conan
mise use -g conan@latest

# cmake-format
pipx install cmake-format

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
- network tests: `make TESTTYPE=network test`
- all tests that work offline, after a build: `cd build && ctest -LE network`

The `network` label marks the tests that need internet access. They are part of
`make test`. All other tests use repos generated in a temp directory, and no
test reads your git config.

## static analysis

- all files:    `make scan`
- single file:  `make SCANFILTER='src/main\.cpp$' scan`
- pattern:      `make SCANFILTER='src/.*\.cpp$' scan`

## debugging

- Using gdb: `gdb build/mrm/mrm`
- Using lldb: `lldb build/mrm/mrm`

## versioning

Single source of truth is the `VERSION` file. CMake reads it, and the install
commands in the docs repeat it. To propagate the version to them:

```sh
make version
```

To update the version and propagate it:

```sh
make VERSION=1.2.3 version
```

The version must have the form `1.2.3`, with or without a leading `v`. Anything
else is refused before a file is written. The files that change are:

- `VERSION`
- `README.md`
- `docs/install.md`
- `docs/index.md`, regenerated from `README.md`

## continuous integration

`.github/workflows/ci.yml` builds and tests on glibc Linux, musl Linux and
macOS. Linting and static analysis run on glibc Linux only.

Actions are pinned to a commit, with the version in a comment. To update one,
look up the commit of the new tag, and take the `^{}` line when there is one:

```sh
git ls-remote https://github.com/actions/checkout 'v7*'
```

## releasing

1. Run `make VERSION=1.2.3 version` and commit the result.
2. Push the tag `v1.2.3`. It must match `VERSION`.

`.github/workflows/release.yml` then builds and tests every platform. Only when
all of them pass does one job publish the packages, together with a
`SHA256SUMS` file that `scripts/install.sh` verifies.

To try the installer against a local release, point `MRM_BASE_URL` at a
directory that holds `releases/download/v1.2.3/`:

```sh
MRM_BASE_URL="file://$PWD/fake" sh scripts/install.sh --version 1.2.3 --bin-dir /tmp/bin
```

## libraries

All libraries fetched using Conan.

- [boost](https://github.com/boostorg/boost)
- [cli11](https://github.com/CLIUtils/CLI11)
- [ftxui](https://github.com/ArthurSonzogni/FTXUI)
- [googletest](https://github.com/google/googletest)
- [libgit2](https://github.com/libgit2/libgit2)
- [yaml-cpp](https://github.com/jbeder/yaml-cpp)
