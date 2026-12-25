```
 ____  _            _    _
| __ )| | __ _  ___| | _| |__   _____  __
|  _ \| |/ _` |/ __| |/ / '_ \ / _ \ \/ /
| |_) | | (_| | (__|   <| |_) | (_) >  <
|____/|_|\__,_|\___|_|\_\_.__/ \___/_/\_\
```
A small virtual computer: 64-bit cells, 16 registers, about 20 instructions, and an assembler. Most of the standard library is written in Blackbox itself.

## Links
- Docs: [docs/docs.md](docs/docs.md)
- Instruction set: [docs/isa.md](docs/isa.md)
- Standard library: [lib/std.bbx](lib/std.bbx)
- Examples: [examples/](examples/)
- License: [LICENSE](LICENSE)

## Build
It's C-style C++17 with no dependencies: no exceptions, no RTTI and no standard library containers. `src/vm.cpp` is the VM (`bbx`), `src/asm.cpp` is the assembler (`bbxc`).

### Unix-like
Run `make` (any C++ compiler; set `CXX` to choose one). `make test` runs the examples and checks their output.

### Windows
Install [Zig](https://ziglang.org) (`winget install zig.zig`) and run `build.bat`. To use another compiler, set `CXX` first, e.g. `set CXX=clang++`.

## Example

```asm
.include "../lib/std.bbx"

main:   MOV R0, msg
        CALL println
        HALT

msg:    .str "Hello, world!"
```

```sh
./bbxc examples/hello.bbx hello.bcx
./bbx hello.bcx
```

## License
This project is Free Software under the [GPLv3](LICENSE) license.
