#include "DX12/dx12_includes.h"

#include <DX12/scene.h>

#include <DX12/command_list.h>
// #include <material.h>
#include <resources/Mesh.h>
#include <DX12/scene_node.h>
#include <resources/Texture.h>
#include <resources/vertex_types.h>
#include <DX12/visitor.h>

#include "resources/material.h"

#include <cmath> // std::isfinite (M3 6e)


using namespace EV;

namespace
{
    // Identifies each load of a model file (see Mesh::Source).
    std::atomic<uint64_t> g_nextLoadID = 1;
}

// A progress handler for Assimp
class ProgressHandler : public Assimp::ProgressHandler
{
public:
    ProgressHandler(const Scene& scene, const std::function<bool(float)> progressCallback)
        : m_scene(scene)
        , m_progressCallback(progressCallback)
    {
    }

    virtual bool Update(float percentage) override
    {
        // Invoke the progress callback
        if (m_progressCallback)
        {
            return m_progressCallback(percentage);
        }

        return true;
    }

private:
    const Scene& m_scene;
    std::function<bool(float)> m_progressCallback;
};

// Helper function to create an DirectX::BoundingBox from an aiAABB.
inline DirectX::BoundingBox CreateBoundingBox(const aiAABB& aabb)
{
    XMVECTOR min = XMVectorSet(aabb.mMin.x, aabb.mMin.y, aabb.mMin.z, 1.0f);
    XMVECTOR max = XMVectorSet(aabb.mMax.x, aabb.mMax.y, aabb.mMax.z, 1.0f);

    DirectX::BoundingBox bb;
    BoundingBox::CreateFromPoints(bb, min, max);

    return bb;
}

bool Scene::LoadSceneFromFile(CommandList& commandList, const std::wstring& fileName,
    const std::function<bool(float)>& loadingProgress)
{

    fs::path filePath = fileName;
    fs::path exportPath = fs::path(filePath).replace_extension("assbin");

    fs::path parentPath;
    if (filePath.has_parent_path())
    {
        parentPath = filePath.parent_path();
    }
    else
    {
        parentPath = fs::current_path();
    }

    Assimp::Importer importer;
    const ::aiScene* scene;

    importer.SetProgressHandler(new ProgressHandler(*this, loadingProgress));

    // Check if a preprocessed file exists.
    if (fs::exists(exportPath) && fs::is_regular_file(exportPath))
    {
        scene = importer.ReadFile(exportPath.string(), aiProcess_GenBoundingBoxes);
    }
    else
    {
        // File has not been preprocessed yet. Import and processes the file.
        importer.SetPropertyFloat(AI_CONFIG_PP_GSN_MAX_SMOOTHING_ANGLE, 80.0f);
        importer.SetPropertyInteger(AI_CONFIG_PP_SBP_REMOVE, aiPrimitiveType_POINT | aiPrimitiveType_LINE);

        unsigned int preprocessFlags = aiProcessPreset_TargetRealtime_MaxQuality | aiProcess_OptimizeGraph |
            aiProcess_ConvertToLeftHanded | aiProcess_GenBoundingBoxes;
        scene = importer.ReadFile(filePath.string(), preprocessFlags);

        if (scene)
        {
            // Export the preprocessed scene file for faster loading next time.
            Assimp::Exporter exporter;
            exporter.Export(scene, "assbin", exportPath.string(), 0);
        }
    }

    if (!scene)
    {
        return false;
    }

    m_sceneFile = fileName;
    m_loadID = g_nextLoadID++;
    ImportScene(commandList, *scene, parentPath);

    return true;
}

bool Scene::LoadSceneFromString(CommandList& commandList, const std::string& sceneStr, const std::string& format)
{
    Assimp::Importer importer;
    const ::aiScene* scene = nullptr;

    importer.SetPropertyFloat(AI_CONFIG_PP_GSN_MAX_SMOOTHING_ANGLE, 80.0f);
    importer.SetPropertyInteger(AI_CONFIG_PP_SBP_REMOVE, aiPrimitiveType_POINT | aiPrimitiveType_LINE);

    unsigned int preprocessFlags =
        aiProcessPreset_TargetRealtime_MaxQuality | aiProcess_ConvertToLeftHanded | aiProcess_GenBoundingBoxes;

    scene = importer.ReadFileFromMemory(sceneStr.data(), sceneStr.size(), preprocessFlags, format.c_str());

    if (!scene)
    {
        return false;
    }

    ImportScene(commandList, *scene, fs::current_path());

    return true;
}

void Scene::ImportScene(CommandList& commandList, const aiScene& scene, std::filesystem::path parentPath)
{

    if (m_rootNode)
    {
        m_rootNode.reset();
    }

    m_materialMap.clear();
    m_materials.clear();
    m_meshes.clear();

    // Import scene materials.
    for (unsigned int i = 0; i < scene.mNumMaterials; ++i)
    {
        ImportMaterial(commandList, *(scene.mMaterials[i]), parentPath);
    }
    // Import meshes
    for (unsigned int i = 0; i < scene.mNumMeshes; ++i)
    {
        ImportMesh(commandList, *(scene.mMeshes[i]));
    }

    // Import the root node.
    m_rootNode = ImportSceneNode(commandList, nullptr, scene.mRootNode);
}

void Scene::ImportMaterial(CommandList& commandList, const aiMaterial& material, std::filesystem::path parentPath)
{
    aiString    materialName;
    aiString    aiTexturePath;
    aiTextureOp aiBlendOperation;
    float       blendFactor;
    aiColor4D   diffuseColor;
    aiColor4D   specularColor;
    aiColor4D   ambientColor;
    aiColor4D   emissiveColor;
    float       emissiveStrength = 1.0f;
    bool        doubleSided = false;
    float       opacity;
    float       indexOfRefraction;
    float       reflectivity;
    float       shininess;
    float       bumpIntensity;
    float       metallic = 0.0f;
    float       roughness = 1.0f;

    std::shared_ptr<EV::Material> pMaterial = std::make_shared<EV::Material>();

    if (material.Get(AI_MATKEY_COLOR_AMBIENT, ambientColor) == aiReturn_SUCCESS)
    {
        pMaterial->SetAmbientColor(XMFLOAT4(ambientColor.r, ambientColor.g, ambientColor.b, ambientColor.a));
    }
    if (material.Get(AI_MATKEY_COLOR_EMISSIVE, emissiveColor) == aiReturn_SUCCESS)
    {
        pMaterial->SetEmissiveColor(XMFLOAT4(emissiveColor.r, emissiveColor.g, emissiveColor.b, emissiveColor.a));
    }
    // S0 1a: glTF KHR_materials_emissive_strength + doubleSided. Missing keys (OBJ, no extension) keep the
    // MaterialProperties defaults: strength 1, one-sided. Get's bool& overload reads glTF's 1-byte bool safely.
    if (material.Get(AI_MATKEY_EMISSIVE_INTENSITY, emissiveStrength) == aiReturn_SUCCESS)
    {
        pMaterial->SetEmissiveStrength(emissiveStrength);
    }
    if (material.Get(AI_MATKEY_TWOSIDED, doubleSided) == aiReturn_SUCCESS)
    {
        pMaterial->SetDoubleSided(doubleSided);
    }
    if (material.Get(AI_MATKEY_COLOR_DIFFUSE, diffuseColor) == aiReturn_SUCCESS)
    {
        pMaterial->SetDiffuseColor(XMFLOAT4(diffuseColor.r, diffuseColor.g, diffuseColor.b, diffuseColor.a));
    }
    if (material.Get(AI_MATKEY_COLOR_SPECULAR, specularColor) == aiReturn_SUCCESS)
    {
        pMaterial->SetSpecularColor(XMFLOAT4(specularColor.r, specularColor.g, specularColor.b, specularColor.a));
    }
    if (material.Get(AI_MATKEY_SHININESS, shininess) == aiReturn_SUCCESS)
    {
        pMaterial->SetSpecularPower(shininess);
    }
    if (material.Get(AI_MATKEY_OPACITY, opacity) == aiReturn_SUCCESS)
    {
        pMaterial->SetOpacity(opacity);
    }
    // glTF KHR_materials_ior (Get returns aiReturn_SUCCESS = 0 on success; missing = 1.5, applied by the path tracer).
    if (material.Get(AI_MATKEY_REFRACTI, indexOfRefraction) == aiReturn_SUCCESS)
    {
        pMaterial->SetIndexOfRefraction(indexOfRefraction);
    }
    // M3 6d: glTF KHR_materials_transmission (missing = 0, opaque).
    float transmission = 0.0f;
    if (material.Get(AI_MATKEY_TRANSMISSION_FACTOR, transmission) == aiReturn_SUCCESS)
    {
        pMaterial->SetTransmission(transmission);
    }
    // M3 6e: glTF KHR_materials_volume (assimp stores the color as rgba). A missing or infinite distance stays 0 =
    // no absorption; thicknessFactor is a raster hint and is not read (the path tracer measures the real path).
    aiColor3D attenuationColor(1.0f, 1.0f, 1.0f);
    if (material.Get(AI_MATKEY_VOLUME_ATTENUATION_COLOR, attenuationColor) == aiReturn_SUCCESS)
    {
        pMaterial->SetAttenuationColor(XMFLOAT3(attenuationColor.r, attenuationColor.g, attenuationColor.b));
    }
    float attenuationDistance = 0.0f;
    if (material.Get(AI_MATKEY_VOLUME_ATTENUATION_DISTANCE, attenuationDistance) == aiReturn_SUCCESS &&
        std::isfinite(attenuationDistance) && attenuationDistance > 0.0f)
    {
        pMaterial->SetAttenuationDistance(attenuationDistance);
    }
    if (material.Get(AI_MATKEY_REFLECTIVITY, reflectivity) == aiReturn_SUCCESS)
    {
        pMaterial->SetReflectance(XMFLOAT4(reflectivity, reflectivity, reflectivity, reflectivity));
    }
    if (material.Get(AI_MATKEY_BUMPSCALING, bumpIntensity) == aiReturn_SUCCESS)
    {
        pMaterial->SetBumpIntensity(bumpIntensity);
    }
    if (material.Get(AI_MATKEY_METALLIC_FACTOR, metallic) == aiReturn_SUCCESS)
    {
        pMaterial->SetMetallic(metallic);
    }

    // Formats without a roughness (e.g. OBJ) get glTF's default of fully rough instead of a mirror.
    pMaterial->SetRoughness(material.Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == aiReturn_SUCCESS ? roughness : 1.0f);


    // Load emissive textures.
    if (material.GetTextureCount(aiTextureType_EMISSIVE) > 0 &&
        material.GetTexture(aiTextureType_EMISSIVE, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, true);
        pMaterial->SetTexture(EV::Material::TextureType::Emissive, texture);
    }

    // Load diffuse textures.
    if (material.GetTextureCount(aiTextureType_DIFFUSE) > 0 &&
        material.GetTexture(aiTextureType_DIFFUSE, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, true);
        pMaterial->SetTexture(EV::Material::TextureType::Diffuse, texture);
    }

    // Load specular texture.
    if (material.GetTextureCount(aiTextureType_SPECULAR) > 0 &&
        material.GetTexture(aiTextureType_SPECULAR, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, true);
        pMaterial->SetTexture(EV::Material::TextureType::Specular, texture);
    }

    // Load specular power texture.
    if (material.GetTextureCount(aiTextureType_SHININESS) > 0 &&
        material.GetTexture(aiTextureType_SHININESS, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, false);
        pMaterial->SetTexture(EV::Material::TextureType::SpecularPower, texture);
    }

    // Load MetallicRoughness texture.
    if (material.GetTextureCount(aiTextureType_GLTF_METALLIC_ROUGHNESS) > 0 &&
        material.GetTexture(aiTextureType_GLTF_METALLIC_ROUGHNESS, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, false);
        pMaterial->SetTexture(EV::Material::TextureType::MetallicRoughness, texture);
    }

    // Load AO texture.
    if (material.GetTextureCount(aiTextureType_LIGHTMAP) > 0 &&
        material.GetTexture(aiTextureType_LIGHTMAP, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, false);
        pMaterial->SetTexture(EV::Material::TextureType::Ambient, texture);
    }


    if (material.GetTextureCount(aiTextureType_OPACITY) > 0 &&
        material.GetTexture(aiTextureType_OPACITY, 0, &aiTexturePath, nullptr, nullptr, &blendFactor,
            &aiBlendOperation) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, false);
        pMaterial->SetTexture(EV::Material::TextureType::Opacity, texture);
    }

    // Load normal map texture.
    if (material.GetTextureCount(aiTextureType_NORMALS) > 0 &&
        material.GetTexture(aiTextureType_NORMALS, 0, &aiTexturePath) == aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, false);
        pMaterial->SetTexture(EV::Material::TextureType::Normal, texture);
    }
    // Load bump map (only if there is no normal map).
    else if (material.GetTextureCount(aiTextureType_HEIGHT) > 0 &&
        material.GetTexture(aiTextureType_HEIGHT, 0, &aiTexturePath, nullptr, nullptr, &blendFactor) ==
        aiReturn_SUCCESS)
    {
        fs::path texturePath(aiTexturePath.C_Str());
        auto     texture = commandList.LoadTextureFromFile(parentPath / texturePath, false);

        // Some materials actually store normal maps in the bump map slot. Assimp can't tell the difference between
        // these two texture types, so we try to make an assumption about whether the texture is a normal map or a bump
        // map based on its pixel depth. Bump maps are usually 8 BPP (grayscale) and normal maps are usually 24 BPP or
        // higher.
        EV::Material::TextureType textureType =
            (texture->BitsPerPixel() >= 24) ? EV::Material::TextureType::Normal : EV::Material::TextureType::Bump;

        pMaterial->SetTexture(textureType, texture);
    }

    // m_materialMap.insert( MaterialMap::value_type( materialName.C_Str(), pMaterial ) );
    m_materials.push_back(pMaterial);
}

void Scene::ImportMesh(EV::CommandList& commandList, const aiMesh& aiMesh)
{
    auto mesh = std::make_shared<EV::Mesh>();

    std::vector<EV::VertexPositionNormalTangentBitangentTexture> vertexData(aiMesh.mNumVertices);

    assert(aiMesh.mMaterialIndex < m_materials.size());
    mesh->SetMaterial(m_materials[aiMesh.mMaterialIndex]);

    unsigned int i;
    if (aiMesh.HasPositions())
    {
        for (i = 0; i < aiMesh.mNumVertices; ++i)
        {
            vertexData[i].position = { aiMesh.mVertices[i].x, aiMesh.mVertices[i].y, aiMesh.mVertices[i].z };
        }
    }

    if (aiMesh.HasNormals())
    {
        for (i = 0; i < aiMesh.mNumVertices; ++i)
        {
            vertexData[i].normal = { aiMesh.mNormals[i].x, aiMesh.mNormals[i].y, aiMesh.mNormals[i].z };
        }
    }

    if (aiMesh.HasTangentsAndBitangents())
    {
        for (i = 0; i < aiMesh.mNumVertices; ++i)
        {
            vertexData[i].tangent = { aiMesh.mTangents[i].x, aiMesh.mTangents[i].y, aiMesh.mTangents[i].z };
            vertexData[i].bitangent = { aiMesh.mBitangents[i].x, aiMesh.mBitangents[i].y, aiMesh.mBitangents[i].z };
        }
    }

    if (aiMesh.HasTextureCoords(0))
    {
        for (i = 0; i < aiMesh.mNumVertices; ++i)
        {
            vertexData[i].texCoord = { aiMesh.mTextureCoords[0][i].x, aiMesh.mTextureCoords[0][i].y,
                                       aiMesh.mTextureCoords[0][i].z };
        }
    }

    auto vertexBuffer = commandList.CopyVertexBuffer(vertexData);
    mesh->SetVertexBuffer(0, vertexBuffer);

    // Extract the index buffer.
    if (aiMesh.HasFaces())
    {
        std::vector<unsigned int> indices;
        for (i = 0; i < aiMesh.mNumFaces; ++i)
        {
            const aiFace& face = aiMesh.mFaces[i];

            // Only extract triangular faces
            if (face.mNumIndices == 3)
            {
                indices.push_back(face.mIndices[0]);
                indices.push_back(face.mIndices[1]);
                indices.push_back(face.mIndices[2]);
            }
        }

        if (indices.size() > 0)
        {
            auto indexBuffer = commandList.CopyIndexBuffer(indices);
            mesh->SetIndexBuffer(indexBuffer);
        }
    }

    // Set the AABB from the AI Mesh's AABB.
    mesh->SetAABB(CreateBoundingBox(aiMesh.mAABB));

    // Remember where the mesh came from, so scene files can refer to it.
    if (!m_sceneFile.empty())
    {
        mesh->SetSource({ m_sceneFile, m_loadID, static_cast<uint32_t>(m_meshes.size()) });
    }

    m_meshes.push_back(mesh);
}

std::shared_ptr<SceneNode> Scene::ImportSceneNode(CommandList& commandList, std::shared_ptr<SceneNode> parent,
    const aiNode* aiNode)
{
    if (!aiNode)
    {
        return nullptr;
    }

    // Convert Assimp matrix to DirectX matrix with transpose
    XMMATRIX localTransform = XMMatrixSet(
        aiNode->mTransformation.a1, aiNode->mTransformation.b1, aiNode->mTransformation.c1, aiNode->mTransformation.d1,
        aiNode->mTransformation.a2, aiNode->mTransformation.b2, aiNode->mTransformation.c2, aiNode->mTransformation.d2,
        aiNode->mTransformation.a3, aiNode->mTransformation.b3, aiNode->mTransformation.c3, aiNode->mTransformation.d3,
        aiNode->mTransformation.a4, aiNode->mTransformation.b4, aiNode->mTransformation.c4, aiNode->mTransformation.d4
    );

    auto node = std::make_shared<SceneNode>(localTransform);

    // Set parent directly without recalculating transform
    if (parent)
    {
        node->m_parentNode = parent;
        parent->m_children.push_back(node);
        if (aiNode->mName.length > 0)
        {
            node->SetName(aiNode->mName.C_Str());
            parent->m_childrenByName.emplace(aiNode->mName.C_Str(), node);
        }
    }
    else if (aiNode->mName.length > 0)
    {
        node->SetName(aiNode->mName.C_Str());
    }

    // Add meshes
    for (unsigned int i = 0; i < aiNode->mNumMeshes; ++i)
    {
        assert(aiNode->mMeshes[i] < m_meshes.size());
        node->AddMesh(m_meshes[aiNode->mMeshes[i]]);
    }

    // Recursively import children
    for (unsigned int i = 0; i < aiNode->mNumChildren; ++i)
    {
        ImportSceneNode(commandList, node, aiNode->mChildren[i]);
    }

    return node;
}

void Scene::Accept(Visitor& visitor)
{
    visitor.Visit(*this);
    if (m_rootNode)
    {
        m_rootNode->Accept(visitor);
    }
}

DirectX::BoundingBox Scene::GetAABB() const
{
    DirectX::BoundingBox aabb{ { 0, 0, 0 }, { 0, 0, 0 } };

    if (m_rootNode)
    {
        aabb = m_rootNode->GetAABB();
    }

    return aabb;
}
