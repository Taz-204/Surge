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

- `vortex_script_host.exe --selftest` runs 23 checks: failure isolation, capability denial, hot reload with rollback, plugin bindings, and the protocol. It exits with 0 on success, 1 on failure. CI runs this.
- `vortex_script_host.exe --console` runs a text console with `load`, `run`, `reload`, `unload`, `list`, `errors`, and `help`.
- `vortex_script_host.exe --serve` (Windows) serves the protocol on the per-user named pipe `\\.\pipe\vortex-script-host-<username>`. Only the current user can connect. Remote clients are rejected. Each connection must send `hello` with the token from `%LOCALAPPDATA%\VortexScriptHost\session.token`. The file is recreated at each start and deleted on exit.
- `vortex_script_host --serve-stdio` runs one protocol session over stdin and stdout. Set `VORTEX_SESSION_TOKEN` first. It works on any platform and is useful for testing.
- Both serve modes accept `--plugins <config.json>`.

## Protocol

Newline-delimited JSON, protocol version 1. Each request is `{"id", "method", "params"}`. Each response is `{"id", "ok", "result"}` or `{"id", "ok": false, "error": {"code", "message"}}`. Log and error events come before the response: `{"event", "seq", "data"}`.

Methods: `hello`, `script.load`, `script.reload`, `script.run` (with `timeoutMs`, default 250, max 10000), `script.unload`, `script.list`, `host.shutdown`. Every method except `hello` needs a successful `hello` first. Limits: 1 MB per line, 512 KB per script source. Three failed hellos close the connection.

## Plugins (Windows)

A plugin is a DLL that exports `vortex_plugin_init`. The C ABI is in `include/vortex/plugin_api.h`. The plugin registers `vortex.<name>` bindings that take one string and return one string. Plugins never get Lua state or VM pointers.

- The config lists DLL names relative to `<exe folder>/plugins/`. Example: `config/plugins.json`.
- Paths must resolve inside `plugins/`. DLLs are loaded with `LOAD_LIBRARY_SEARCH_SYSTEM32` and the ABI version is checked.
- Bindings are visible to scripts loaded after the plugin is loaded. Plugins are unloaded after scripts stop.
- The sample plugin `vortex_sample_plugin.dll` (built by CMake, copied to `plugins/`) registers `vortex.sample.echo`, which needs the `sample` capability.
- Signature verification is not implemented yet. Only DLLs you place in the `plugins` folder are loaded.

## Layout

```
src/scripting/ScriptTypes.h      IDs, states, error records
src/scripting/VMManager.{h,cpp}  Luau state, sandboxing, time budget, memory cap, lifecycle, reload and rollback
src/scripting/BindingRegistry.*  Host functions; builds each script's `vortex` table
src/bindings/CoreBindings.*      Built-in bindings (vortex.log.*)
src/plugins/PluginBinding.*      Lua trampoline for plugin bindings
src/plugins/PluginLoader.*       Loads plugin DLLs (Windows), registers their bindings
src/plugins/PluginConfig.*       Reads the plugin list
include/vortex/plugin_api.h      Public plugin C ABI (version 1)
plugins/sample/                  Sample plugin DLL (Windows)
src/ipc/LineChannel.*            Transport-independent line I/O with size limits
src/ipc/Session.*                Protocol v1: auth, script methods, events, serve loop
src/ipc/PipeServer.*             Per-user named pipe server (Windows)
src/ServeMode.*                  --serve-stdio, plugin config handling, arg parsing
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

nlohmann/json 3.11.3 is downloaded at configure time. To use a local checkout, add `-DJSON_SOURCE_DIR=C:\path\to\json`.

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
- The Linux build (console, self-test, `--serve-stdio`) was tested with GCC against Luau 0.745. The Windows window, named pipe server, and plugin loader were not compiled or run before this commit. CI builds the Windows exe and runs the self-test.
- The plugin system has no GUI integration yet. Plugins load only in the serve modes.
