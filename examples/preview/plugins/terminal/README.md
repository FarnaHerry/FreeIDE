# FreeIDE Terminal Plugin

In-process side-panel terminal plugin (`freeide.terminal`) for FreeIDE, implementing the `freeide.side-panels` extension point and reading `ProjectContext` from the workbench environment.

## Features

- Opens a persistent shell session in the active project's local directory (or the user's home directory when no local project is open).
- Streams stdout/stderr output asynchronously and strips ANSI/VT escape sequences for clean display.
- Provides toolbar actions to **Clear**, send **Ctrl+C** (interrupt), and **Restart** the shell session.
- Supports English and Simplified Chinese UI labels following the FreeIDE locale.

## Build

Use CMake 3.24 or newer and the same HuxerUI SDK, compiler ABI, and configuration as the target FreeIDE build. Publish the app SDK with `FreeIDE-plugin-sdk`, then configure and package:

```sh
cmake -S examples/preview/plugins/terminal -B build-terminal \
  -DHUXERUI_HOME="$HUXERUI_HOME" \
  -DFREEIDE_PLUGIN_SDK="/path/to/FreeIDE-plugin-sdk/CONFIG"
cmake --build build-terminal --config CONFIG --target freeide-terminal-package
python3 /path/to/FreeIDE-plugin-sdk/pack_fpk.py \
  build-terminal/packages/freeide-terminal/CONFIG freeide-terminal.fpk
```

## Tests

To run the terminal session backend tests without the full plugin SDK:

```sh
cmake -S examples/preview/plugins/terminal -B build-terminal-tests \
  -DFREEIDE_TERMINAL_PLUGIN=OFF -DFREEIDE_TERMINAL_TESTS=ON
cmake --build build-terminal-tests
ctest --test-dir build-terminal-tests --output-on-failure
```
