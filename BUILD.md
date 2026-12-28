# Building PPB

PPB is one SKSE VR plugin, `PPB.dll`.

## You need

| | |
|---|---|
| Visual Studio with the C++ desktop workload | the preset names "Visual Studio 18 2026"; change `generator` in `CMakePresets.json` for another one |
| CMake 3.21 or newer, vcpkg | the ones that come with Visual Studio are fine. Set `VCPKG_ROOT` |
| **CommonLibSSE-NG, VR enabled** | a source folder, not included here |
| **Havok 2010.2 SDK** | ⚠ proprietary, not included, not redistributable |

The Bullet 3.24 headers for the FSMP link are in `extern/bullet324` (zlib licence).

### Why the Havok SDK

Most VR plugins declare the few Havok structs they touch themselves. PPB uses the real headers in the three files that change ragdoll
joints and lists directly (`PivFix.cpp`, `NpcFingerTest.cpp`, `HandBox.cpp`). Everything else builds against CommonLib alone. Without the
SDK you can read and change the rest, but the plugin does not link.

## Build

```bat
cmake --preset vr -DCOMMONLIB_PATH="C:/path/to/CommonLibVR" -DPPB_HAVOK_SDK_SOURCE="C:/path/to/Havok/Source"
cmake --build --preset vr
```

The result is `build/vr/Release/PPB.dll` with a PDB. Add `-DMOD_OUTPUT="C:/.../SKSE/Plugins"` to copy the DLL into your mod folder after
every build. Close the game first: Windows locks a loaded DLL.

15 warnings C5033 from the Havok headers are normal.

## Folders

```
src/        the plugin. Every file starts with one line that says what it is
examples/   a Papyrus script and a C++ file that use the touch API
scripts/    PPB's own Papyrus scripts
data/       the settings files as they ship
meshes/     PPB's skeletons
extern/     Bullet headers
fomod/      the installer
docs/       16 = the touch API. The others are engineering notes from the 2.x time
```

Not in here, but in the release zip:

- `Precision Physic Bodies.esp` (test spells, and the quest that keeps NPCs the way you dressed them);
- the skeletons for the Erin Race and RS Children Overhaul, because they are based on other authors' work;
- the bone maps in `SKSE/Plugins/PPB/`, the installer's pictures and choice files.

`scripts/PPB_DeviceEquip.psc` compiles against Devious Devices and SeverActions. The shipped `.pex` does not need them.

## The source and the shipped DLL

The code is the one of the released DLL. Developer comments and the descriptions of the built-in test scripts were shortened for this
page, so a DLL you build yourself is not byte for byte the released one.
