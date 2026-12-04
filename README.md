# Vortex Script Host

A Windows application, `vortex_script_host.exe`, with an embedded Luau scripting engine. It's one exe with its own window. There is no server and no network component.

## Using it

Double-click `vortex_script_host.exe`.

- **Script tabs:** each tab holds one script. Type Luau in the editor. Click **New tab** to add a script.
- **Attach file...:** opens a `.luau` or `.lua` file in a new tab.
- **Execute:** loads the tab's script the first time, and reloads it after you edit it. Then it runs the script for one time slice. Output appears in the box at the bottom.

A script can call `vortex.log.info`, `vortex.log.warn`, and `vortex.log.error`. Output lines are numbered in the order they happen.

## Hot reload

After the first run, Execute reloads changed source. If the new source doesn't compile, nothing runs and the old version stays. If the new version fails on its first run, the host rolls back to the last version that finished a run cleanly and reports it in the output. Errors after a version has run successfully are reported, not rolled back.

## Command-line modes

- `vortex_script_host.exe --selftest` runs 11 checks for failure isolation, capability denial, and hot reload with rollback. It exits with 0 on success, 1 on failure. CI runs this.
- `vortex_script_host.exe --console` runs a text console with `load`, `run`, `reload`, `unload`, `list`, `errors`, and `help`.

## Layout

```
src/scripting/ScriptTypes.h      IDs, states, error records
src/scripting/VMManager.{h,cpp}  Luau state, sandboxing, time budget, memory cap, lifecycle, reload and rollback
src/scripting/BindingRegistry.*  Host functions; builds each script's `vortex` table
src/bindings/CoreBindings.*      Built-in bindings (vortex.log.*)
src/gui/GuiApp.{h,cpp}           Windows window: tabs, editor, output, Attach and Execute
src/SelfTest.{h,cpp}             Built-in checks
src/Console.{h,cpp}              Text console
src/main.cpp                     Entry points
```

## Build

```sh
cmake -S . -B build
cmake --build build --config Release
build\Release\vortex_script_host.exe
```

To use a local Luau checkout instead of downloading it, add `-DLUAU_SOURCE_DIR=C:\path\to\luau`. `VORTEX_LUAU_TAG` sets the Luau version (`0.745` by default). Set it to the version Vortex.exe uses.

## Sandboxing and limits

- Each script runs on its own thread with sandboxed globals.
- A script only sees the bindings it was granted. The GUI grants `log` to each tab's script.
- Each run is limited to a time slice (250 ms). Luau doesn't expose instruction counts, so the limit is time-based.
- Memory is capped at 64 MB.
- A failure in one script doesn't affect other scripts.
- The window runs scripts on its own thread. A script that hits the time limit pauses the window only briefly.

## Adding a binding

1. Write a `lua_CFunction` in `src/bindings/`. Raise errors with a `"vortex: "` prefix so they're classified as binding errors.
2. Register it: `registry.add({"vortex.workspace.open", "workspace.read", workspaceOpen});`
3. Grant the capability in the GUI or console: `load name file workspace.read`. In the GUI, add the grant in `execute()` in `src/gui/GuiApp.cpp`.

Bindings added after a script loads aren't visible to it until it's reloaded.

## Limits

- Scripts run to completion or budget expiry within one run. There are no yielding host calls yet.
- Reloads don't carry state over; each version starts fresh.
- The VM isn't thread-safe. Use it from the window or console thread only.
- The Linux build (console and self-test) was tested with GCC against Luau 0.745. The Windows window was not run before this commit. CI builds the Windows exe and runs the self-test.
