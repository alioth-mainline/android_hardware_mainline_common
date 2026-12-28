# Agent Notes

> See the repository root `AGENTS.md` (`hardware/mainline/common/AGENTS.md`)
> and `docs/` for shared code style, formatting, workflow, and commit
> conventions. This file only covers what's specific to this directory.

This directory is the Mesa GBM graphics allocator: AIDL allocator V2,
Stable-C mapper V5, and a legacy Gralloc 4 module. Read `README.md` for
properties, packaging, and the handle ABI.

## What this is

One allocator process (`android.hardware.graphics.allocator-service.gm`)
registers `IAllocator/default`. Clients load `mapper.gm` directly. Both
share `libgralloc_gm`, which talks to Mesa GBM. The vendor APEX module is
`com.android.hardware.graphics.allocator.gm`; the manifest name stays
`com.android.hardware.graphics.allocator`. The mapper library suffix is
`gm`.

Keep this HAL generic. Board values belong in `vendor.gralloc.*`
properties, not in the allocator sources.

## Map of the code

| Path | Role |
|------|------|
| `src/aidl/` | Allocator service, init rc, VINTF fragment |
| `src/mapper_stablec/` | Stable-C mapper V5 and its metadata |
| `src/gralloc4/` | Legacy Gralloc 4 module |
| `src/gralloc_gbm_mesa.cpp` | GBM allocate, import, lock, free |
| `src/gbm_mesa_loader.cpp` | `dlopen` of `libgbm_mesa` |
| `src/include/drm/gralloc_handle.h` | Native handle ABI |
| `apex/` | Vendor APEX manifest, rc rewrite, file contexts |

Build modules: `libgralloc_gm`, `gralloc.gm`, `mapper.gm`,
`android.hardware.graphics.allocator-service.gm`,
`com.android.hardware.graphics.allocator.gm`.

## Invariants

- Keep `gralloc_handle_t` at version 5 with `prime_fd` and `metadata_fd`.
  Do not put process-local pointers in the handle. Consumers must use this
  component's `src/include/drm/gralloc_handle.h`.
- `PIXEL_FORMAT_FOURCC` and `PLANE_LAYOUTS` must describe the same plane
  count. Mesa's `dri2_from_dma_bufs()` rejects a mismatch.
- Allocate and import must use the same backing width, height, and format
  for a given Android format.
- CPU lock paths and mapper plane layouts must use the allocated buffer
  stride.
- Format and layout choices that probing cannot know stay opt-in
  `vendor.gralloc.*` properties, documented in `README.md`. Defaults must
  keep working on every device that uses this HAL.
- Serialize `gbm_bo_map()` and `gbm_bo_unmap()`. Mesa's GBM DRI backend
  uses one non-thread-safe context per `gbm_device`.
- Opening a primary DRM node must drop master so the composer can take it.
- Update `README.md` in the same change when properties, handle ABI,
  formats, or packaging change.

`interfaces/graphics/composer/drmfb-hidl` imports handles through AOSP
`external/libdrm`'s older `<android/gralloc_handle.h>` and does not work
with this allocator until that handle definition is updated. Pair this
allocator with a composer that reads mapper metadata, such as
`external/drm_hwcomposer-upstream`.

Board SELinux policy lives outside this directory, in
`device/mainline/common/sepolicy/vendor/`.

## Framework Interaction (AOSP source)

When you need to check how the framework talks to this allocator/mapper
stack, look at:

- `hardware/interfaces/graphics/allocator/aidl/` - the `IAllocator` AIDL
  interface this HAL implements.
- `hardware/interfaces/graphics/mapper/stable-c/` - the Stable-C mapper V5
  ABI (`AIMapper`) this HAL implements; clients load it directly.
- `frameworks/native/libs/ui/Gralloc5.cpp` (and `include/ui/Gralloc5.h`) -
  the framework-side client that loads the mapper and calls `IAllocator`.
- `frameworks/native/libs/nativewindow/AHardwareBuffer.cpp` - the public
  NDK API built on top of the above.
- `external/mesa3d/src/util/u_gralloc/u_gralloc_imapper5_api.cpp` and
  `external/mesa3d/src/gallium/frontends/dri/dri2.c` - Mesa's import of
  mapper FourCC and plane layouts.

## Commit Conventions

Commit subject prefix: `mainline/common: intf/graphics/allocator/gbm_mesa: `.
See the `git-commit-style` skill (+ root `AGENTS.md` for the subject prefix)
for the rest of the message format.
