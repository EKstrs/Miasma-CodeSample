# Miasma: screen-space darkness effect for Unreal Engine 5

Miasma is a post process plugin that spawns in the dark areas of the scene and drags the image along with it, driven by a GPU simulation and by any Niagara GPU emitter.

**Portfolio page with video and breakdown:** [ekstrs.github.io/miasma](https://ekstrs.github.io/miasma.html)

- **Engine:** Unreal Engine 5.8, C++, HLSL
- **Cost:** 1.94 ms at 2560×1440 on an RTX 3060 Ti (ProfileGPU, standalone, averaged over 7 frames)
- **This repo:** the C++ side of the plugin, about 3,700 lines

> **The shader files are not included.** This repository contains only the C++ for reading purposes. It does not build into a working plugin on its own. The passes are explained on the portfolio page.

This effect was heavily inspired by the Dark Veil effect from Alan Wake 2. I built the engine integration, the Niagara data interface and the artist tools. The shader passes were developed with AI assistance based on my analysis of the effect, and every change was reviewed and debugged by me.

## What's in here

| File | What it does |
|---|---|
| `MiasmaSceneViewExtension.h/.cpp` | The core. A scene view extension that subscribes to UE's post process chain at the motion blur slot (linear HDR, before bloom and tonemapping) and schedules about 20 compute and pixel passes with RDG. It also owns the history buffers that are reprojected every frame. |
| `MiasmaFlowDataInterface.h/.cpp` | A custom GPU Niagara data interface with one function, `WriteParticle`. Each Niagara system instance gets its own small texture that its particles write into, and the render pass draws them as quads into the shared flow field. |
| `MiasmaProfile.h/.cpp` | Data asset that goes into a post process volume's Blendables list (`IBlendableInterface`). Every field has an override checkbox and volumes blend by weight and priority. |
| `MiasmaSettings.h/.cpp` | The blended settings, and the conversion from artist units (centimetres, seconds, 0–1 strengths) to the values the shaders use. |
| `MiasmaEmitterPreset.h/.cpp` | Per-emitter look: draw order, blend mode, quad mode (Sprite, Velocity Aligned, Vector Stamp), strength, atlas, size limits and fades. |
| `MiasmaProjectSettings.h` | Project-wide defaults under Project Settings. |
| `Miasma.h/.cpp` | Module startup: maps the shader directory and registers the scene view extension. |

## How it works, briefly

1. **Lighting only:** the frame is divided by surface reflectance, which leaves roughly how much light reaches each pixel. Then a depth-aware blur softens it without bleeding across edges.
2. **Where it can spawn:** a darkness mask built from the lighting, stronger towards the screen edges and fading out near the camera.
3. **The veil:** a GPU particle simulation spawns in the dark areas, drifts and evaporates. Its density is kept between frames and reprojected to the new camera.
4. **One shared flow field:** a full resolution 2D motion buffer that three sources add into: creeping foreground detail, the ambient veil, and particles from any Niagara GPU emitter.
5. **Applied in two passes:** two-phase flow mapping displaces the image along the flow, and an advected blur smears it, splitting the colour channels and darkening long streaks.

## Credits

The original Dark Veil effect in Alan Wake 2 is by Daniel Kończyk and Damian Olechowski ([ArtStation](https://www.artstation.com/artwork/xDPVPm)).

## Licence

No licence is granted. The code is shared for reading and review only; all rights reserved. If you'd like to use any of it, get in touch.
