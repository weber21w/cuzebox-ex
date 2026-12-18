# Building

This page is a starter guide for build-time options and local development workflow.

## General build notes

The project uses make-based builds with feature flags defined in `Make_config.mk` and `Make_defines.mk`.

The intent is:

- keep major optional features behind build flags
- keep defaults convenient for development
- make it possible to trim release builds later

## Notable build flags

These are the most relevant feature flags to document right now.

### Debugger

```make
FLAG_DEBUGGER=1
```

Current intent:

- default on for development
- should be possible to disable cleanly for lean builds

### API server

```make
FLAG_API_SERVER=1
```

Current intent:

- default on for development right now
- expected to default off before release

### Remote ROMs

```make
FLAG_REMOTE_ROMS=1
FLAG_REMOTE_ROMS_LIBCURL=1
```

Current behavior:

- `FLAG_REMOTE_ROMS=1` keeps the feature compiled in
- `FLAG_REMOTE_ROMS_LIBCURL=1` asks the build to use libcurl when development files are available
- if libcurl headers and link flags are not found, the build now falls back automatically to the older shell `curl` helper path instead of failing at compile time

This is especially helpful on Windows/MinGW setups where `curl/curl.h` may not be installed even though the standalone `curl` command exists.

If you want to force the fallback path explicitly, set:

```make
FLAG_REMOTE_ROMS_LIBCURL=0
```

## Config defaults for development

A few runtime config defaults are development-oriented for now and may change before release.

Examples:

- `ApiServer=1` for current development convenience
- expected to become `0` by default before release

## Documentation-related build idea

If you want nice local docs rendering, the included `mkdocs.yml` can be used independently of the emulator build.

Example:

```bash
pip install mkdocs-material
mkdocs serve
```

## TODO

This page should later document:

- platform-specific package requirements
- SDL-related dependencies
- Windows notes
- Linux notes
- Emscripten/Web notes
- example release build commands
