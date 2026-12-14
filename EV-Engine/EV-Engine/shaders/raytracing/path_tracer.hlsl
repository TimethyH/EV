// The path tracer (M3). Compiled at runtime by ShaderLibrary::LoadSource("path_tracer", L"cs_6_6"); saving this file
// or pt_common.hlsli while EV runs recompiles it.
//
// One thread per Scene panel pixel, ONE path per frame: a camera ray through a random point of the pixel, followed
// bounce by bounce; its radiance is added to the running average in Accumulation.

#include "pt_common.hlsli"
#include "pt_bsdf.hlsli"

// Every surface is glTF metal-roughness (GGX + Lambert, pt_bsdf.hlsli) with its instance's base color + emission;
// lights = the sky, the sun disk, emissive surfaces and point lights.
// Hot reload: edit and save.
static const uint MaxBounces = 64; // path length cap; Russian roulette ends most paths long before it

// Step 7: Russian roulette (A/B switch: on and off converge to the same image, on is faster).
static const bool UseRussianRoulette = true;
static const uint RussianRouletteStartBounce = 2; // loop passes 0 and 1 always run (pbrt-v4: RR from depth > 1)

// Step 3c: the white furnace test. On = every surface reflects ALL light (albedo 1) and the sky is the same in every
// direction (FurnaceSky). Then every pixel must converge to exactly FurnaceSky: the helmet disappears. Anything still
// visible is energy the path tracer loses (darker) or invents (brighter). Emission is ignored here, so "pixel = sky"
// stays the exact answer in any scene.
static const bool WhiteFurnace = false;
static const float3 FurnaceSky = float3(1.0, 1.0, 1.0);

// Step 3d-3: true = no sky light at all (black outside), so a scene is lit ONLY by its emissive surfaces. Needed for
// the Cornell box: McGuire's box has no front wall, so the sky would shine in.
static const bool SkyOff = false;

// Step 4c: true = next-event estimation (one shadow ray to a light point at every hit); false = BSDF sampling only, as
// in step 3. Flip it to compare: both must converge to the SAME image, NEE with far less noise.
static const bool UseNee = true;

// Step 5c-2: true = env NEE (one shadow ray toward a sky direction picked by SampleEnvironment at every hit), combined
// with the bounce ray that misses by MIS. false = the sky is only found by bounce rays, as before. Both must converge to
// the SAME image; with a bright sun, env NEE has far less noise. Unlike lamp NEE it also runs in the white furnace:
// the furnace sky is a light too, so the furnace checks the MIS weights.
static const bool UseEnvNee = true;

// Step 5d-2: sun NEE (a shadow ray to a point on the sun disk at every hit), MIS with the miss branch. The sun is a
// light next to the sky (L = L_sky + L_sun); off in the white furnace and with SkyOff.
static const bool UseSunNee = true;

// What a ray that leaves the scene sees.
float3 EnvironmentRadiance(float3 direction)
{
    // The furnace wins over SkyOff: a furnace with a black sky makes every pixel 0 and tests nothing.
    if (WhiteFurnace)
    {
        return FurnaceSky;
    }
    if (SkyOff)
    {
        return float3(0.0, 0.0, 0.0);
    }
    return SkyRadiance(direction);
}

// SKY-4b: the share of the sun's light (rgb, 0 … 1) that crosses the air from the top of the atmosphere down to the
// camera's height, along the sun's centre direction (SKY-1's LUT; 0 below the horizon, 1 with the HDR sky). One value
// for the whole scene: EV's scenes span metres, the air's scale height is 8 km.
float3 SunTransmittance()
{
    if (CameraAltitude < 0.0)
        return float3(1.0, 1.0, 1.0);

    float camHeight = BottomRadius + max(CameraAltitude, PlanetRadiusOffset);
    float3 camera = float3(0.0, camHeight, 0.0);
	
    float cosZenith = dot(SunDirection, normalize(camera));
    if (RaySphereIntersect(camera, SunDirection, float3(0.0, 0.0, 0.0), BottomRadius).x > 0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    float2 uv = TransmittanceLutParamsToUv(camHeight, cosZenith);
    float3 transmittance = TransmittanceLut.SampleLevel(LinearClampSampler, uv, 0).rgb;

    return transmittance;
}

// MIS weight (4d) of a sample taken with strategy A when strategy B could have made the same light path (Veach's power
// heuristic, β = 2). pdfA, pdfB: both per solid angle, for the SAME direction; (x, 0) gives 1, (0, 0) gives 0.
float PowerHeuristic(float pdfA, float pdfB)
{
    if (pdfA + pdfB <= 1e-10)
        return 0.0;
    
    float pA = pdfA * pdfA;
    float pB = pdfB * pdfB;
    return pA / (pA + pB);
}

// Survival chance q = min(1, max channel of throughput · etaScale) (pbrt-v4 PathIntegrator::Li, rrBeta).
float RussianRouletteSurvival(float3 throughput, float etaScale)
{
    float3 undampedColor = throughput * etaScale;
    float maxStrength = min(max(undampedColor.x, max(undampedColor.y, undampedColor.z)), 1.0);
    return maxStrength;
}

// The running average of every sample since the last reset. RGBA32F: fp16 would stop changing after ~1000 samples
// (the 1/n step falls below fp16 precision; the same reason RC-0's reference texture is fp32).
RWTexture2D<float4> Accumulation : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThreadID.xy;
    if (any(pixel >= OutputSize))
    {
        return;
    }

    // A random point inside the pixel instead of its centre: averaged over many frames this is anti-aliasing.
    uint rng = RandomSeed(pixel, FrameIndex);
    const float2 jitter = float2(RandomFloat(rng), RandomFloat(rng));
    const float2 uv = (pixel + jitter) / float2(OutputSize);
    RayDesc ray = MakeCameraRay(uv);
    float3 radiance = float3(0.0, 0.0, 0.0); // light gathered along the path so far
    float3 throughput = float3(1.0, 1.0, 1.0); // how much of light found further along still reaches the camera
    float bsdfPdf = 1.0; // PdfBsdf of the direction the ray left the previous surface with (MIS at a lamp hit)
    bool fromGlass = false; // the last bounce was a delta glass lobe (no NEE ran there: MIS weight 1 at the next light)
    float etaScale = 1.0; // product of η² over the path's refractions; feeds only the roulette's q
	// Follow the path backwards from the camera. A miss = the sky lights it (weighted by what the bounces let through);
    // a hit = the GGX + Lambert BSDF (pt_bsdf.hlsli), sampled by SampleBsdf. Paths that don't escape within
    // MaxBounces add nothing (rare since the roulette).
    // SKY-4b: the sun as the scene receives it, for all three places that add sunlight (pdfs unchanged: T dims the
    // light, not the disk).
    float3 transmittedSun = SunTransmittance() * SunRadiance;
    for (uint bounce = 0; bounce < MaxBounces; ++bounce)
    {
        // Russian roulette at the loop top, since the glass bounce ends with `continue`
        if (UseRussianRoulette && bounce >= RussianRouletteStartBounce)
        {
            float raySurvival = RussianRouletteSurvival(throughput, etaScale);
            if (RandomFloat(rng) < raySurvival)
            {
                throughput /= raySurvival;
            }
            else
            {
                break;
            }
        }
        HitInfo info = TraceScene(ray);
        if (info.hit == false)
        {
            // MIS (5c-2): env NEE at the last hit already added its share of this sky direction, so a bounce ray gets
            // the other share. Weight 1 when no env NEE ran before it: the camera ray, env NEE off (= NOT the env
            // NEE block's condition, De Morgan: !(UseEnvNee && !SkyOff) = !UseEnvNee || SkyOff), or after glass (6d).
            if (bounce == 0 || !UseEnvNee || SkyOff || fromGlass)
            {
                radiance += throughput * EnvironmentRadiance(ray.Direction);
            }
            else
            {
                float powerHeuristicWeight = PowerHeuristic(bsdfPdf, EnvironmentPdf(ray.Direction));
                radiance += throughput * EnvironmentRadiance(ray.Direction) * powerHeuristicWeight;
            }

            // Sun (5d-2b): a ray that leaves inside the sun disk sees the sun too, on top of the sky (L = L_sky + L_sun).
            // MIS against sun NEE (pdf 1/Ω), the same pattern as the sky above.
            float cosSun = dot(ray.Direction, SunDirection);
            if (cosSun >= SunCosThetaMax && !SkyOff && !WhiteFurnace)
            {
                if (bounce == 0 || !UseSunNee || fromGlass)
                {
                    radiance += throughput * transmittedSun;
                }
                else
                {
                    float powerHeuristic = PowerHeuristic(bsdfPdf, 1.0 / ((2.0 * Pi) * (1.0 - SunCosThetaMax)));
                    radiance += throughput * transmittedSun * powerHeuristic;
                }
            }


            break;
        }
        float2 triangleUv = TriangleUV(info.instanceID, info.primitiveIndex, info.barycentrics);
        float3 texColor = InstanceData[info.instanceID].hasBaseColorTexture ? MaterialTextures[NonUniformResourceIndex(info.instanceID * PtTextureSlots + TextureSlotBaseColor)].SampleLevel(LinearWrapSampler, triangleUv, 0).rgb : float3(1.0, 1.0, 1.0);
        float2 metallicRough = InstanceData[info.instanceID].hasMetallicRoughnessTexture ? MaterialTextures[NonUniformResourceIndex(info.instanceID * PtTextureSlots + TextureSlotMetallicRoughness)].SampleLevel(LinearWrapSampler, triangleUv, 0).gb : float2(1.0, 1.0);
        float3 albedo = WhiteFurnace ? float3(1.0, 1.0, 1.0) : InstanceData[info.instanceID].baseColor.xyz * texColor;
        // 6c: glTF base color = factor × texture (sRGB view, so already linear); a missing texture counts as 1.
        float3 emission = WhiteFurnace ? float3(0.0, 0.0, 0.0) : InstanceData[info.instanceID].emission.xyz;
        float metallic = InstanceData[info.instanceID].metallic * metallicRough.y;
        float roughness = InstanceData[info.instanceID].roughness * metallicRough.x;
        // 6c: glTF metal-rough texture: g = roughness, b = metallic; every BSDF call below uses these two locals.
        // S0 1b: glTF emission = factor × strength × texture(uv); only with a texture (the null view reads 0).
        emission = InstanceData[info.instanceID].hasEmissiveTexture ? emission * MaterialTextures[NonUniformResourceIndex(info.instanceID * PtTextureSlots + TextureSlotEmissive)].SampleLevel(LinearWrapSampler, triangleUv, 0).xyz : emission;
        if (info.hit == true)
        {
            SurfaceHit surface = GetSurfaceHit(ray, info);

            // 6e: a back-face hit ends a run inside the glass (info.t long): Beer–Lambert, before any light found from here.
            if (!surface.frontFace && !WhiteFurnace && InstanceData[info.instanceID].transmission > 0.0)
            {
                float3 attenuationColor = InstanceData[info.instanceID].attenuationColor;
                float attenuationDistance = InstanceData[info.instanceID].attenuationDistance;
                float travelledDistance = info.t;
            	
            	float3 beerLambert = BeerLambertTransmittance(attenuationColor, attenuationDistance, travelledDistance);
                throughput *= beerLambert;
            }
            // Emitters are one-sided (4c+): light only leaves their front, unless the material is double-sided (S0 1a);
            // the same rule here and in NEE below, or UseNee on/off converge to different images.
            // MIS (4d): a light found by a bounce ray could also have been found by NEE at the previous surface, so it
            // counts with the bounce's share; NEE below gets the other share. Camera ray: only this way exists, so the weight is 1.
            // cosLight needs no abs on a back hit: GetSurfaceHit already turned geometricNormal towards the ray.
            bool doubleSided = InstanceData[info.instanceID].doubleSided == 1;
            if (surface.frontFace == true || doubleSided)
            {
                if (UseNee)
                {
                    float weight = 1;
                    if (bounce > 0 && !fromGlass)
                    {
                        // light pdf = how likely NEE would have picked THIS point, per solid angle (t = distance)
                        float pdfArea = EmissivePdfArea(info.instanceID, info.primitiveIndex);
                        float cosLight = dot(surface.geometricNormal, -ray.Direction);
                        float lightPdf = (info.t * info.t * pdfArea) / cosLight;
                        weight = PowerHeuristic(bsdfPdf, lightPdf);
                    }
                    radiance += throughput * emission * weight;
                }
                else
                {
                    radiance += throughput * emission;
                }
            }
            
            // 6d: glTF transmission t = a coin per hit: glass with chance t, else the opaque BSDF below (unbiased mix).
            const bool glassLobe = RandomFloat(rng) < InstanceData[info.instanceID].transmission;

            // 6d: the glass bounce (a delta lobe: no NEE, no pdf, throughput × the sample's weight only). side = +1
            // reflect / −1 refract: the new direction must be on that side of the real triangle, the next ray starts there.
            if (glassLobe)
            {
                // 6f D: α = roughness²; effectively smooth (α ≤ 0.001, pbrt-v4) keeps 6d's exact glass, else rough glass.
                GlassSample glassSample = (GlassSample) 0;
            	if (roughness * roughness <= 0.001)
				{
            		glassSample = SampleSmoothGlass(surface.shadingNormal, -ray.Direction, surface.frontFace, InstanceData[info.instanceID].ior, rng);
                }
                else
                {
                    glassSample = SampleRoughGlass(surface.shadingNormal, -ray.Direction, surface.frontFace, InstanceData[info.instanceID].ior, roughness * roughness, rng);
                }
                // 6f: a lost rough-glass sample (weight 0: ωi on the wrong side of n) ends the path.
                if (all(glassSample.weight <= 0.0))
                {
                    break;
                }
                float side = glassSample.refracted ? -1.0 : 1.0;
                if (side * dot(glassSample.direction, surface.geometricNormal) <= 0.0)
                {
                    break;
                }
                ray.Origin = OffsetRay(surface.position, side * surface.geometricNormal);
                ray.Direction = glassSample.direction;
                ray.TMin = 0.0;
                ray.TMax = 1e30;
                throughput *= glassSample.weight;
                // a refraction scaled throughput by 1/η² (η = ior entering, 1/ior leaving); a reflection by 1
                if (glassSample.refracted)
                {
                    float eta = surface.frontFace ? InstanceData[info.instanceID].ior : 1.0 / InstanceData[info.instanceID].ior;
                    etaScale *= (eta * eta);
                }
                fromGlass = true;
                continue;
            }

            // NEE: one light point per hit. f = albedo/π of THIS surface, so it uses the throughput before the albedo
            // multiply below; cosLight / d² turns the area pdf into a solid-angle one. cosLight ≤ 0 = behind the light.
            // × the MIS weight: NEE's share of this path (neeBsdfPdf = PdfBsdf of the direction to the light).
            if (UseNee && EmissiveLightCount > 0 && !WhiteFurnace)
            {
                LightSample lightSample = SampleEmissiveLight(rng);
                float3 direction = lightSample.position - surface.position;
                float sqLength = dot(direction, direction);
                float cosLight = dot(lightSample.normal, -normalize(direction));
                doubleSided = InstanceData[lightSample.instanceID].doubleSided == 1;
                // S0 1a: lightSample.normal is the light's FRONT normal, so behind a double-sided light cosLight < 0;
                // |cosLight| then serves the test, the pdf and the estimate below (pbrt-v4: Triangle::PDF uses AbsDot).
                cosLight = doubleSided ? abs(cosLight) : cosLight;
                direction = normalize(direction);
                float cosSurface = dot(surface.shadingNormal, direction);
                if (cosSurface > 0 && cosLight > 0 && IsVisible(OffsetRay(surface.position, surface.geometricNormal), lightSample.position))
                {
                    float3 f = EvalBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, direction);
                    float neeBsdfPdf = PdfBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, direction);
                    float lightPdf = (sqLength * lightSample.pdfArea) / cosLight;
                    float powerHeuristicWeight = PowerHeuristic(lightPdf, neeBsdfPdf);
                    radiance += throughput * f * lightSample.emission * cosSurface * cosLight / (sqLength * lightSample.pdfArea) * powerHeuristicWeight;
                }
            }

            // Env NEE (5c-2): one sky direction per hit, picked ∝ the importance map, MIS-weighted against the bounce ray.
            // Unlike lamp NEE: the pdf is already per sr (no cosLight / d²), and the sky has no point to aim at.
            if (UseEnvNee && !SkyOff)
            {
                EnvSample envSample = SampleEnvironment(float2(RandomFloat(rng), RandomFloat(rng)));
                bool validPdf = envSample.pdf > 0.0;
                float cosSurface = dot(surface.shadingNormal, envSample.direction);
                if (validPdf && cosSurface > 0 && IsVisibleDirection(OffsetRay(surface.position, surface.geometricNormal), envSample.direction))
                {
                    float3 f = EvalBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, envSample.direction);
                    float3 L = EnvironmentRadiance(envSample.direction);
                    float3 skyEstimate = f * L * cosSurface / envSample.pdf;
                    float neeBsdfPdf = PdfBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, envSample.direction);
                    float powerHeuristic = PowerHeuristic(envSample.pdf, neeBsdfPdf);
                    radiance += throughput * skyEstimate * powerHeuristic;
                }
            }

            // Sun NEE (5d-2a): one direction on the sun disk per hit (SampleSun, pdf 1/Ω).
            if (UseSunNee && !WhiteFurnace && !SkyOff)
            {
                SunSample sunSample = SampleSun(float2(RandomFloat(rng), RandomFloat(rng)));
                bool validPdf = sunSample.pdf > 0.0;
                float cosSurface = dot(surface.shadingNormal, sunSample.direction);
                if (validPdf && cosSurface > 0 && IsVisibleDirection(OffsetRay(surface.position, surface.geometricNormal), sunSample.direction))
                {
                    float3 f = EvalBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, sunSample.direction);
                    float3 L = transmittedSun;
                    float3 sunEstimate = f * L * cosSurface / sunSample.pdf;
                    float neeBsdfPdf = PdfBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, sunSample.direction);
                    float powerHeuristic = PowerHeuristic(1.0 / ((2.0 * Pi) * (1.0 - SunCosThetaMax)), neeBsdfPdf);
                    radiance += throughput * sunEstimate * powerHeuristic;
                }

            }

            // Point lights (5d-3): NEE only, one shadow ray to EVERY point light (no random pick). A point has no size, so
            // a bounce ray or the camera can never hit it: NEE is the only strategy, so no MIS, weight 1. Point lights are
            // inside the scene (like the lamp), so they stay on with SkyOff; off in the furnace, like lamp NEE.
            if (!WhiteFurnace)
            {
                for (uint lightIndex = 0; lightIndex < PointLightCount; ++lightIndex)
                {
                    PointLight pointLight = PointLights[lightIndex];
                    float3 toLight = pointLight.position - surface.position;
                    float dSq = dot(toLight, toLight);
                    float3 dirToLight = normalize(toLight);
                    float cosLight = dot(surface.shadingNormal, dirToLight);
                    if (cosLight > 0.0 && IsVisible(OffsetRay(surface.position, surface.geometricNormal), pointLight.position))
                    {
                        float3 lightRadiance = pointLight.intensity * cosLight / dSq;
                        float3 f = EvalBsdf(albedo, metallic, roughness, surface.shadingNormal, -ray.Direction, dirToLight);
                        radiance += throughput * f * lightRadiance;
                    }
                }
            }
            
            // Bounce (6b): pick ωi with the BSDF's own shape (SampleBsdf), weight f·cos/pdf with pdf = PdfBsdf; a pick
            // below the surface (pdf or cos 0) ends the path. bsdfPdf keeps the pdf for the next hit's MIS weight.
            float3 wo = -ray.Direction;
            const InstanceInfo instanceInfo = InstanceData[info.instanceID];
        	// Off the triangle along the geometric normal; the light's direction around the smooth shading normal.
            
            ray.Origin = OffsetRay(surface.position, surface.geometricNormal);
            ray.Direction = SampleBsdf(albedo, metallic, roughness, surface.shadingNormal, wo, rng);
            ray.TMin = 0.0;
            ray.TMax = 1e30;
            
            float3 f = EvalBsdf(albedo, metallic, roughness, surface.shadingNormal, wo, ray.Direction);
            float pdf = PdfBsdf(albedo, metallic, roughness, surface.shadingNormal, wo, ray.Direction);
        	
        	// Remembered for the next hit: if this ray finds a lamp, its MIS weight needs this pdf.
            float cosNewSurface = dot(surface.shadingNormal, ray.Direction);
            if (pdf <= 0 || cosNewSurface <= 0)
            {
                break;
            }
            // 6c D2: above the shading normal but below the real triangle = a leak into the object: end the path.
            // (NEE needs no such check: its shadow ray would hit this triangle itself.)
            if (dot(ray.Direction, surface.geometricNormal) <= 0.0)
            {
                break;
            }
            bsdfPdf = pdf;
            throughput = throughput * f * cosNewSurface / bsdfPdf;
            fromGlass = false;
        }
    }
    
    
    // Running average: start at the stored average, step 1/(n+1) toward this sample (n = SampleCount, 0 after a reset
    // so the old contents count zero times).
    float3 accumulated = (Accumulation[pixel].xyz + (radiance - Accumulation[pixel].xyz) / (SampleCount + 1));
    Accumulation[pixel] = float4(accumulated, 1.0);
}
