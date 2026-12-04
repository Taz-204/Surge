# Vortex Luau Scripting Host

One Windows executable, `vortex_script_host.exe`, that embeds Luau. There is no server and no network component. On start it runs a self-test, then opens an interactive console in the same window.

## Using it

Double-click `vortex_script_host.exe`, or run it from PowerShell. The self-test prints 11 checks, then the `vortex>` prompt appears.

Commands:

```
load <name> <file> [grant ...]   compile and load a script; grants such as "log"
run <id>                         run a script for one time slice
reload <id> <file>               hot-reload a script
unload <id>                      release a script
list                             show scripts and their versions
errors                           show recorded errors
help, quit
```

Example session:

```
load game hello.luau log
run 1
reload 1 hello_v2.luau
run 1
```

`hello.luau` contains `vortex.log.info("hello")`. Script file paths are relative to the folder you run the exe from.

## Hot reload

`reload` compiles the new source before touching the running version. If it doesn't compile, the old version keeps running. If it compiles but fails during its first run, the host rolls back to the last version that completed a run and logs a warning. Later failures in a version that has already run are not rolled back.

## Layout

```
src/scripting/ScriptTypes.h      IDs, states, error records
src/scripting/VMManager.{h,cpp}  Luau state, sandboxing, time budget, memory cap, lifecycle, reload and rollback
src/scripting/BindingRegistry.*  Host functions; builds each script's `vortex` table
src/bindings/CoreBindings.*      Built-in bindings (vortex.log.*)
src/main.cpp                     Self-test and console
```

## Build

```sh
cmake -S . -B build
cmake --build build --config Release
build\Release\vortex_script_host.exe
```

To use a local Luau checkout instead of downloading it, add `-DLUAU_SOURCE_DIR=C:\path\to\luau`. The default Luau version is set by `VORTEX_LUAU_TAG` (`0.745`). Set it to the version `Vortex.exe` uses.

## Sandboxing and limits

- Each script runs on its own thread with sandboxed globals.
- A script only sees the bindings it was granted. An ungranted `vortex.*` table does not exist for it.
- Each run is limited to a time slice (250 ms by default). Luau does not expose instruction counts, so the limit is time-based.
- Memory is capped by a custom allocator (64 MB by default).
- Failures in one script don't affect others.

## Adding a binding

1. Write a `lua_CFunction` in `src/bindings/`. Raise errors with a `"vortex: "` prefix so they are classified as binding errors.
2. Register it: `registry.add({"vortex.workspace.open", "workspace.read", workspaceOpen});`
3. Grant the capability when loading: `load name file workspace.read`.

Bindings added after a script loads are not visible to it until it is reloaded.

## Limits

- Scripts run to completion or budget expiry within one `run`. There are no yielding host calls yet.
- Reloads don't carry state over; each version starts fresh.
- Not thread-safe. Use it from the console thread only.
- Built and tested on Linux with GCC against Luau 0.745. The Windows build runs in CI, and the self-test runs there too.
