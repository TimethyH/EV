#pragma once

/*
 *  Copyright(c) 2020 Jeremiah van Oosten
 *
 *  Permission is hereby granted, free of charge, to any person obtaining a copy
 *  of this software and associated documentation files(the "Software"), to deal
 *  in the Software without restriction, including without limitation the rights
 *  to use, copy, modify, merge, publish, distribute, sublicense, and / or sell
 *  copies of the Software, and to permit persons to whom the Software is
 *  furnished to do so, subject to the following conditions :
 *
 *  The above copyright notice and this permission notice shall be included in
 *  all copies or substantial portions of the Software.
 *
 *  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 *  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 *  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
 *  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 *  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 *  FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 *  IN THE SOFTWARE.
 */

 /**
  *  @file Material.h
  *  @date October 30, 2020
  *  @author Jeremiah van Oosten
  *
  *  @brief Material class for scene loading.
  */

#include <DirectXMath.h>  // For vector types.

#include <map>     // For std::map
#include <memory>  // For std::unique_ptr and std::shared_ptr

namespace EV
{

    class Texture;

    // clang-format off
    struct alignas(16) MaterialProperties
    {
        // The Material properties must be aligned to a 16-byte boundary.
        // To guarantee alignment, the MaterialProperties structure will be allocated in aligned memory.
        MaterialProperties(
            const DirectX::XMFLOAT4 diffuse = { 1, 1, 1, 1 },
            const DirectX::XMFLOAT4 specular = { 1, 1, 1, 1 },
            const float specularPower = 128.0f,
            const DirectX::XMFLOAT4 ambient = { 0, 0, 0, 1 },
            const DirectX::XMFLOAT4 emissive = { 0, 0, 0, 1 },
            const DirectX::XMFLOAT4 reflectance = { 0, 0, 0, 0 }, const float opacity = 1.0f,
            const float roughness = 0.0f,
            const float metallic = 0.0f,
            const float indexOfRefraction = 0.0f, const float bumpIntensity = 1.0f,
            const float alphaThreshold = 0.1f
        )
            : diffuse(diffuse)
            , specular(specular)
            , emissive(emissive)
            , ambient(ambient)
            , reflectance(reflectance)
			, roughness(roughness)
			, metallic(metallic)
            , opacity(opacity)
            , specularPower(specularPower)
            , indexOfRefraction(indexOfRefraction)
            , bumpIntensity(bumpIntensity)
            , hasAmbientTexture(false)
            , hasEmissiveTexture(false)
            , hasDiffuseTexture(false)
            , hasSpecularTexture(false)
            , hasSpecularPowerTexture(false)
            , hasNormalTexture(false)
            , hasBumpTexture(false)
            , hasOpacityTexture(false)
			, hasMetallicRoughnessTexture(false)
        {
        }

        DirectX::XMFLOAT4 diffuse;
        //------------------------------------ ( 16 bytes )
        DirectX::XMFLOAT4 specular;
        //------------------------------------ ( 16 bytes )
        DirectX::XMFLOAT4 emissive;
        //------------------------------------ ( 16 bytes )
        DirectX::XMFLOAT4 ambient;
        //------------------------------------ ( 16 bytes )
        DirectX::XMFLOAT4 reflectance;
        //------------------------------------ ( 16 bytes )
        float metallic;
        float roughness;
        float opacity;                       // If opacity < 1, then the material is transparent.
        float specularPower;
        float indexOfRefraction;             // For transparent materials, IOR > 0.
        float bumpIntensity;                 // When using bump textures (height maps) we need
        // to scale the height values so the normals are visible.
//------------------------------------ ( 16 bytes )
        uint32_t hasAmbientTexture;
        uint32_t hasEmissiveTexture;
        uint32_t hasDiffuseTexture;
        uint32_t hasSpecularTexture;
        //------------------------------------ ( 16 bytes )
        uint32_t hasSpecularPowerTexture;
        uint32_t hasNormalTexture;
        uint32_t hasBumpTexture;
        uint32_t hasOpacityTexture;
        uint32_t hasMetallicRoughnessTexture;
        // S0 1a: added at the END on purpose. pixel.hlsl's Material cbuffer reads only the fields above, and a
        // constant buffer may be bigger than what the shader declares, so the raster shaders keep working unchanged.
        float    emissiveStrength = 1.0f; // glTF KHR_materials_emissive_strength: emitted light = emissive × this
        uint32_t doubleSided = 0;         // glTF material.doubleSided: 1 = an emitter shines from both sides
        // M3 6d: glTF KHR_materials_transmission (0 = opaque, 1 = all light that isn't reflected goes through). Also at
        // the end, for the same reason. The IOR (KHR_materials_ior) uses indexOfRefraction above.
        float    transmission = 0.0f;
        // M3 6e: glTF KHR_materials_volume, the glass's tint: white light that travels attenuationDistance (scene units)
        // inside comes out as attenuationColor. glTF's default distance is infinite (no absorption); EV stores that as
        // 0, so scene files and the panel never hold an infinity. Also at the end (raster cbuffer unchanged).
        DirectX::XMFLOAT3 attenuationColor = { 1.0f, 1.0f, 1.0f };
        float             attenuationDistance = 0.0f; // 0 = not set = no absorption
    };
    // clang-format on

    class Material
    {
    public:
        // These are the texture slots that can be bound to the material.
        enum class TextureType
        {
            Ambient,
            Emissive,
            Diffuse,
            Specular,
            SpecularPower,
            Normal,
            Bump,
            Opacity,
            MetallicRoughness,
            H0,
            NumTypes,
        };

        Material(const MaterialProperties& materialProperties = MaterialProperties());
        Material(const Material& copy);

        ~Material() = default;

        const DirectX::XMFLOAT4& GetAmbientColor() const;
        void                     SetAmbientColor(const DirectX::XMFLOAT4& ambient);

        const DirectX::XMFLOAT4& GetDiffuseColor() const;
        void                     SetDiffuseColor(const DirectX::XMFLOAT4& diffuse);

        const DirectX::XMFLOAT4& GetEmissiveColor() const;
        void                     SetEmissiveColor(const DirectX::XMFLOAT4& emissive);

        // S0 1a: glTF's emissive strength (1 = no change) and doubleSided flag (see MaterialProperties).
        float GetEmissiveStrength() const;
        void  SetEmissiveStrength(float strength);
        bool  IsDoubleSided() const;
        void  SetDoubleSided(bool doubleSided);

        const DirectX::XMFLOAT4& GetSpecularColor() const;
        void                     SetSpecularColor(const DirectX::XMFLOAT4& specular);

        float GetSpecularPower() const;
        void  SetSpecularPower(float specularPower);

        const DirectX::XMFLOAT4& GetReflectance() const;
        void                     SetReflectance(const DirectX::XMFLOAT4& reflectance);

        const float GetOpacity() const;
        void        SetOpacity(float opacity);

        float GetIndexOfRefraction() const;
        void  SetIndexOfRefraction(float indexOfRefraction);

        // M3 6d: glTF transmission factor (0 … 1), read by the path tracer's glass.
        float GetTransmission() const;
        void  SetTransmission(float transmission);

        // M3 6e: glTF volume attenuation (see MaterialProperties; distance 0 = no absorption).
        const DirectX::XMFLOAT3& GetAttenuationColor() const;
        void                     SetAttenuationColor(const DirectX::XMFLOAT3& color);
        float                    GetAttenuationDistance() const;
        void                     SetAttenuationDistance(float distance);

        const void SetMetallic(float metallic);
        const void SetRoughness(float roughness);
        // M3 6a: glTF metallicFactor / roughnessFactor (0 … 1), read by the path tracer.
        float GetMetallic() const;
        float GetRoughness() const;

        // When using bump maps, we can adjust the "intensity" of the normals generated
        // from the bump maps. We can even inverse the normals by using a negative intensity.
        // Default bump intensity is 1.0 and a value of 0 will remove the bump effect altogether.
        float GetBumpIntensity() const;
        void  SetBumpIntensity(float bumpIntensity);

        std::shared_ptr<Texture> GetTexture(TextureType ID) const;
        void                     SetTexture(TextureType type, std::shared_ptr<Texture> texture);

        // This material defines a transparent material
        // if the opacity value is < 1, or there is an opacity map, or the diffuse texture has an alpha channel.
        bool IsTransparent() const;

        const MaterialProperties& GetMaterialProperties() const;
        void                      SetMaterialProperties(const MaterialProperties& materialProperties);

        // Define some interesting materials.
        static const MaterialProperties Zero;
        static const MaterialProperties Red;
        static const MaterialProperties Green;
        static const MaterialProperties Blue;
        static const MaterialProperties Cyan;
        static const MaterialProperties Magenta;
        static const MaterialProperties Yellow;
        static const MaterialProperties White;
        static const MaterialProperties WhiteDiffuse;
        static const MaterialProperties Black;
        static const MaterialProperties Emerald;
        static const MaterialProperties Jade;
        static const MaterialProperties Obsidian;
        static const MaterialProperties Pearl;
        static const MaterialProperties Ruby;
        static const MaterialProperties Turquoise;
        static const MaterialProperties Brass;
        static const MaterialProperties Bronze;
        static const MaterialProperties Chrome;
        static const MaterialProperties Copper;
        static const MaterialProperties Gold;
        static const MaterialProperties Silver;
        static const MaterialProperties BlackPlastic;
        static const MaterialProperties CyanPlastic;
        static const MaterialProperties GreenPlastic;
        static const MaterialProperties RedPlastic;
        static const MaterialProperties WhitePlastic;
        static const MaterialProperties YellowPlastic;
        static const MaterialProperties BlackRubber;
        static const MaterialProperties CyanRubber;
        static const MaterialProperties GreenRubber;
        static const MaterialProperties RedRubber;
        static const MaterialProperties WhiteRubber;
        static const MaterialProperties YellowRubber;

    protected:
    private:
        using TextureMap = std::map<TextureType, std::shared_ptr<Texture>>;
        // A unique pointer with a custom allocator/deallocator to ensure alignment.
        using MaterialPropertiesPtr = std::unique_ptr<MaterialProperties, void (*)(MaterialProperties*)>;

        MaterialPropertiesPtr m_materialProperties;
        TextureMap            m_textures;
    };
}  // namespace EV