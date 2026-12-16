# Showcase scenes

Good-looking scenes for the 🖼 Gallery, the portfolio and the paper's figures. The list, and when each one gets
revisited, is in `docs/path-tracing/plan.md`, section "Check + showcase scenes" (tier 2). The small check scenes are
in `../checks/`.

Open one with `OceanRenderer.exe --scene scenes/showcase/<name>.evscene` (working directory `EV-Engine\`), or with
File > Open Scene.

## `atrium.evscene` (first version 2026-12-11)

Crytek Sponza (McGuire's `sponza_nobanner.obj`) as the set, turned 90° so the open courtyard runs north-south and
the sun can reach its floor. In the middle a stone plinth (`plinth.obj`, 2.4 × 0.9 × 1.2 m, made for this scene)
carries the chess set (A Beautiful Game), a frosted globe, the Damaged Helmet, the Cook-Torrance watch (scaled ×3)
and the Whitted Spheres' reflective sphere. Above the plinth hangs the area
emitter from the Walter Globe scene (1.3 × 1.0 m, emissive strength 25, about 1.8 m above the plinth top); the globe is the
Walter Globe's etched glass sphere at radius 0.14 m.

The models come from `assets/` (not in git: copy `sponza`, `chess`, `damaged_helmet`, `walter_globe`,
`cook_torrance_watch` and `whitted_spheres` from the other PC). The plinth lives here because `assets/` is ignored.

| Object | Where (metres; +x east, +y up, +z north) |
|---|---|
| Sponza | scale 0.01 (the OBJ is in cm), courtyard centre at the origin, floor at y = 0, turned 90° about y |
| Plinth | base centred on the origin, top at y = 0.9 |
| Chess | (−0.62, 0.9, 0.05), turned −20° |
| Damaged Helmet | (0.62, 1.12, 0), scale 0.24, turned 25° |
| Globe | (0, 1.04, 0.38), radius 0.14 |
| Cook-Torrance watch | (0, 0.945, −0.38), scale 3 (21 cm across), lying flat, display towards the camera |
| Mirror sphere | (1.0, 1.02, −0.38), radius 0.12 (Whitted's "Reflective sphere": white, metallic 0.45, roughness 0) |
| Overhead light | the Walter Globe file's quad moved down 1.3 m: about (0, 2.7, 0.8), facing down |
| Camera | (0, 2.3, −3.8), looking north, 18° down |

### Settings that `.evscene` does not save

| Setting | Where | Value |
|---|---|---|
| Enable Path Tracing | Path Tracing panel | on |
| Follow PC clock | Light Parameters > Time of day | off (the clock would put the sun wherever the PC's time is) |
| Day of year | same | 172 (21 June); latitude 52°, longitude 5°, UTC offset +1 (the defaults) |
| Clock time | same | **19:45** = the "evening lamp" picture: the sun is low (behind the west wing), the overhead emitter is the key light. **12:40** = the "noon sun" picture: the sun stands due south, 61° up, and shines down the courtyard |
| Physical sky, Sun disk | Path Tracing panel | defaults (on) |

Pictures (2026-12-11, laptop, 1690 × 958 crop of the viewport): `Resources/Screenshots/PathTracing/Showcase/`
`atrium_v1_evening_lamp.png` (~100 s) and `atrium_v1_noon_sun_30s.png` (both before the watch + mirror sphere),
`atrium_v1b_evening_watch_mirror.png` (~60 s, everything).

### Known gaps (revisit at these steps)

- Everything is grey except the emitters and the watch (its materials are plain factors, no textures): the path
  tracer has no base color textures yet (M3 step 6c). After 6c the banners and curtains give color bleeding, the chess
  set gets its wood and marble, the helmet its paint.
- Sponza's plants and chains render as solid cards (no alpha cutout yet, S0 task 2).
- The globe and the chess set's glass pieces are opaque until the glass step.
- No normal maps until 6c.
- The scene is 213 meshes (the watch alone is 134); the path tracer's per-instance tables hold 256
  (`g_maxRtInstances` in `systems/path_tracer.h`, `MaxRtInstances` in `pt_common.hlsli`; the Path Tracing panel shows
  "Instances: 213 / 256"). Meshes over the limit would be left out of the TLAS.

The scene was composed by placing each model once in EV, saving, and setting the transforms in the file by hand.
Every mesh keeps its imported material (no `"material"` index in the mesh entries), so re-importing a model picks up
loader changes.
