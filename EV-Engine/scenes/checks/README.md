# Check scenes

Small scenes for the path tracer's checks (A/B, white furnace, before/after pictures). Every step's checks use the
same scene and settings, so pictures of different steps compare like with like. The scene list and the showcase
scenes are in `docs/path-tracing/plan.md`, section "Check + showcase scenes".

Open one with `OceanRenderer.exe --scene scenes/checks/<name>.evscene` (working directory `EV-Engine\`), or with
File > Open Scene.

## Settings that `.evscene` does not save

Set these by hand after opening a scene:

| Setting | Where | Value for the Cornell checks |
|---|---|---|
| Enable Path Tracing | Path Tracing panel | on (the Scene panel switches to "Path tracer (M3)") |
| Sun | Light Parameters > Time of day | below the horizon (evening/night): the box is lit only by its own lamp. The sun follows the PC clock at startup, so for a daytime run untick "Follow PC clock" and set Clock time to 00:00 |
| Physical sky, Sun disk | Path Tracing panel | defaults (on); at night they add almost nothing |
| `UseNee`, `WhiteFurnace`, `SkyOff`, `MaxBounces` | top of `shaders/raytracing/path_tracer.hlsl` (hot reload on save) | defaults (`true`, `false`, `false`, 8); flip one per A/B run and put it back |

Pictures: crop the 1000 × 700 box around the canvas (on a 2560 × 1600 screen with the default layout: x 780, y 343),
save them in `Resources/Screenshots/PathTracing/<step>/`.

## Scenes

| Scene | Content | Used for |
|---|---|---|
| `check_ggx_gold.evscene` | `CornellBox-Sphere.obj`; gold metal (1, 0.77, 0.34), roughness 0.2 (left) and 0.7 (right) | GGX evaluation + sampling (M3 6a/6b), white furnace, UseNee A/B |
| `check_ggx_plastic.evscene` | the same box; red plastic (0.8, 0.1, 0.1), roughness 0.5 (left) and 1.0 (right) | the dielectric mix: highlight on top of the diffuse color |
| `check_helmet.evscene` | Damaged Helmet alone (its own glTF materials: base color, metal-rough, normal + emissive textures), scale 1, turned 25°, camera 4.2 m in front; `sky4k.hdr` | emissive texture (S0 1b), material textures + normal maps (M3 6c). Daylight: untick Follow PC clock, Clock time 12:40 |

Mesh order of `CornellBox-Sphere.obj` after EV's import: 0 left sphere, 1 right sphere, 2 white walls, 3 lamp (emissive
10), 4 red wall, 5 blue wall.

Next, made at the step that first needs them: `check_emitters` (Walter
Globe), `check_sky_chess` (A Beautiful Game under the physical sky), `check_glass` (Whitted Spheres), and the Cornell
Box 2026 hero scene.
