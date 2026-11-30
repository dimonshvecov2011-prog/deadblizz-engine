#include "asset_data.hpp"

#include <fastgltf/base64.hpp>
#include <fastgltf/core.hpp>
#include <fastgltf/parser.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/uri.hpp>
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <sstream>
#include <string_view>
#include <type_traits>
#include <vector>

namespace deadblizz::assets
{
namespace
{

using Matrix = fastgltf::math::nmat4x4;

std::string describe_fastgltf_error(fastgltf::Error error)
{
    return std::string(fastgltf::getErrorName(error)) + ": " +
           std::string(fastgltf::getErrorMessage(error));
}

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Vec3 add(Vec3 a, Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 subtract(Vec3 a, Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 multiply(Vec3 a, float s)
{
    return {a.x * s, a.y * s, a.z * s};
}
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalized(Vec3 value)
{
    const float lengthSquared = value.x * value.x + value.y * value.y + value.z * value.z;
    if (lengthSquared <= std::numeric_limits<float>::epsilon())
        return {};
    const float inverseLength = 1.0f / std::sqrt(lengthSquared);
    return multiply(value, inverseLength);
}

Vec3 transform_position(const Matrix& matrix, Vec3 p)
{
    return {static_cast<float>(matrix[0][0] * p.x + matrix[1][0] * p.y + matrix[2][0] * p.z +
                               matrix[3][0]),
            static_cast<float>(matrix[0][1] * p.x + matrix[1][1] * p.y + matrix[2][1] * p.z +
                               matrix[3][1]),
            static_cast<float>(matrix[0][2] * p.x + matrix[1][2] * p.y + matrix[2][2] * p.z +
                               matrix[3][2])};
}

struct NormalMatrix
{
    float cofactors[3][3]{};
    float determinant = 0.0f;
};

NormalMatrix make_normal_matrix(const Matrix& matrix)
{
    // A is the upper-left 3x3 in conventional row-major notation (glTF matrices are column-major).
    const float a00 = static_cast<float>(matrix[0][0]);
    const float a01 = static_cast<float>(matrix[1][0]);
    const float a02 = static_cast<float>(matrix[2][0]);
    const float a10 = static_cast<float>(matrix[0][1]);
    const float a11 = static_cast<float>(matrix[1][1]);
    const float a12 = static_cast<float>(matrix[2][1]);
    const float a20 = static_cast<float>(matrix[0][2]);
    const float a21 = static_cast<float>(matrix[1][2]);
    const float a22 = static_cast<float>(matrix[2][2]);

    NormalMatrix result;
    result.cofactors[0][0] = a11 * a22 - a12 * a21;
    result.cofactors[0][1] = a12 * a20 - a10 * a22;
    result.cofactors[0][2] = a10 * a21 - a11 * a20;
    result.cofactors[1][0] = a02 * a21 - a01 * a22;
    result.cofactors[1][1] = a00 * a22 - a02 * a20;
    result.cofactors[1][2] = a01 * a20 - a00 * a21;
    result.cofactors[2][0] = a01 * a12 - a02 * a11;
    result.cofactors[2][1] = a02 * a10 - a00 * a12;
    result.cofactors[2][2] = a00 * a11 - a01 * a10;
    result.determinant =
        a00 * result.cofactors[0][0] + a01 * result.cofactors[0][1] + a02 * result.cofactors[0][2];
    return result;
}

Vec3 transform_normal(const NormalMatrix& matrix, Vec3 n)
{
    const float invDeterminant = 1.0f / matrix.determinant;
    return normalized({(matrix.cofactors[0][0] * n.x + matrix.cofactors[0][1] * n.y +
                        matrix.cofactors[0][2] * n.z) *
                           invDeterminant,
                       (matrix.cofactors[1][0] * n.x + matrix.cofactors[1][1] * n.y +
                        matrix.cofactors[1][2] * n.z) *
                           invDeterminant,
                       (matrix.cofactors[2][0] * n.x + matrix.cofactors[2][1] * n.y +
                        matrix.cofactors[2][2] * n.z) *
                           invDeterminant});
}

std::string read_binary_file(const std::filesystem::path& filePath,
                             std::vector<std::byte>& bytes,
                             std::size_t offset = 0)
{
    std::ifstream file(filePath, std::ios::binary | std::ios::ate);
    if (!file)
        return "could not open image file '" + filePath.string() + "'";
    const std::streamoff fileSize = file.tellg();
    if (fileSize < 0 || static_cast<std::uint64_t>(fileSize) < offset)
        return "image file offset is outside '" + filePath.string() + "'";
    const auto remaining = static_cast<std::uint64_t>(fileSize) - offset;
    if (remaining > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()) ||
        remaining > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()))
        return "image file is too large to decode: '" + filePath.string() + "'";
    bytes.resize(static_cast<std::size_t>(remaining));
    file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!bytes.empty() && !file.read(reinterpret_cast<char*>(bytes.data()),
                                     static_cast<std::streamsize>(bytes.size())))
        return "failed reading image file '" + filePath.string() + "'";
    return {};
}

std::string load_image_uri(const fastgltf::sources::URI& uri,
                           const std::filesystem::path& baseDirectory,
                           std::vector<std::byte>& bytes)
{
    const auto& sourceUri = *uri.uri;
    if (sourceUri.isDataUri())
    {
        const std::string_view encoded = sourceUri.string();
        const auto comma = encoded.find(',');
        if (comma == std::string_view::npos)
            return "malformed image data URI (missing comma)";
        const auto metadata = encoded.substr(0, comma);
        const auto payload = encoded.substr(comma + 1);
        if (metadata.find(";base64") != std::string_view::npos)
        {
            auto decoded = fastgltf::base64::decode(payload);
            if (!decoded)
                return "invalid base64 image data URI";
            bytes.resize(decoded->size());
            std::transform(decoded->begin(),
                           decoded->end(),
                           bytes.begin(),
                           [](std::uint8_t value) { return static_cast<std::byte>(value); });
            return {};
        }
        const auto decoded = fastgltf::decodePercents(payload);
        bytes.resize(decoded.size());
        std::transform(decoded.begin(),
                       decoded.end(),
                       bytes.begin(),
                       [](unsigned char value) { return static_cast<std::byte>(value); });
        return {};
    }

    if (!sourceUri.isLocalPath())
        return "remote image URI is not supported: '" + std::string(sourceUri.string()) + "'";
    std::filesystem::path imagePath = sourceUri.fspath();
    if (imagePath.is_relative())
        imagePath = baseDirectory / imagePath;
    return read_binary_file(imagePath, bytes, uri.fileByteOffset);
}

std::string decode_image_bytes(const std::byte* bytes, std::size_t byteCount, ImageData& out)
{
    if (byteCount == 0)
        return "image data is empty";
    if (byteCount > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return "image data exceeds stb_image's supported input size";
    int width = 0;
    int height = 0;
    int sourceChannels = 0;
    auto* decoded = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes),
                                          static_cast<int>(byteCount),
                                          &width,
                                          &height,
                                          &sourceChannels,
                                          STBI_rgb_alpha);
    if (!decoded)
    {
        const char* reason = stbi_failure_reason();
        return std::string("stb_image could not decode image") +
               (reason ? ": " + std::string(reason) : "");
    }
    const auto freeDecoded = [&] { stbi_image_free(decoded); };
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) >
            std::numeric_limits<std::size_t>::max() / 4)
    {
        freeDecoded();
        return "decoded image dimensions are invalid or too large";
    }
    out.width = static_cast<std::uint32_t>(width);
    out.height = static_cast<std::uint32_t>(height);
    const auto pixelBytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
    out.pixels.assign(decoded, decoded + pixelBytes);
    freeDecoded();
    return {};
}

std::string extract_image_data(const fastgltf::Asset& asset,
                               const fastgltf::Image& image,
                               const std::filesystem::path& baseDirectory,
                               ImageData& output)
{
    return std::visit(
        [&](const auto& source) -> std::string
        {
            using T = std::decay_t<decltype(source)>;
            if constexpr (std::is_same_v<T, fastgltf::sources::Array>)
            {
                return decode_image_bytes(source.bytes.data(), source.bytes.size(), output);
            }
            else if constexpr (std::is_same_v<T, fastgltf::sources::Vector>)
            {
                return decode_image_bytes(source.bytes.data(), source.bytes.size(), output);
            }
            else if constexpr (std::is_same_v<T, fastgltf::sources::ByteView>)
            {
                return decode_image_bytes(source.bytes.data(), source.bytes.size(), output);
            }
            else if constexpr (std::is_same_v<T, fastgltf::sources::BufferView>)
            {
                if (source.bufferViewIndex >= asset.bufferViews.size())
                    return "image references an out-of-range buffer view";
                try
                {
                    const auto imageBytes =
                        fastgltf::DefaultBufferDataAdapter{}(asset, source.bufferViewIndex);
                    return decode_image_bytes(imageBytes.data(), imageBytes.size(), output);
                }
                catch (const std::exception& error)
                {
                    return std::string("could not access image buffer view: ") + error.what();
                }
            }
            else if constexpr (std::is_same_v<T, fastgltf::sources::URI>)
            {
                std::vector<std::byte> bytes;
                if (auto error = load_image_uri(source, baseDirectory, bytes); !error.empty())
                    return error;
                return decode_image_bytes(bytes.data(), bytes.size(), output);
            }
            else
            {
                return "image has no CPU-readable byte source";
            }
        },
        image.data);
}

std::string get_attribute_index(const fastgltf::Asset& asset,
                                const fastgltf::Primitive& primitive,
                                std::string_view name,
                                std::size_t& accessorIndex,
                                bool required)
{
    const auto found = primitive.findAttribute(name);
    if (found == primitive.attributes.end())
    {
        return required
                   ? "triangle primitive is missing required '" + std::string(name) + "' attribute"
                   : std::string{};
    }
    accessorIndex = found->accessorIndex;
    if (accessorIndex >= asset.accessors.size())
        return "attribute '" + std::string(name) + "' references an out-of-range accessor";
    return {};
}

std::string make_mesh(const fastgltf::Asset& asset,
                      const fastgltf::Primitive& primitive,
                      const Matrix& worldTransform,
                      MeshData& output)
{
    if (primitive.type != fastgltf::PrimitiveType::Triangles)
        return "only TRIANGLES mesh primitives are supported";

    std::size_t positionAccessorIndex = 0;
    if (auto error = get_attribute_index(asset, primitive, "POSITION", positionAccessorIndex, true);
        !error.empty())
        return error;
    const auto& positions = asset.accessors[positionAccessorIndex];
    if (positions.type != fastgltf::AccessorType::Vec3 || positions.count == 0)
        return "POSITION accessor must be a non-empty VEC3";
    if (auto error = fastgltf::validateAccessorBounds(asset, positions);
        error != fastgltf::Error::None)
        return "invalid POSITION accessor: " + describe_fastgltf_error(error);

    std::size_t normalAccessorIndex = 0;
    if (auto error = get_attribute_index(asset, primitive, "NORMAL", normalAccessorIndex, false);
        !error.empty())
        return error;
    const bool hasNormals = primitive.findAttribute("NORMAL") != primitive.attributes.end();
    if (hasNormals)
    {
        const auto& accessor = asset.accessors[normalAccessorIndex];
        if (accessor.type != fastgltf::AccessorType::Vec3 || accessor.count != positions.count)
            return "NORMAL accessor must be a VEC3 with the same element count as POSITION";
        if (auto error = fastgltf::validateAccessorBounds(asset, accessor);
            error != fastgltf::Error::None)
            return "invalid NORMAL accessor: " + describe_fastgltf_error(error);
    }

    std::size_t uvAccessorIndex = 0;
    if (auto error = get_attribute_index(asset, primitive, "TEXCOORD_0", uvAccessorIndex, false);
        !error.empty())
        return error;
    const bool hasUVs = primitive.findAttribute("TEXCOORD_0") != primitive.attributes.end();
    if (hasUVs)
    {
        const auto& accessor = asset.accessors[uvAccessorIndex];
        if (accessor.type != fastgltf::AccessorType::Vec2 || accessor.count != positions.count)
            return "TEXCOORD_0 accessor must be a VEC2 with the same element count as POSITION";
        if (auto error = fastgltf::validateAccessorBounds(asset, accessor);
            error != fastgltf::Error::None)
            return "invalid TEXCOORD_0 accessor: " + describe_fastgltf_error(error);
    }

    const auto normalMatrix = make_normal_matrix(worldTransform);
    if (hasNormals && std::abs(normalMatrix.determinant) <= std::numeric_limits<float>::epsilon())
        return "cannot transform normals through a singular node transform";

    output.vertices.resize(positions.count);
    for (std::size_t index = 0; index < positions.count; ++index)
    {
        const auto p = fastgltf::getAccessorElement<fastgltf::math::fvec3>(asset, positions, index);
        const auto transformed = transform_position(worldTransform, {p[0], p[1], p[2]});
        output.vertices[index].position = {transformed.x, transformed.y, transformed.z};
    }
    if (hasNormals)
    {
        const auto& accessor = asset.accessors[normalAccessorIndex];
        for (std::size_t index = 0; index < accessor.count; ++index)
        {
            const auto n =
                fastgltf::getAccessorElement<fastgltf::math::fvec3>(asset, accessor, index);
            const auto transformed = transform_normal(normalMatrix, {n[0], n[1], n[2]});
            output.vertices[index].normal = {transformed.x, transformed.y, transformed.z};
        }
    }
    if (hasUVs)
    {
        const auto& accessor = asset.accessors[uvAccessorIndex];
        for (std::size_t index = 0; index < accessor.count; ++index)
        {
            const auto uv =
                fastgltf::getAccessorElement<fastgltf::math::fvec2>(asset, accessor, index);
            output.vertices[index].uv = {uv[0], uv[1]};
        }
    }

    if (primitive.indicesAccessor)
    {
        if (*primitive.indicesAccessor >= asset.accessors.size())
            return "primitive references an out-of-range index accessor";
        const auto& accessor = asset.accessors[*primitive.indicesAccessor];
        if (accessor.type != fastgltf::AccessorType::Scalar ||
            (accessor.componentType != fastgltf::ComponentType::UnsignedByte &&
             accessor.componentType != fastgltf::ComponentType::UnsignedShort &&
             accessor.componentType != fastgltf::ComponentType::UnsignedInt))
            return "triangle indices must use an unsigned 8-, 16-, or 32-bit SCALAR accessor";
        if (auto error = fastgltf::validateAccessorBounds(asset, accessor);
            error != fastgltf::Error::None)
            return "invalid index accessor: " + describe_fastgltf_error(error);
        output.indices.reserve(accessor.count);
        const auto indexValues = fastgltf::iterateAccessor<std::uint32_t>(asset, accessor);
        for (const auto index : indexValues)
            output.indices.push_back(index);
    }
    else
    {
        output.indices.resize(positions.count);
        for (std::size_t index = 0; index < positions.count; ++index)
        {
            if (index > std::numeric_limits<std::uint32_t>::max())
                return "primitive has more than 2^32 vertices";
            output.indices[index] = static_cast<std::uint32_t>(index);
        }
    }

    if (output.indices.empty() || output.indices.size() % 3 != 0)
        return "triangle primitive index count must be a non-zero multiple of three";
    for (std::uint32_t index : output.indices)
        if (index >= output.vertices.size())
            return "primitive index is outside the vertex array";

    if (!hasNormals)
    {
        std::vector<Vec3> accumulated(output.vertices.size());
        for (std::size_t i = 0; i < output.indices.size(); i += 3)
        {
            const auto ia = output.indices[i];
            const auto ib = output.indices[i + 1];
            const auto ic = output.indices[i + 2];
            const auto& a = output.vertices[ia].position;
            const auto& b = output.vertices[ib].position;
            const auto& c = output.vertices[ic].position;
            const Vec3 faceNormal = cross(subtract({b[0], b[1], b[2]}, {a[0], a[1], a[2]}),
                                          subtract({c[0], c[1], c[2]}, {a[0], a[1], a[2]}));
            accumulated[ia] = add(accumulated[ia], faceNormal);
            accumulated[ib] = add(accumulated[ib], faceNormal);
            accumulated[ic] = add(accumulated[ic], faceNormal);
        }
        for (std::size_t index = 0; index < output.vertices.size(); ++index)
        {
            const auto n = normalized(accumulated[index]);
            output.vertices[index].normal = {n.x, n.y, n.z};
        }
    }

    if (primitive.materialIndex)
    {
        if (*primitive.materialIndex > std::numeric_limits<std::uint32_t>::max())
            return "material index exceeds the CPU asset representation";
        output.materialIndex = static_cast<std::uint32_t>(*primitive.materialIndex);
    }
    return {};
}

} // namespace

Result<SceneData> load_gltf_scene(const std::filesystem::path& inputPath)
{
    try
    {
        std::error_code pathError;
        auto filePath = std::filesystem::absolute(inputPath, pathError);
        if (pathError)
            return Result<SceneData>::failure("could not resolve glTF path '" + inputPath.string() +
                                              "': " + pathError.message());
        auto input = fastgltf::GltfDataBuffer::FromPath(filePath);
        if (!input)
            return Result<SceneData>::failure("could not read glTF file '" + filePath.string() +
                                              "': " + describe_fastgltf_error(input.error()));

        fastgltf::Parser parser(fastgltf::Extensions::KHR_texture_transform);
        const auto options =
            fastgltf::Options::LoadExternalBuffers | fastgltf::Options::LoadExternalImages;
        auto parsed = parser.loadGltf(input.get(), filePath.parent_path(), options);
        if (!parsed)
            return Result<SceneData>::failure("could not parse glTF file '" + filePath.string() +
                                              "': " + describe_fastgltf_error(parsed.error()));
        auto asset = std::move(parsed.get());
        const auto baseDirectory = filePath.parent_path();

        if (!asset.animations.empty())
            return Result<SceneData>::failure(
                "glTF animations are not supported; only static scenes can be loaded");
        if (!asset.skins.empty())
            return Result<SceneData>::failure("glTF skinning is not supported");
        for (std::size_t meshIndex = 0; meshIndex < asset.meshes.size(); ++meshIndex)
        {
            const auto& mesh = asset.meshes[meshIndex];
            if (!mesh.weights.empty())
                return Result<SceneData>::failure("mesh " + std::to_string(meshIndex) +
                                                  " uses unsupported morph weights");
            for (std::size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size();
                 ++primitiveIndex)
            {
                if (!mesh.primitives[primitiveIndex].targets.empty())
                    return Result<SceneData>::failure(
                        "mesh " + std::to_string(meshIndex) + " primitive " +
                        std::to_string(primitiveIndex) + " uses unsupported morph targets");
                for (const auto& attribute : mesh.primitives[primitiveIndex].attributes)
                {
                    if (attribute.name.starts_with("JOINTS_") ||
                        attribute.name.starts_with("WEIGHTS_"))
                        return Result<SceneData>::failure(
                            "glTF skinning attributes are not supported");
                }
            }
        }
        for (std::size_t nodeIndex = 0; nodeIndex < asset.nodes.size(); ++nodeIndex)
        {
            const auto& node = asset.nodes[nodeIndex];
            if (node.skinIndex)
                return Result<SceneData>::failure("node " + std::to_string(nodeIndex) +
                                                  " uses unsupported skinning");
            if (!node.weights.empty())
                return Result<SceneData>::failure("node " + std::to_string(nodeIndex) +
                                                  " uses unsupported morph weights");
        }
        for (std::size_t materialIndex = 0; materialIndex < asset.materials.size(); ++materialIndex)
        {
            const auto& textureInfo = asset.materials[materialIndex].pbrData.baseColorTexture;
            if (!textureInfo)
                continue;
            std::size_t texCoordIndex = textureInfo->texCoordIndex;
            if (textureInfo->transform)
            {
                if (textureInfo->transform->texCoordIndex)
                    texCoordIndex = *textureInfo->transform->texCoordIndex;
                return Result<SceneData>::failure("material " + std::to_string(materialIndex) +
                                                  " uses unsupported KHR_texture_transform");
            }
            if (texCoordIndex != 0)
                return Result<SceneData>::failure("material " + std::to_string(materialIndex) +
                                                  " selects an unsupported base-color texture "
                                                  "coordinate set (only TEXCOORD_0 is supported)");
        }

        SceneData scene;
        scene.images.reserve(asset.images.size());
        for (std::size_t imageIndex = 0; imageIndex < asset.images.size(); ++imageIndex)
        {
            ImageData image;
            if (auto error =
                    extract_image_data(asset, asset.images[imageIndex], baseDirectory, image);
                !error.empty())
                return Result<SceneData>::failure("image " + std::to_string(imageIndex) + ": " +
                                                  error);
            scene.images.push_back(std::move(image));
        }

        scene.materials.reserve(asset.materials.size());
        for (std::size_t materialIndex = 0; materialIndex < asset.materials.size(); ++materialIndex)
        {
            const auto& source = asset.materials[materialIndex];
            MaterialData material;
            material.alphaMask = source.alphaMode == fastgltf::AlphaMode::Mask;
            material.alphaCutoff = static_cast<float>(source.alphaCutoff);
            for (std::size_t channel = 0; channel < 4; ++channel)
                material.baseColorFactor[channel] =
                    static_cast<float>(source.pbrData.baseColorFactor[channel]);
            if (source.pbrData.baseColorTexture)
            {
                const auto textureIndex = source.pbrData.baseColorTexture->textureIndex;
                if (textureIndex >= asset.textures.size())
                    return Result<SceneData>::failure(
                        "material " + std::to_string(materialIndex) +
                        " references an out-of-range base-color texture");
                const auto& texture = asset.textures[textureIndex];
                if (!texture.imageIndex)
                    return Result<SceneData>::failure("base-color texture " +
                                                      std::to_string(textureIndex) +
                                                      " has no core glTF image source");
                if (*texture.imageIndex >= scene.images.size())
                    return Result<SceneData>::failure("base-color texture " +
                                                      std::to_string(textureIndex) +
                                                      " references an out-of-range image");
                if (*texture.imageIndex > std::numeric_limits<std::uint32_t>::max())
                    return Result<SceneData>::failure(
                        "base-color image index exceeds the CPU asset representation");
                material.baseColorImage = static_cast<std::uint32_t>(*texture.imageIndex);
            }
            scene.materials.push_back(material);
        }

        const auto appendNodeMesh = [&](const fastgltf::Node& node,
                                        const Matrix& world) -> std::string
        {
            if (!node.meshIndex)
                return {};
            if (*node.meshIndex >= asset.meshes.size())
                return "node references an out-of-range mesh";
            const auto& mesh = asset.meshes[*node.meshIndex];
            for (std::size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size();
                 ++primitiveIndex)
            {
                MeshData primitiveData;
                if (auto error =
                        make_mesh(asset, mesh.primitives[primitiveIndex], world, primitiveData);
                    !error.empty())
                    return "mesh " + std::to_string(*node.meshIndex) + " primitive " +
                           std::to_string(primitiveIndex) + ": " + error;
                if (primitiveData.materialIndex &&
                    *primitiveData.materialIndex >= scene.materials.size())
                    return "mesh primitive references an out-of-range material";
                if (primitiveData.materialIndex &&
                    scene.materials[*primitiveData.materialIndex].baseColorImage &&
                    mesh.primitives[primitiveIndex].findAttribute("TEXCOORD_0") ==
                        mesh.primitives[primitiveIndex].attributes.end())
                    return "textured mesh primitive is missing required 'TEXCOORD_0' attribute";
                scene.meshes.push_back(std::move(primitiveData));
            }
            return {};
        };

        std::string sceneError;
        if (!asset.scenes.empty())
        {
            const std::size_t activeScene = asset.defaultScene.value_or(0);
            if (activeScene >= asset.scenes.size())
                return Result<SceneData>::failure("glTF default scene index is out of range");
            fastgltf::iterateSceneNodes(asset,
                                        activeScene,
                                        Matrix(1.0f),
                                        [&](fastgltf::Node& node, const Matrix& world)
                                        {
                                            if (sceneError.empty())
                                                sceneError = appendNodeMesh(node, world);
                                        });
        }
        else if (!asset.nodes.empty())
        {
            // Valid assets can omit scenes; use their node roots, retaining hierarchy transforms.
            std::vector<bool> isChild(asset.nodes.size(), false);
            for (const auto& node : asset.nodes)
            {
                for (std::size_t child : node.children)
                {
                    if (child >= isChild.size())
                        return Result<SceneData>::failure("node child index is out of range");
                    isChild[child] = true;
                }
            }
            std::vector<bool> visiting(asset.nodes.size(), false);
            const auto visit = [&](std::size_t nodeIndex, const Matrix& parent, auto&& self) -> void
            {
                if (!sceneError.empty())
                    return;
                if (nodeIndex >= asset.nodes.size())
                {
                    sceneError = "node index is out of range";
                    return;
                }
                if (visiting[nodeIndex])
                {
                    sceneError = "cycle detected in node hierarchy";
                    return;
                }
                visiting[nodeIndex] = true;
                const auto& node = asset.nodes[nodeIndex];
                const Matrix world = fastgltf::getTransformMatrix(node, parent);
                sceneError = appendNodeMesh(node, world);
                for (std::size_t child : node.children)
                    self(child, world, self);
                visiting[nodeIndex] = false;
            };
            for (std::size_t index = 0; index < asset.nodes.size() && sceneError.empty(); ++index)
                if (!isChild[index])
                    visit(index, Matrix(1.0f), visit);
        }
        else
        {
            // A mesh-only glTF has no scene graph to traverse; expose its primitives at identity.
            for (std::size_t meshIndex = 0; meshIndex < asset.meshes.size() && sceneError.empty();
                 ++meshIndex)
            {
                const auto& mesh = asset.meshes[meshIndex];
                for (std::size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size();
                     ++primitiveIndex)
                {
                    MeshData primitiveData;
                    if (auto error = make_mesh(
                            asset, mesh.primitives[primitiveIndex], Matrix(1.0f), primitiveData);
                        !error.empty())
                    {
                        sceneError = "mesh " + std::to_string(meshIndex) + " primitive " +
                                     std::to_string(primitiveIndex) + ": " + error;
                        break;
                    }
                    if (primitiveData.materialIndex &&
                        *primitiveData.materialIndex >= scene.materials.size())
                    {
                        sceneError = "mesh primitive references an out-of-range material";
                        break;
                    }
                    if (primitiveData.materialIndex &&
                        scene.materials[*primitiveData.materialIndex].baseColorImage &&
                        mesh.primitives[primitiveIndex].findAttribute("TEXCOORD_0") ==
                            mesh.primitives[primitiveIndex].attributes.end())
                    {
                        sceneError =
                            "textured mesh primitive is missing required 'TEXCOORD_0' attribute";
                        break;
                    }
                    scene.meshes.push_back(std::move(primitiveData));
                }
            }
        }
        if (!sceneError.empty())
            return Result<SceneData>::failure("could not build active glTF scene: " + sceneError);
        return Result<SceneData>::success(std::move(scene));
    }
    catch (const std::exception& error)
    {
        return Result<SceneData>::failure(std::string("unexpected error loading glTF scene: ") +
                                          error.what());
    }
    catch (...)
    {
        return Result<SceneData>::failure("unexpected non-standard error loading glTF scene");
    }
}

} // namespace deadblizz::assets
