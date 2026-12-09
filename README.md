```
 ____  _            _    _
| __ )| | __ _  ___| | _| |__   _____  __
|  _ \| |/ _` |/ __| |/ / '_ \ / _ \ \/ /
| |_) | | (_| | (__|   <| |_) | (_) >  <
|____/|_|\__,_|\___|_|\_\_.__/ \___/_/\_\
```
A small, Turing-complete bytecode virtual machine with a simple assembly language and assembler/interpreter.

## Links
- Docs: [docs/docs.md](docs/docs.md)
- ISA reference: [docs/isa.md](docs/isa.md)  
- Examples: [examples/](examples/)  
- License: [LICENSE](LICENSE)

## Build
It's plain C99 with no dependencies: `src/vm.c` is the VM (`bbx`), `src/asm.c` is the assembler (`bbxc`).

### Unix-like
Run `make` (any C compiler; set `CC` to choose one). `make check` assembles every example.

### Windows
Install [Zig](https://ziglang.org) (`winget install zig.zig`) and run `build.bat`. To use another compiler, set `CC` first, e.g. `set CC=clang`.

## Examples

Assemble and run the Hello World example:
```sh
./bbxc examples/helloworld.bbx hello.bcx
./bbx hello.bcx
```

Or compile an arbitrary program (there are many examples)
```sh
./bbxc path/to/program.bbx program.bcx
./bbx program.bcx
```
## License
This project is Free Software under the [GPLv3](LICENSE) license.
