# Third-party dependencies

`tools/setup_extern.ps1` fetches the two large build dependencies that are not
vendored in this repository:

- `CommonLibSSE-NG` (tag `v17.0.0`, with submodules)
  https://github.com/alandtse/CommonLibSSE-NG
- `nifly`
  https://github.com/ousnius/nifly

The small API headers required to compile the plugin are vendored here:

- `SKSEMenuFramework-API` - SKSE Menu Framework public header (LGPL-2.1;
  see its `LICENSE`). Header-only use, resolved dynamically at runtime.
- `MagelightUI-API` - Magelight UI C++ API headers.
- `PrismaUI-API` - PrismaUI public API header.
- `MeshRenderingFramework-API` - Mesh Rendering Framework public header
  (GPL-3.0; see `LICENSE` and `SOURCE.txt`). Header-only use, DLL resolved at
  runtime with `GetModuleHandleW`.

None of these are linked into `OMilkEconomy.dll`; they are runtime-optional
interfaces. See `THIRD_PARTY_NOTICES.md` for details.
