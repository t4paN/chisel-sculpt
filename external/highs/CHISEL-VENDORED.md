# HiGHS, vendored

HiGHS v1.16.0 (commit f3f113d), MIT licence (`LICENSE.txt`, third-party notices in
`THIRD_PARTY_NOTICES.md`). Source: https://github.com/ERGO-Code/HiGHS

Used by Quad flow's patch layout to pick whole row counts per patch side (a small
mixed-integer program). Built static, single-threaded calls, through the top-level
`CMakeLists.txt` here with tests, apps, examples, zlib and HiPO forced off by Chisel's
`CMakeLists.txt`.

## Trimmed

Left out of the upstream tree: `app/`, `check/`, `docs/`, `examples/`, `highspy*/`,
`nuget/`, `subprojects/`, `extern/catch`, `extern/cli11`, Bazel/Meson/Nix files.

## Patched

- `CMakeLists.txt`: the two `add_subdirectory(app)` calls (and `examples`) only run if
  `app/` exists. Marked `# CHISEL`.

## Web notes

- emscripten's default 64 KB stack overflows inside HiGHS (shows as "null function" in
  an iostream at -O3); Chisel links the web build with `-sSTACK_SIZE=1MB`.
- Compiled `-Oz` on the web: +2.0 MB raw / +0.8 MB gzip on the wasm, ~1.3x slower
  than -O3. Off by default on the web (`CHISEL_WITH_HIGHS`) until Quad flow ships.

## Upgrading

Copy the same folders from the new tag, re-apply the `# CHISEL` guard, rebuild native,
`build-web` and `build-web64` with `-DCHISEL_WITH_HIGHS=ON`.
