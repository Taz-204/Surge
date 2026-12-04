# Vortex Luau Scripting Host (starter)

A minimal embedding of Luau for `Vortex.exe`. It covers VM setup, sandboxing, a time budget, a capability-gated binding registry, and script lifecycle with error records.

**Status:** written against the Luau C API without a local build. Build it once against your Luau version before relying on it (see *Verify first* below).

## Layout

```
src/scripting/ScriptTypes.h      Ids, states, error records
src/scripting/VMManager.{h,cpp}  Owns lua_State, allocator, interrupt budget, lifecycle
src/scripting/BindingRegistry.*  Host function registry; builds the per-script `vortex` table
src/bindings/CoreBindings.*      Built-in bindings (vortex.log.*)
src/main.cpp                     Demo harness
```

## Build

```sh
cmake -S . -B build                          # fetches Luau from GitHub
cmake -S . -B build -DLUAU_SOURCE_DIR=/path/to/luau   # or use an existing checkout
cmake --build build --config Release
./build/vortex_script_demo
```

The default is Luau `0.745`, the latest GitHub release I could confirm. Set `VORTEX_LUAU_TAG` to the exact version `Vortex.exe` uses if it differs.

## How it works

- **Isolation:** each script gets its own thread from `lua_newthread`, made with `luaL_sandboxthread`. Scripts share read-only libraries but cannot change globals for each other.
- **Capabilities:** a binding has an optional capability. A script receives only the bindings it was granted, so an ungranted call fails as an unknown name (`vortex.log` is nil for a script without `log`).
- **Budget:** a per-resume wall-clock slice, checked from Luau's interrupt hook. Luau does not expose instruction counts, so this is time-based, not instruction-based.
- **Memory:** a custom allocator enforces `memoryLimitBytes`. Allocations past the limit fail, and Luau reports a memory error in the running script.
- **Errors:** every compile, runtime, binding, or budget failure becomes a `ScriptError` with a phase, message, and best-effort traceback. Errors go to the error sink and to `errors()`. Failed scripts do not affect other scripts.

## Adding a binding

1. Write a `lua_CFunction` in `src/bindings/` (or a new file). Validate arguments and raise errors with a `"vortex: "` prefix so they are classified as Binding errors.
2. Register it in a registration function:
   ```cpp
   registry.add({"vortex.workspace.open", "workspace.read", workspaceOpen});
   ```
3. Call that registration function from `VMManager`'s constructor, or from the host via `vm.addBinding(...)`.
4. Grant the capability when loading scripts: `vm.load("name", src, {"workspace.read"})`.

Bindings added after a script is loaded do not appear in that script. Reload it to pick them up.

## Known gaps

- No yielding host calls yet. Scripts run to completion or budget expiry within one `run()`.
- No IPC, no hot reload, no state persistence across reloads.
- The VM is not thread-safe. Marshal all calls onto one thread.

## Verify first

These parts depend on the exact Luau version and should be checked against its headers before you rely on them:

- `lua_callbacks(L)->userdata` and `->interrupt` (interrupt signature `(lua_State*, int gc)`)
- `luau_load(...)` with `env = 0` uses the thread's sandboxed globals
- `luaL_traceback` on an errored thread returns a usable stack
- `luaL_ref` / `luaL_unref` are available through `lualib.h`
- Luau's CMake target names (`Luau.VM`, `Luau.Compiler`) and option names (`LUAU_BUILD_CLI`, `LUAU_BUILD_TESTS`)
