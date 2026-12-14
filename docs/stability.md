# API stability

From 1.0.0 libwma follows [Semantic Versioning 2.0.0](https://semver.org): a change that can break code written
against the public API waits for the next major version, a minor version only adds, and a patch only fixes.

## What the public API is

| Public | Not public |
|---|---|
| What `#include <wma/wma.hpp>` declares in `namespace wma`, and the factories | The backend headers it leaves out on purpose (`SdlWindowManager.hpp`, ...), anything in a `detail` namespace, and members whose names start with `_` |
| The CMake package (`find_package(wma)`, `wma::wma`) and the options in [building.md](building.md) | The source tree under `src/` and the backends' private headers |
| The behaviour these docs describe: events, window states, present pacing, audio devices | Log messages, and performance |

Aura3D exposes some of these types in its own public headers (`wma::Key`, `wma::WindowBackend`,
`wma::IWindowManager`), so a breaking change here is a breaking change there too: Aura3D 1.x requires libwma 1.x.

## What each version number promises

| Release | May contain |
|---|---|
| Patch, 1.0.x | Fixes, documentation, performance |
| Minor, 1.x.0 | New functions, types, backends and options; deprecations |
| Major, x.0.0 | Removals and changes announced as deprecations before |
| Pre-release, 1.1.0-rc.1 | What the release will contain, not yet confirmed on every platform |

Something to be removed is marked `[[deprecated("use ... instead")]]` in a minor release, listed in the CHANGELOG
under **Deprecated**, and removed no earlier than the next major release.

libwma is a static library: there is no ABI promise. Build it again, and what links it, with each release.
