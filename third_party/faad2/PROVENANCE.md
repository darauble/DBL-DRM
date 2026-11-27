# faad2: provenance

`third_party/faad2` is the part of FAAD2 2.11.2 that DBL-DRM builds: `libfaad/`, `include/` and upstream's `COPYING`, `AUTHORS`, `README` and `ChangeLog`, unchanged.

| | |
|---|---|
| Upstream | <https://github.com/knik0/faad2> |
| Version | `2.11.2` (tag `2.11.2`, commit `673a22a`, "release FAAD2 2.11.2") |
| Licence | GNU GPL version 2 or later (`COPYING`, `README`) |

It is compiled with `DRM_SUPPORT` (upstream ships that as a separate `libfaad_drm`), into `libdbldrm.so.1`, with its symbols hidden. Left out: the `frontend` tool, the fuzzers, the docs and the Bazel and CMake files.
