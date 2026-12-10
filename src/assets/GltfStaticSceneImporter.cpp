#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define STB_IMAGE_IMPLEMENTATION
#include <tiny_gltf.h>

#include "wednesday/assets/GltfStaticSceneImporter.hpp"

#include "wednesday/math/Basis.hpp"
#include "wednesday/math/Quaternion.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace Wesd::assets
{
    namespace
    {
        constexpr std::uintmax_t max_source_file_bytes = 256ULL * 1024ULL * 1024ULL;
        constexpr std::uintmax_t max_total_source_bytes = 512ULL * 1024ULL * 1024ULL;
        constexpr std::uint64_t max_decoded_image_bytes = 256ULL * 1024ULL * 1024ULL;
        constexpr std::uint64_t max_total_decoded_image_bytes =
            512ULL * 1024ULL * 1024ULL;
        constexpr int max_image_dimension = 16384;

        struct ImportContext
        {
            const ImportCancellationToken* cancellation = nullptr;
            std::filesystem::path source_path;
            std::uintmax_t bytes_read = 0;
            std::optional<AssetError> callback_error;
        };

        std::string to_utf8(const std::filesystem::path& p_path)
        {
            const std::u8string value = p_path.u8string();
            return std::string(
                reinterpret_cast<const char*>(value.data()), value.size());
        }

        std::filesystem::path from_utf8(std::string_view p_value)
        {
            std::u8string value;
            value.reserve(p_value.size());
            for (unsigned char character : p_value)
                value.push_back(static_cast<char8_t>(character));
            return std::filesystem::path(std::move(value));
        }

        AssetImportException import_error(
            AssetErrorCode p_code,
            const AssetKey& p_key,
            std::string p_stage,
            std::string p_message)
        {
            return AssetImportException({
                p_code, p_key.source_path, std::move(p_stage), std::move(p_message)
            });
        }

        bool file_exists(const std::string& p_filename, void*)
        {
            std::error_code error;
            return std::filesystem::is_regular_file(
                from_utf8(p_filename), error);
        }

        std::string expand_file_path(const std::string& p_filename, void*)
        {
            return tinygltf::ExpandFilePath(p_filename, nullptr);
        }

        bool get_file_size(
            std::size_t* p_size,
            std::string* p_error,
            const std::string& p_filename,
            void* p_user_data)
        {
            auto& context = *static_cast<ImportContext*>(p_user_data);
            if (context.cancellation->is_cancelled())
            {
                if (p_error)
                    *p_error = "asset import cancelled";
                return false;
            }

            std::error_code error;
            const std::uintmax_t size =
                std::filesystem::file_size(from_utf8(p_filename), error);
            if (error)
            {
                if (p_error)
                    *p_error = error.message();
                context.callback_error = AssetError{
                    AssetErrorCode::ReadFailed,
                    from_utf8(p_filename),
                    "read-external-file",
                    error.message()
                };
                return false;
            }
            if (size > max_source_file_bytes ||
                size > std::numeric_limits<std::size_t>::max())
            {
                if (p_error)
                    *p_error = "external file exceeds the 256 MiB import limit";
                context.callback_error = AssetError{
                    AssetErrorCode::ResourceLimit,
                    from_utf8(p_filename),
                    "read-external-file",
                    "external file exceeds the 256 MiB import limit"
                };
                return false;
            }
            *p_size = static_cast<std::size_t>(size);
            return true;
        }

        bool read_whole_file(
            std::vector<unsigned char>* p_output,
            std::string* p_error,
            const std::string& p_filename,
            void* p_user_data)
        {
            auto& context = *static_cast<ImportContext*>(p_user_data);
            if (context.cancellation->is_cancelled())
            {
                if (p_error)
                    *p_error = "asset import cancelled";
                return false;
            }

            const std::filesystem::path path = from_utf8(p_filename);
            std::error_code error;
            const std::uintmax_t size = std::filesystem::file_size(path, error);
            if (error)
            {
                if (p_error)
                    *p_error = error.message();
                context.callback_error = AssetError{
                    AssetErrorCode::ReadFailed, path, "read-file", error.message()
                };
                return false;
            }
            if (size > max_source_file_bytes ||
                size > max_total_source_bytes - context.bytes_read ||
                size > std::numeric_limits<std::size_t>::max())
            {
                if (p_error)
                    *p_error = "source data exceeds the asset import size limit";
                context.callback_error = AssetError{
                    AssetErrorCode::ResourceLimit,
                    path,
                    "read-file",
                    "source data exceeds the 256 MiB per-file or 512 MiB total import limit"
                };
                return false;
            }

            std::ifstream input(path, std::ios::binary);
            if (!input)
            {
                if (p_error)
                    *p_error = "cannot open file";
                context.callback_error = AssetError{
                    AssetErrorCode::ReadFailed, path, "read-file", "cannot open file"
                };
                return false;
            }

            std::vector<unsigned char> data(static_cast<std::size_t>(size));
            if (!data.empty())
            {
                input.read(
                    reinterpret_cast<char*>(data.data()),
                    static_cast<std::streamsize>(data.size()));
                if (!input || static_cast<std::size_t>(input.gcount()) != data.size())
                {
                    if (p_error)
                        *p_error = "file read was incomplete";
                    context.callback_error = AssetError{
                        AssetErrorCode::ReadFailed,
                        path,
                        "read-file",
                        "file read was incomplete"
                    };
                    return false;
                }
            }

            context.bytes_read += size;
            *p_output = std::move(data);
            return true;
        }

        bool decode_image(
            tinygltf::Image* p_image,
            const int p_image_index,
            std::string* p_error,
            std::string*,
            const int p_requested_width,
            const int p_requested_height,
            const unsigned char* p_bytes,
            const int p_size,
            void* p_user_data)
        {
            auto& context = *static_cast<ImportContext*>(p_user_data);
            if (context.cancellation->is_cancelled())
            {
                if (p_error)
                    *p_error = "asset import cancelled";
                return false;
            }
            if (!p_bytes || p_size <= 0)
            {
                if (p_error)
                    *p_error = "image source is empty";
                context.callback_error = AssetError{
                    AssetErrorCode::MalformedAsset,
                    context.source_path,
                    "decode-image",
                    "image source is empty"
                };
                return false;
            }

            int width = 0;
            int height = 0;
            int channels = 0;
            if (stbi_info_from_memory(p_bytes, p_size, &width, &height, &channels) == 0 ||
                width <= 0 || height <= 0 || channels <= 0 || channels > 4)
            {
                if (p_error)
                    *p_error = stbi_failure_reason()
                        ? stbi_failure_reason()
                        : "image header is invalid";
                context.callback_error = AssetError{
                    AssetErrorCode::MalformedAsset,
                    context.source_path,
                    "decode-image",
                    p_error ? *p_error : "image header is invalid"
                };
                return false;
            }

            const std::uint64_t decoded_bytes =
                static_cast<std::uint64_t>(width) *
                static_cast<std::uint64_t>(height) * 4ULL;
            if (width > max_image_dimension || height > max_image_dimension ||
                decoded_bytes > max_decoded_image_bytes)
            {
                if (p_error)
                    *p_error = "decoded image exceeds the configured dimension or byte limit";
                context.callback_error = AssetError{
                    AssetErrorCode::ResourceLimit,
                    context.source_path,
                    "decode-image",
                    "decoded image exceeds 16384 pixels per dimension or 256 MiB"
                };
                return false;
            }

            if (!tinygltf::LoadImageData(
                    p_image, p_image_index, p_error, nullptr,
                    p_requested_width, p_requested_height, p_bytes, p_size, nullptr))
            {
                context.callback_error = AssetError{
                    AssetErrorCode::MalformedAsset,
                    context.source_path,
                    "decode-image",
                    p_error && !p_error->empty()
                        ? *p_error
                        : "image decoder rejected the image data"
                };
                return false;
            }
            return true;
        }

        std::size_t checked_component_size(int p_component_type, const AssetKey& p_key)
        {
            const int size = tinygltf::GetComponentSizeInBytes(
                static_cast<std::uint32_t>(p_component_type));
            if (size <= 0)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "accessor has an unknown component type");
            }
            return static_cast<std::size_t>(size);
        }

        double read_component(
            const unsigned char* p_data,
            int p_component_type,
            bool p_normalized,
            const AssetKey& p_key)
        {
            switch (p_component_type)
            {
            case TINYGLTF_COMPONENT_TYPE_BYTE:
            {
                std::int8_t value = 0;
                std::memcpy(&value, p_data, sizeof(value));
                return p_normalized
                    ? std::max(-1.0, static_cast<double>(value) / 127.0)
                    : static_cast<double>(value);
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
            {
                std::uint8_t value = 0;
                std::memcpy(&value, p_data, sizeof(value));
                return p_normalized
                    ? static_cast<double>(value) / 255.0
                    : static_cast<double>(value);
            }
            case TINYGLTF_COMPONENT_TYPE_SHORT:
            {
                std::int16_t value = 0;
                std::memcpy(&value, p_data, sizeof(value));
                return p_normalized
                    ? std::max(-1.0, static_cast<double>(value) / 32767.0)
                    : static_cast<double>(value);
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
            {
                std::uint16_t value = 0;
                std::memcpy(&value, p_data, sizeof(value));
                return p_normalized
                    ? static_cast<double>(value) / 65535.0
                    : static_cast<double>(value);
            }
            case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
            {
                std::uint32_t value = 0;
                std::memcpy(&value, p_data, sizeof(value));
                return p_normalized
                    ? static_cast<double>(value) / 4294967295.0
                    : static_cast<double>(value);
            }
            case TINYGLTF_COMPONENT_TYPE_FLOAT:
            {
                float value = 0.0f;
                std::memcpy(&value, p_data, sizeof(value));
                return static_cast<double>(value);
            }
            default:
                throw import_error(
                    AssetErrorCode::UnsupportedFeature, p_key, "accessor",
                    "accessor component type is not supported for this attribute");
            }
        }

        std::vector<double> read_accessor(
            const tinygltf::Model& p_model,
            int p_accessor_index,
            int p_expected_type,
            const AssetKey& p_key,
            const ImportCancellationToken& p_cancellation)
        {
            if (p_accessor_index < 0 ||
                static_cast<std::size_t>(p_accessor_index) >= p_model.accessors.size())
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "primitive references an accessor outside the accessor array");
            }

            const tinygltf::Accessor& accessor =
                p_model.accessors[static_cast<std::size_t>(p_accessor_index)];
            if (accessor.type != p_expected_type)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "accessor has an unexpected element type");
            }
            if (accessor.sparse.isSparse)
            {
                throw import_error(
                    AssetErrorCode::UnsupportedFeature, p_key, "accessor",
                    "sparse accessors are not supported by the static importer");
            }
            if (accessor.bufferView < 0 ||
                static_cast<std::size_t>(accessor.bufferView) >= p_model.bufferViews.size())
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "accessor references a missing buffer view");
            }
            if (accessor.count == 0 ||
                accessor.count > std::numeric_limits<std::uint32_t>::max())
            {
                throw import_error(
                    AssetErrorCode::ResourceLimit, p_key, "accessor",
                    "accessor element count is empty or exceeds the supported limit");
            }

            const tinygltf::BufferView& view =
                p_model.bufferViews[static_cast<std::size_t>(accessor.bufferView)];
            if (view.buffer < 0 ||
                static_cast<std::size_t>(view.buffer) >= p_model.buffers.size())
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "buffer view references a missing buffer");
            }
            const tinygltf::Buffer& buffer =
                p_model.buffers[static_cast<std::size_t>(view.buffer)];
            const std::size_t component_size =
                checked_component_size(accessor.componentType, p_key);
            const int component_count = tinygltf::GetNumComponentsInType(
                static_cast<std::uint32_t>(accessor.type));
            if (component_count <= 0)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "accessor has an unknown element type");
            }

            const std::size_t components = static_cast<std::size_t>(component_count);
            if (components > std::numeric_limits<std::size_t>::max() / component_size)
            {
                throw import_error(
                    AssetErrorCode::ResourceLimit, p_key, "accessor",
                    "accessor element size overflows");
            }
            const std::size_t element_size = components * component_size;
            const int stride_result = accessor.ByteStride(view);
            if (stride_result < 0 ||
                static_cast<std::size_t>(stride_result) < element_size)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "accessor byte stride is invalid");
            }
            const std::size_t stride = static_cast<std::size_t>(stride_result);
            const std::size_t last_element = accessor.count - 1;
            if (accessor.byteOffset >
                std::numeric_limits<std::size_t>::max() - element_size)
            {
                throw import_error(
                    AssetErrorCode::ResourceLimit, p_key, "accessor",
                    "accessor byte range overflows");
            }
            if (last_element != 0 &&
                stride > (std::numeric_limits<std::size_t>::max() -
                    accessor.byteOffset - element_size) / last_element)
            {
                throw import_error(
                    AssetErrorCode::ResourceLimit, p_key, "accessor",
                    "accessor byte range overflows");
            }
            const std::size_t end =
                accessor.byteOffset + last_element * stride + element_size;
            if (end > view.byteLength ||
                view.byteOffset > buffer.data.size() ||
                end > buffer.data.size() - view.byteOffset)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "accessor",
                    "accessor byte range exceeds its buffer view or buffer");
            }
            if (accessor.count >
                std::numeric_limits<std::size_t>::max() / components)
            {
                throw import_error(
                    AssetErrorCode::ResourceLimit, p_key, "accessor",
                    "accessor output size overflows");
            }

            std::vector<double> values(accessor.count * components);
            for (std::size_t element = 0; element < accessor.count; ++element)
            {
                if ((element & 0x3fffU) == 0 && p_cancellation.is_cancelled())
                {
                    throw import_error(
                        AssetErrorCode::Cancelled, p_key, "accessor",
                        "asset import was cancelled");
                }
                const unsigned char* source = buffer.data.data() + view.byteOffset +
                    accessor.byteOffset + element * stride;
                for (std::size_t component = 0; component < components; ++component)
                {
                    values[element * components + component] = read_component(
                        source + component * component_size,
                        accessor.componentType, accessor.normalized, p_key);
                }
            }
            return values;
        }

        void require_finite(double p_value, const AssetKey& p_key, const char* p_field)
        {
            if (!std::isfinite(p_value) ||
                std::abs(p_value) > std::numeric_limits<float>::max())
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "convert",
                    std::string(p_field) + " contains a non-finite or out-of-range value");
            }
        }

        math::Transform3D node_transform(
            const tinygltf::Node& p_node,
            const AssetKey& p_key)
        {
            if (!p_node.matrix.empty())
            {
                if (p_node.matrix.size() != 16)
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "nodes",
                        "node matrix must have sixteen components");
                }
                for (double value : p_node.matrix)
                    require_finite(value, p_key, "node matrix");
                return {
                    {
                        {
                            static_cast<float>(p_node.matrix[0]),
                            static_cast<float>(p_node.matrix[1]),
                            static_cast<float>(p_node.matrix[2])
                        },
                        {
                            static_cast<float>(p_node.matrix[4]),
                            static_cast<float>(p_node.matrix[5]),
                            static_cast<float>(p_node.matrix[6])
                        },
                        {
                            static_cast<float>(p_node.matrix[8]),
                            static_cast<float>(p_node.matrix[9]),
                            static_cast<float>(p_node.matrix[10])
                        }
                    },
                    {
                        static_cast<float>(p_node.matrix[12]),
                        static_cast<float>(p_node.matrix[13]),
                        static_cast<float>(p_node.matrix[14])
                    }
                };
            }

            const std::vector<double> translation = p_node.translation.empty()
                ? std::vector<double>{ 0.0, 0.0, 0.0 }
                : p_node.translation;
            const std::vector<double> scale = p_node.scale.empty()
                ? std::vector<double>{ 1.0, 1.0, 1.0 }
                : p_node.scale;
            const std::vector<double> rotation = p_node.rotation.empty()
                ? std::vector<double>{ 0.0, 0.0, 0.0, 1.0 }
                : p_node.rotation;
            if (translation.size() != 3 || scale.size() != 3 ||
                rotation.size() != 4)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "nodes",
                    "node translation, rotation, or scale has the wrong component count");
            }
            for (double value : translation)
                require_finite(value, p_key, "node translation");
            for (double value : scale)
                require_finite(value, p_key, "node scale");
            for (double value : rotation)
                require_finite(value, p_key, "node rotation");

            const math::Quaternion quaternion(
                static_cast<float>(rotation[0]),
                static_cast<float>(rotation[1]),
                static_cast<float>(rotation[2]),
                static_cast<float>(rotation[3]));
            if (quaternion.length_squared() <= 1.0e-12f)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "nodes",
                    "node rotation quaternion has zero length");
            }
            const math::Vector3 scale_vector(
                static_cast<float>(scale[0]),
                static_cast<float>(scale[1]),
                static_cast<float>(scale[2]));
            const math::Basis rotation_basis = math::Basis::from_quaternion(quaternion);
            const math::Basis scaled_basis(
                rotation_basis.x_axis * scale_vector.x,
                rotation_basis.y_axis * scale_vector.y,
                rotation_basis.z_axis * scale_vector.z);
            return {
                scaled_basis,
                {
                    static_cast<float>(translation[0]),
                    static_cast<float>(translation[1]),
                    static_cast<float>(translation[2])
                }
            };
        }

        void append_warning_lines(
            std::vector<std::string>& r_warnings,
            const std::string& p_warnings)
        {
            std::istringstream input(p_warnings);
            std::string line;
            while (std::getline(input, line))
            {
                if (!line.empty())
                    r_warnings.push_back(std::move(line));
            }
        }

        std::uint32_t checked_index(double p_value, const AssetKey& p_key)
        {
            if (!std::isfinite(p_value) || p_value < 0.0 ||
                p_value > std::numeric_limits<std::uint32_t>::max() ||
                std::floor(p_value) != p_value)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "indices",
                    "mesh index is not a valid unsigned 32-bit integer");
            }
            return static_cast<std::uint32_t>(p_value);
        }

        CpuMesh import_primitive(
            const tinygltf::Model& p_model,
            const tinygltf::Primitive& p_primitive,
            const std::string& p_mesh_name,
            const AssetKey& p_key,
            const ImportCancellationToken& p_cancellation)
        {
            if (!p_primitive.targets.empty())
            {
                throw import_error(
                    AssetErrorCode::UnsupportedFeature, p_key, "meshes",
                    "morph target primitives are not supported");
            }
            if (p_primitive.mode != -1 &&
                p_primitive.mode != TINYGLTF_MODE_TRIANGLES &&
                p_primitive.mode != TINYGLTF_MODE_TRIANGLE_STRIP &&
                p_primitive.mode != TINYGLTF_MODE_TRIANGLE_FAN)
            {
                throw import_error(
                    AssetErrorCode::UnsupportedFeature, p_key, "meshes",
                    "only triangle, triangle-strip, and triangle-fan primitives are supported");
            }

            for (const auto& attribute : p_primitive.attributes)
            {
                if (attribute.first == "JOINTS_0" || attribute.first == "WEIGHTS_0" ||
                    attribute.first.rfind("JOINTS_", 0) == 0 ||
                    attribute.first.rfind("WEIGHTS_", 0) == 0)
                {
                    throw import_error(
                        AssetErrorCode::UnsupportedFeature, p_key, "meshes",
                        "skinned vertex attributes are not supported");
                }
            }

            const auto position_attribute = p_primitive.attributes.find("POSITION");
            if (position_attribute == p_primitive.attributes.end())
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "meshes",
                    "triangle primitive has no POSITION attribute");
            }
            const std::vector<double> positions = read_accessor(
                p_model, position_attribute->second, TINYGLTF_TYPE_VEC3,
                p_key, p_cancellation);
            const tinygltf::Accessor& position_accessor =
                p_model.accessors[static_cast<std::size_t>(position_attribute->second)];
            if (position_accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT ||
                position_accessor.normalized)
            {
                throw import_error(
                    AssetErrorCode::UnsupportedFeature, p_key, "meshes",
                    "POSITION attributes must use unnormalized floating-point values");
            }
            const std::size_t vertex_count = positions.size() / 3;

            CpuMesh mesh;
            mesh.name = p_mesh_name;
            mesh.vertices.resize(vertex_count);
            if (p_primitive.material >= 0)
            {
                if (static_cast<std::size_t>(p_primitive.material) >=
                    p_model.materials.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "materials",
                        "primitive references a material outside the material array");
                }
                mesh.material_index =
                    static_cast<std::size_t>(p_primitive.material);
            }

            for (std::size_t index = 0; index < vertex_count; ++index)
            {
                const double x = positions[index * 3];
                const double y = positions[index * 3 + 1];
                const double z = positions[index * 3 + 2];
                require_finite(x, p_key, "position");
                require_finite(y, p_key, "position");
                require_finite(z, p_key, "position");
                const math::Vector3 position(
                    static_cast<float>(x),
                    static_cast<float>(y),
                    static_cast<float>(z));
                mesh.vertices[index].position = position;
                if (index == 0)
                {
                    mesh.bounds_min = position;
                    mesh.bounds_max = position;
                }
                else
                {
                    mesh.bounds_min.x = std::min(mesh.bounds_min.x, position.x);
                    mesh.bounds_min.y = std::min(mesh.bounds_min.y, position.y);
                    mesh.bounds_min.z = std::min(mesh.bounds_min.z, position.z);
                    mesh.bounds_max.x = std::max(mesh.bounds_max.x, position.x);
                    mesh.bounds_max.y = std::max(mesh.bounds_max.y, position.y);
                    mesh.bounds_max.z = std::max(mesh.bounds_max.z, position.z);
                }
            }
            if (vertex_count == 0)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "meshes",
                    "triangle primitive has no vertices");
            }

            const auto normal_attribute = p_primitive.attributes.find("NORMAL");
            if (normal_attribute != p_primitive.attributes.end())
            {
                const std::vector<double> normals = read_accessor(
                    p_model, normal_attribute->second, TINYGLTF_TYPE_VEC3,
                    p_key, p_cancellation);
                const tinygltf::Accessor& accessor =
                    p_model.accessors[static_cast<std::size_t>(normal_attribute->second)];
                if (accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT ||
                    accessor.normalized)
                {
                    throw import_error(
                        AssetErrorCode::UnsupportedFeature, p_key, "meshes",
                        "NORMAL attributes must use unnormalized floating-point values");
                }
                if (normals.size() != positions.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "meshes",
                        "NORMAL and POSITION attributes have different vertex counts");
                }
                for (std::size_t index = 0; index < vertex_count; ++index)
                {
                    for (std::size_t axis = 0; axis < 3; ++axis)
                        require_finite(normals[index * 3 + axis], p_key, "normal");
                    mesh.vertices[index].normal = {
                        static_cast<float>(normals[index * 3]),
                        static_cast<float>(normals[index * 3 + 1]),
                        static_cast<float>(normals[index * 3 + 2])
                    };
                }
            }

            const auto tex_coord_attribute = p_primitive.attributes.find("TEXCOORD_0");
            if (tex_coord_attribute != p_primitive.attributes.end())
            {
                const std::vector<double> tex_coords = read_accessor(
                    p_model, tex_coord_attribute->second, TINYGLTF_TYPE_VEC2,
                    p_key, p_cancellation);
                const tinygltf::Accessor& accessor =
                    p_model.accessors[static_cast<std::size_t>(tex_coord_attribute->second)];
                const bool valid_component_type =
                    accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT ||
                    ((accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
                        accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) &&
                        accessor.normalized);
                if (!valid_component_type)
                {
                    throw import_error(
                        AssetErrorCode::UnsupportedFeature, p_key, "meshes",
                        "TEXCOORD_0 must be float or normalized unsigned integer data");
                }
                if (tex_coords.size() != vertex_count * 2)
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "meshes",
                        "TEXCOORD_0 and POSITION attributes have different vertex counts");
                }
                for (std::size_t index = 0; index < vertex_count; ++index)
                {
                    require_finite(tex_coords[index * 2], p_key, "texture coordinate");
                    require_finite(tex_coords[index * 2 + 1], p_key, "texture coordinate");
                    mesh.vertices[index].tex_coord = {
                        static_cast<float>(tex_coords[index * 2]),
                        static_cast<float>(tex_coords[index * 2 + 1])
                    };
                }
            }

            std::vector<std::uint32_t> source_indices;
            if (p_primitive.indices >= 0)
            {
                if (static_cast<std::size_t>(p_primitive.indices) >=
                    p_model.accessors.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "indices",
                        "primitive references an index accessor outside the accessor array");
                }
                const tinygltf::Accessor& accessor =
                    p_model.accessors[static_cast<std::size_t>(p_primitive.indices)];
                if (accessor.normalized ||
                    (accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE &&
                        accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT &&
                        accessor.componentType != TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT))
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "indices",
                        "indices must use unnormalized unsigned integer values");
                }
                const std::vector<double> indices = read_accessor(
                    p_model, p_primitive.indices, TINYGLTF_TYPE_SCALAR,
                    p_key, p_cancellation);
                source_indices.reserve(indices.size());
                for (double index : indices)
                    source_indices.push_back(checked_index(index, p_key));
            }
            else
            {
                source_indices.reserve(vertex_count);
                for (std::size_t index = 0; index < vertex_count; ++index)
                    source_indices.push_back(static_cast<std::uint32_t>(index));
            }

            const int mode = p_primitive.mode == -1
                ? TINYGLTF_MODE_TRIANGLES
                : p_primitive.mode;
            if (mode == TINYGLTF_MODE_TRIANGLES)
            {
                if (source_indices.size() % 3 != 0)
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "indices",
                        "triangle primitive index count is not divisible by three");
                }
                mesh.indices = std::move(source_indices);
            }
            else if (mode == TINYGLTF_MODE_TRIANGLE_STRIP)
            {
                if (source_indices.size() > 2)
                    mesh.indices.reserve((source_indices.size() - 2) * 3);
                for (std::size_t index = 2; index < source_indices.size(); ++index)
                {
                    if ((index & 1U) == 0)
                    {
                        mesh.indices.push_back(source_indices[index - 2]);
                        mesh.indices.push_back(source_indices[index - 1]);
                    }
                    else
                    {
                        mesh.indices.push_back(source_indices[index - 1]);
                        mesh.indices.push_back(source_indices[index - 2]);
                    }
                    mesh.indices.push_back(source_indices[index]);
                }
            }
            else
            {
                if (source_indices.size() > 2)
                    mesh.indices.reserve((source_indices.size() - 2) * 3);
                for (std::size_t index = 2; index < source_indices.size(); ++index)
                {
                    mesh.indices.push_back(source_indices[0]);
                    mesh.indices.push_back(source_indices[index - 1]);
                    mesh.indices.push_back(source_indices[index]);
                }
            }

            for (std::uint32_t index : mesh.indices)
            {
                if (index >= mesh.vertices.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "indices",
                        "mesh index is outside the vertex array");
                }
            }
            if (normal_attribute == p_primitive.attributes.end())
            {
                for (std::size_t index = 0; index < mesh.indices.size(); index += 3)
                {
                    const std::uint32_t first = mesh.indices[index];
                    const std::uint32_t second = mesh.indices[index + 1];
                    const std::uint32_t third = mesh.indices[index + 2];
                    const math::Vector3 edge_a =
                        mesh.vertices[second].position - mesh.vertices[first].position;
                    const math::Vector3 edge_b =
                        mesh.vertices[third].position - mesh.vertices[first].position;
                    const math::Vector3 face_normal = edge_a.cross(edge_b);
                    if (!face_normal.is_finite())
                    {
                        throw import_error(
                            AssetErrorCode::MalformedAsset, p_key, "meshes",
                            "generated vertex normals are non-finite");
                    }
                    mesh.vertices[first].normal += face_normal;
                    mesh.vertices[second].normal += face_normal;
                    mesh.vertices[third].normal += face_normal;
                }
                for (CpuVertex& vertex : mesh.vertices)
                {
                    if (!vertex.normal.is_finite())
                    {
                        throw import_error(
                            AssetErrorCode::MalformedAsset, p_key, "meshes",
                            "generated vertex normals are non-finite");
                    }
                    vertex.normal = vertex.normal.normalized();
                }
            }
            return mesh;
        }

        CpuTextureFilter import_filter(int p_filter, bool p_minification, const AssetKey& p_key)
        {
            if (p_filter == -1)
                return CpuTextureFilter::Linear;
            if (p_filter == TINYGLTF_TEXTURE_FILTER_NEAREST ||
                p_filter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_NEAREST ||
                p_filter == TINYGLTF_TEXTURE_FILTER_NEAREST_MIPMAP_LINEAR)
            {
                if (!p_minification &&
                    p_filter != TINYGLTF_TEXTURE_FILTER_NEAREST)
                {
                    throw import_error(AssetErrorCode::MalformedAsset, p_key, "materials",
                                       "texture magnification filter uses an invalid mipmap mode");
                }
                return CpuTextureFilter::Nearest;
            }
            if (p_filter == TINYGLTF_TEXTURE_FILTER_LINEAR ||
                p_filter == TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_NEAREST ||
                p_filter == TINYGLTF_TEXTURE_FILTER_LINEAR_MIPMAP_LINEAR)
            {
                if (!p_minification && p_filter != TINYGLTF_TEXTURE_FILTER_LINEAR)
                {
                    throw import_error(AssetErrorCode::MalformedAsset, p_key, "materials",
                                       "texture magnification filter uses an invalid mipmap mode");
                }
                return CpuTextureFilter::Linear;
            }
            throw import_error(AssetErrorCode::MalformedAsset, p_key, "materials",
                               "texture filter value is invalid");
        }

        CpuTextureAddressMode import_address_mode(int p_mode, const AssetKey& p_key)
        {
            switch (p_mode)
            {
            case TINYGLTF_TEXTURE_WRAP_REPEAT:
                return CpuTextureAddressMode::Repeat;
            case TINYGLTF_TEXTURE_WRAP_MIRRORED_REPEAT:
                return CpuTextureAddressMode::MirroredRepeat;
            case TINYGLTF_TEXTURE_WRAP_CLAMP_TO_EDGE:
                return CpuTextureAddressMode::ClampToEdge;
            default:
                throw import_error(AssetErrorCode::MalformedAsset, p_key, "materials",
                                   "texture address mode is invalid");
            }
        }

        CpuTextureSampler import_sampler(const tinygltf::Sampler& p_source, const AssetKey& p_key)
        {
            CpuTextureSampler sampler;
            sampler.min_filter = import_filter(p_source.minFilter, true, p_key);
            sampler.mag_filter = import_filter(p_source.magFilter, false, p_key);
            sampler.wrap_s = import_address_mode(p_source.wrapS, p_key);
            sampler.wrap_t = import_address_mode(p_source.wrapT, p_key);
            return sampler;
        }

        CpuMaterial import_material(
            const tinygltf::Model& p_model,
            const tinygltf::Material& p_source,
            const AssetKey& p_key,
            std::vector<std::string>& r_warnings)
        {
            CpuMaterial material;
            material.name = p_source.name;
            if (p_source.pbrMetallicRoughness.baseColorFactor.size() != 4)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "materials",
                    "material base color must contain four components");
            }
            for (std::size_t index = 0; index < material.base_color.size(); ++index)
            {
                const double value =
                    p_source.pbrMetallicRoughness.baseColorFactor[index];
                require_finite(value, p_key, "material base color");
                material.base_color[index] = static_cast<float>(value);
            }
            require_finite(
                p_source.pbrMetallicRoughness.metallicFactor, p_key, "metallic factor");
            require_finite(
                p_source.pbrMetallicRoughness.roughnessFactor, p_key, "roughness factor");
            material.metallic =
                static_cast<float>(p_source.pbrMetallicRoughness.metallicFactor);
            material.roughness =
                static_cast<float>(p_source.pbrMetallicRoughness.roughnessFactor);
            material.alpha_cutoff = static_cast<float>(p_source.alphaCutoff);
            material.double_sided = p_source.doubleSided;
            require_finite(p_source.alphaCutoff, p_key, "material alpha cutoff");
            if (p_source.alphaMode == "MASK")
                material.alpha_mode = CpuMaterial::AlphaMode::Mask;
            else if (p_source.alphaMode == "BLEND")
                material.alpha_mode = CpuMaterial::AlphaMode::Blend;
            else if (p_source.alphaMode != "OPAQUE")
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "materials",
                    "material uses an unknown alpha mode");
            }

            const auto import_texture_slot =
                [&](const auto& p_texture_info, const char* p_slot_name,
                    std::optional<std::size_t>& r_image_index,
                    CpuTextureSampler& r_sampler)
            {
                if (p_texture_info.index < 0)
                    return;
                if (p_texture_info.texCoord != 0)
                {
                    throw import_error(
                        AssetErrorCode::UnsupportedFeature, p_key, "materials",
                        std::string(p_slot_name) +
                            " textures using TEXCOORD sets other than zero are not supported");
                }
                if (static_cast<std::size_t>(p_texture_info.index) >= p_model.textures.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "materials",
                        std::string(p_slot_name) +
                            " texture references a texture outside the texture array");
                }
                const tinygltf::Texture& texture = p_model.textures[
                    static_cast<std::size_t>(p_texture_info.index)];
                const int image_index = texture.source;
                if (image_index < 0 ||
                    static_cast<std::size_t>(image_index) >= p_model.images.size())
                {
                    throw import_error(
                        AssetErrorCode::UnsupportedFeature, p_key, "materials",
                        std::string(p_slot_name) +
                            " texture does not resolve to a core glTF image");
                }
                r_image_index = static_cast<std::size_t>(image_index);
                if (texture.sampler >= 0)
                {
                    if (static_cast<std::size_t>(texture.sampler) >= p_model.samplers.size())
                    {
                        throw import_error(
                            AssetErrorCode::MalformedAsset, p_key, "materials",
                            std::string(p_slot_name) +
                                " texture references a sampler outside the sampler array");
                    }
                    r_sampler = import_sampler(
                        p_model.samplers[static_cast<std::size_t>(texture.sampler)], p_key);
                }
                else if (texture.sampler != -1)
                {
                    throw import_error(AssetErrorCode::MalformedAsset, p_key, "materials",
                                       std::string(p_slot_name) +
                                           " texture has an invalid sampler index");
                }
            };
            import_texture_slot(p_source.pbrMetallicRoughness.baseColorTexture,
                                "base-color", material.base_color_image,
                                material.base_color_sampler);
            import_texture_slot(p_source.pbrMetallicRoughness.metallicRoughnessTexture,
                                "metallic-roughness", material.metallic_roughness_image,
                                material.metallic_roughness_sampler);
            if (p_source.normalTexture.index >= 0 ||
                p_source.occlusionTexture.index >= 0 ||
                p_source.emissiveTexture.index >= 0)
            {
                std::string unsupported_slots;
                if (p_source.normalTexture.index >= 0)
                    unsupported_slots = "normal";
                if (p_source.occlusionTexture.index >= 0)
                    unsupported_slots += unsupported_slots.empty() ? "occlusion" : ", occlusion";
                if (p_source.emissiveTexture.index >= 0)
                    unsupported_slots += unsupported_slots.empty() ? "emissive" : ", emissive";
                r_warnings.push_back("material '" + p_source.name + "' uses unsupported " +
                                     unsupported_slots + " texture slot(s)");
            }
            return material;
        }
    }

    std::string GltfStaticSceneImporter::identifier() const
    {
        return "tinygltf-2.8.10-static-v2";
    }

    CpuStaticScene GltfStaticSceneImporter::import(
        const AssetKey& p_key,
        const ImportCancellationToken& p_cancellation)
    {
        if (p_cancellation.is_cancelled())
        {
            throw import_error(
                AssetErrorCode::Cancelled, p_key, "start",
                "asset import was cancelled");
        }

        std::string extension = p_key.source_path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char p_character)
            {
                return static_cast<char>(std::tolower(p_character));
            });
        if (extension != ".gltf" && extension != ".glb")
        {
            throw import_error(
                AssetErrorCode::UnsupportedFormat, p_key, "format",
                "expected a .gltf or .glb static scene");
        }

        std::error_code file_error;
        const std::uintmax_t root_file_size =
            std::filesystem::file_size(p_key.source_path, file_error);
        if (file_error)
        {
            throw import_error(
                AssetErrorCode::ReadFailed, p_key, "open",
                "cannot access source file: " + file_error.message());
        }
        if (root_file_size == 0)
        {
            throw import_error(
                AssetErrorCode::ReadFailed, p_key, "open",
                "source file is empty");
        }
        if (root_file_size > max_source_file_bytes)
        {
            throw import_error(
                AssetErrorCode::ResourceLimit, p_key, "open",
                "source file exceeds the 256 MiB import limit");
        }
        if (p_cancellation.is_cancelled())
        {
            throw import_error(
                AssetErrorCode::Cancelled, p_key, "open",
                "asset import was cancelled");
        }

        ImportContext context;
        context.cancellation = &p_cancellation;
        context.source_path = p_key.source_path;

        tinygltf::TinyGLTF loader;
        loader.SetPreserveImageChannels(true);
        loader.SetMaxExternalFileSize(static_cast<std::size_t>(max_source_file_bytes));
        loader.SetImageLoader(&decode_image, &context);
        loader.SetFsCallbacks({
            &file_exists,
            &expand_file_path,
            &read_whole_file,
            &tinygltf::WriteWholeFile,
            &get_file_size,
            &context
        });

        tinygltf::Model model;
        std::string error;
        std::string warning;
        const std::string filename = to_utf8(p_key.source_path);
        const bool loaded = extension == ".glb"
            ? loader.LoadBinaryFromFile(&model, &error, &warning, filename)
            : loader.LoadASCIIFromFile(&model, &error, &warning, filename);
        if (p_cancellation.is_cancelled())
        {
            throw import_error(
                AssetErrorCode::Cancelled, p_key, "parse",
                "asset import was cancelled");
        }
        if (!loaded)
        {
            if (context.callback_error)
                throw AssetImportException(std::move(*context.callback_error));
            throw import_error(
                AssetErrorCode::MalformedAsset, p_key, "parse",
                error.empty() ? "TinyGLTF rejected the source asset" : std::move(error));
        }
        if (model.asset.version.rfind("2.", 0) != 0)
        {
            throw import_error(
                AssetErrorCode::UnsupportedFeature, p_key, "validate",
                "only glTF 2.x assets are supported");
        }
        if (!model.extensionsRequired.empty())
        {
            std::string extensions;
            for (const std::string& required : model.extensionsRequired)
            {
                if (!extensions.empty())
                    extensions += ", ";
                extensions += required;
            }
            throw import_error(
                AssetErrorCode::UnsupportedFeature, p_key, "extensions",
                "required glTF extensions are not supported: " + extensions);
        }
        if (!model.animations.empty() || !model.skins.empty())
        {
            throw import_error(
                AssetErrorCode::UnsupportedFeature, p_key, "scene",
                "skinned and animated scenes are not supported by the static importer");
        }

        CpuStaticScene scene;
        scene.source_bytes = root_file_size;
        append_warning_lines(scene.warnings, warning);
        scene.materials.reserve(model.materials.size());
        for (const tinygltf::Material& material : model.materials)
        {
            scene.materials.push_back(
                import_material(model, material, p_key, scene.warnings));
        }

        scene.images.reserve(model.images.size());
        std::uint64_t decoded_image_bytes_total = 0;
        for (const tinygltf::Image& image : model.images)
        {
            if (p_cancellation.is_cancelled())
            {
                throw import_error(
                    AssetErrorCode::Cancelled, p_key, "images",
                    "asset import was cancelled");
            }
            if (image.width <= 0 || image.height <= 0 ||
                image.component <= 0 || image.component > 4)
            {
                throw import_error(
                    AssetErrorCode::MalformedAsset, p_key, "images",
                    "decoded image dimensions or component count are invalid");
            }
            const std::uint64_t byte_count =
                static_cast<std::uint64_t>(image.width) *
                static_cast<std::uint64_t>(image.height) *
                static_cast<std::uint64_t>(image.component);
            if (byte_count > max_decoded_image_bytes ||
                image.image.size() != byte_count ||
                byte_count > max_total_decoded_image_bytes -
                    decoded_image_bytes_total)
            {
                throw import_error(
                    AssetErrorCode::ResourceLimit, p_key, "images",
                    "decoded image byte count is invalid or exceeds per-image/total limits");
            }
            decoded_image_bytes_total += byte_count;
            CpuImage converted;
            converted.name = image.name;
            converted.width = static_cast<std::uint32_t>(image.width);
            converted.height = static_cast<std::uint32_t>(image.height);
            converted.channels = static_cast<std::uint32_t>(image.component);
            converted.pixels.assign(image.image.begin(), image.image.end());
            scene.images.push_back(std::move(converted));
        }

        std::vector<std::vector<std::size_t>> mesh_primitive_indices(model.meshes.size());
        for (std::size_t mesh_index = 0; mesh_index < model.meshes.size(); ++mesh_index)
        {
            const tinygltf::Mesh& source_mesh = model.meshes[mesh_index];
            auto& primitive_indices = mesh_primitive_indices[mesh_index];
            primitive_indices.reserve(source_mesh.primitives.size());
            for (const tinygltf::Primitive& primitive : source_mesh.primitives)
            {
                if (p_cancellation.is_cancelled())
                {
                    throw import_error(
                        AssetErrorCode::Cancelled, p_key, "meshes",
                        "asset import was cancelled");
                }
                primitive_indices.push_back(scene.meshes.size());
                scene.meshes.push_back(import_primitive(
                    model, primitive, source_mesh.name, p_key, p_cancellation));
            }
        }

        scene.nodes.resize(model.nodes.size());
        std::vector<std::size_t> parent_references(model.nodes.size(), 0);
        for (std::size_t node_index = 0; node_index < model.nodes.size(); ++node_index)
        {
            if (p_cancellation.is_cancelled())
            {
                throw import_error(
                    AssetErrorCode::Cancelled, p_key, "nodes",
                    "asset import was cancelled");
            }
            const tinygltf::Node& source_node = model.nodes[node_index];
            if (source_node.skin >= 0 || !source_node.weights.empty())
            {
                throw import_error(
                    AssetErrorCode::UnsupportedFeature, p_key, "nodes",
                    "skinned or morph-weighted nodes are not supported");
            }
            CpuSceneNode& node = scene.nodes[node_index];
            node.name = source_node.name;
            node.local_transform = node_transform(source_node, p_key);
            for (int child : source_node.children)
            {
                if (child < 0 || static_cast<std::size_t>(child) >= model.nodes.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "nodes",
                        "node references a child outside the node array");
                }
                const std::size_t child_index = static_cast<std::size_t>(child);
                if (++parent_references[child_index] != 1)
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "nodes",
                        "node hierarchy assigns a child to multiple parents");
                }
                scene.nodes[child_index].parent_index = node_index;
                node.children.push_back(child_index);
            }
            if (source_node.mesh >= 0)
            {
                if (static_cast<std::size_t>(source_node.mesh) >=
                    mesh_primitive_indices.size())
                {
                    throw import_error(
                        AssetErrorCode::MalformedAsset, p_key, "nodes",
                        "node references a mesh outside the mesh array");
                }
                node.meshes = mesh_primitive_indices[
                    static_cast<std::size_t>(source_node.mesh)];
            }
        }
        for (std::size_t node_index = 0; node_index < scene.nodes.size(); ++node_index)
        {
            if (parent_references[node_index] == 0)
                scene.root_nodes.push_back(node_index);
        }

        if (scene.nodes.empty() && scene.meshes.empty())
        {
            scene.warnings.push_back("asset contains no nodes or mesh primitives");
        }
        return scene;
    }
}
