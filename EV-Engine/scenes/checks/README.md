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

| `check_glass.evscene` | Bokšanský's Whitted Spheres (glass sphere, hollow glass shell, sphere lamp, checkerboard) at the origin; camera = the glTF's own camera "Figure7" (0, 2.8, −8.55), 5.96° down, fov 30 | glass (M3 6d–6f), next to the reference images |
| `check_sky_chess.evscene` | A Beautiful Game at the origin (only the 16 pawn heads are glass: transmission 1, tint 0.8 from 6e on), camera low at the board edge along the black pawn row | glass + GGX dielectrics under the physical sky. Golden hour: untick Follow PC clock, Day of year 172, Clock time 20:15 (sun 4.9° at az 302.6°) or 19:15 (13.2°). Close-up camera used for the 6d pictures: position (0.36, 0.085, −0.115), looking at (0.22, 0.075, −0.157), fov 22 |
| `check_glass_cornell.evscene` | the same box; both spheres smooth glass (white, transmission 1, IOR 1.5) | glass (M3 6d–6f): caustics, UseNee A/B, white furnace (raise `MaxBounces` to 64 there: glass paths are long) |
| `check_glass_tint.evscene` | `check_glass_cornell` with tinted glass: left amber attenuation color (0.95, 0.55, 0.15), right teal (0.25, 0.75, 0.85), attenuation distance 0.3 m | Beer–Lambert absorption (M3 6e) |
| `check_glass_rough.evscene` | `check_glass_cornell` with rough glass: left roughness 0.15, right 0.5 (clear, IOR 1.5) | rough glass (M3 6f): frosted look, blurred caustics, UseNee A/B, white furnace (rough glass loses a little energy by design: single-scattering microfacets) |

Mesh order of `CornellBox-Sphere.obj` after EV's import: 0 left sphere, 1 right sphere, 2 white walls, 3 lamp (emissive
10), 4 red wall, 5 blue wall.

| `check_emitters.evscene` | Bokšanský's Walter Globe (rough glass globe, roughness 0.3 × its land/sea roughness texture, area lamp, striped wall) at the origin; camera = the glTF's "ZoomOut" (0.031, 0.954, −6.087), 3° up, fov 30 | rough glass (M3 6f), emissive NEE + MIS, double-sided emitters |
| `check_cornell_2026.evscene` | Bokšanský's Cornell Box 2026 (slatted pendant lamp, carved block, mirror ribbon, glass block) at the origin; camera = the glTF's "Concept_Camera" (0, 1.6, −4.55), 7° down, fov 46 | the hero scene: everything at once; lit only through the pendant's slats, so very noisy (light through glass and the mirror: Russian roulette in step 7, caustic options later) |

How a glTF camera becomes EV's: EV mirrors glTF's z, so position (x, y, −z) and rotation quaternion (−x, −y, z, w).

How the glTF check scenes were made (Assimp's OptimizeGraph merges nodes, so they are not written by hand): open an
empty `.evscene`, drag the model in from the Assets panel, File > Save Scene, then move the root to the origin and set
the camera in the file.
