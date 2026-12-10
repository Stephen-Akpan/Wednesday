#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/assets/GltfStaticSceneImporter.hpp"
#include "wednesday/core/Logger.hpp"
#include "wednesday/core/WorkerPool.hpp"
#include "wednesday/rendering/RenderSceneData.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

namespace Wesd::tests
{
    namespace
    {
        assets::StaticSceneHandle import_fixture(
            assets::AssetPipeline& p_pipeline,
            const std::filesystem::path& p_path)
        {
            auto handle = p_pipeline.request_static_scene(p_path);
            const auto deadline = std::chrono::steady_clock::now() +
                std::chrono::seconds(5);
            while (std::chrono::steady_clock::now() < deadline)
            {
                p_pipeline.pump_completions();
                const assets::AssetState state = handle.state();
                if (state == assets::AssetState::Ready ||
                    state == assets::AssetState::Failed ||
                    state == assets::AssetState::Cancelled)
                {
                    return handle;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            throw std::runtime_error("real glTF fixture import timed out");
        }

        std::filesystem::path fixture_path(const char* p_name)
        {
            return std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                "tests" / "fixtures" / p_name;
        }

        void imports_embedded_triangle_scene(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 4);

            auto handle = import_fixture(
                pipeline, fixture_path("static_triangle.gltf"));
            require(handle.state() == assets::AssetState::Ready,
                handle.error() ? handle.error()->message : "glTF import did not complete");
            const auto scene = handle.get();
            require(scene->source_bytes > 0, "source file byte count was not recorded");
            require(scene->nodes.size() == 2 && scene->root_nodes.size() == 1,
                "glTF node hierarchy was not imported");
            require(scene->nodes[0].name == "translated-root" &&
                scene->nodes[0].children.size() == 1 &&
                scene->nodes[1].parent_index == 0,
                "glTF parent/child references were not preserved");
            require(scene->nodes[0].local_transform.origin.is_equal_approx({ 1, 2, 3 }),
                "glTF node translation was not converted");
            require(scene->nodes[1].meshes.size() == 1,
                "node did not reference its imported primitive");

            const auto& mesh = scene->meshes.at(scene->nodes[1].meshes.front());
            require(mesh.name == "triangle" && mesh.vertices.size() == 3 &&
                mesh.indices == std::vector<std::uint32_t>({ 0, 1, 2 }),
                "glTF triangle geometry or indices were not imported");
            require(mesh.bounds_min == math::Vector3(0, 0, 0) &&
                mesh.bounds_max == math::Vector3(1, 1, 0),
                "glTF mesh bounds were not computed");
            require(mesh.material_index && *mesh.material_index == 0,
                "glTF primitive material was not mapped");
            require(mesh.vertices[0].normal.is_equal_approx({0.0f, 0.0f, 1.0f}),
                "missing glTF normals were not generated from triangle winding");
            require(scene->materials.size() == 1 &&
                scene->materials[0].base_color_image == 0 &&
                scene->materials[0].alpha_mode == assets::CpuMaterial::AlphaMode::Opaque,
                "glTF base color material or texture reference was not imported");
            require(scene->materials[0].base_color_sampler.min_filter ==
                        assets::CpuTextureFilter::Nearest &&
                    scene->materials[0].base_color_sampler.mag_filter ==
                        assets::CpuTextureFilter::Nearest &&
                    scene->materials[0].base_color_sampler.wrap_s ==
                        assets::CpuTextureAddressMode::ClampToEdge &&
                    scene->materials[0].base_color_sampler.wrap_t ==
                        assets::CpuTextureAddressMode::MirroredRepeat,
                    "glTF base color sampler options were not imported");
            require(scene->images.size() == 1 &&
                scene->images[0].width == 1 &&
                scene->images[0].height == 1 &&
                scene->images[0].channels == 4 &&
                scene->images[0].pixels.size() == 4,
                "embedded glTF image was not decoded to CPU pixels");

            pipeline.shutdown();
            workers.shutdown();
        }

        void imports_bird_model_for_lit_rendering(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 1);

            const auto handle = import_fixture(pipeline, fixture_path("bird.glb"));
            require(handle.state() == assets::AssetState::Ready,
                    handle.error() ? handle.error()->message : "bird GLB import did not complete");
            const auto scene = handle.get();
            require(scene->meshes.size() == 1 &&
                        scene->meshes[0].vertices.size() == 24968 &&
                        scene->meshes[0].indices.size() == 19002 * 3,
                    "bird GLB geometry counts differ from the checked-in rendering fixture");
            require(scene->materials.size() == 1 &&
                        scene->materials[0].metallic == 0.0f &&
                        scene->materials[0].roughness == 1.0f &&
                        scene->materials[0].base_color_image == 0,
                    "bird GLB base-color and metallic-roughness factors were not imported");
            require(scene->images.size() == 1 &&
                        scene->images[0].pixels.size() == 64ULL * 1024ULL * 1024ULL,
                    "bird GLB base-color image did not decode to its expected RGBA payload");
            for (const assets::CpuVertex& vertex : scene->meshes[0].vertices)
            {
                require(vertex.normal.is_finite() &&
                            std::abs(vertex.normal.length_squared() - 1.0f) < 0.01f,
                        "bird GLB contains a missing or non-normalized vertex normal");
            }

            const auto prepared = rendering::prepare_static_scene(*scene, 16.0f / 9.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches.size() == 1 &&
                        prepared.data->batches[0].index_count == 19002 * 3,
                    "bird GLB did not produce the expected single render batch");
            require(rendering::validate_render_scene_data(*prepared.data).succeeded(),
                    "bird GLB did not produce valid lit render data");

            pipeline.shutdown();
            workers.shutdown();
        }

        void imports_katana_pbr_textures_for_lit_rendering(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 1);

            const auto handle = import_fixture(
                pipeline, fixture_path("damascus_steel_katana.glb"));
            require(handle.state() == assets::AssetState::Ready,
                    handle.error() ? handle.error()->message
                                   : "katana GLB import did not complete");
            const auto scene = handle.get();
            require(scene->meshes.size() == 7 && scene->nodes.size() == 17 &&
                        scene->materials.size() == 1 && scene->images.size() == 3,
                    "katana GLB geometry or material inventory differs from the fixture");
            const assets::CpuMaterial& material = scene->materials[0];
            require(material.base_color_image == 0 &&
                        material.metallic_roughness_image == 1 &&
                        material.double_sided &&
                        material.metallic_roughness_sampler.min_filter ==
                            assets::CpuTextureFilter::Linear &&
                        material.metallic_roughness_sampler.mag_filter ==
                            assets::CpuTextureFilter::Linear &&
                        material.metallic_roughness_sampler.wrap_s ==
                            assets::CpuTextureAddressMode::Repeat &&
                        material.metallic_roughness_sampler.wrap_t ==
                            assets::CpuTextureAddressMode::Repeat,
                    "katana base-color or metallic-roughness material data was not imported");
            require(scene->images[1].width > 0 && scene->images[1].height > 0 &&
                        !scene->images[1].pixels.empty(),
                    "katana metallic-roughness texture did not decode");
            require(std::any_of(scene->warnings.begin(), scene->warnings.end(),
                                [](const std::string& warning)
                                {
                                    return warning.find("unsupported normal") !=
                                        std::string::npos;
                                }),
                    "unsupported katana normal map was not reported");

            std::size_t aligned_normal_samples = 0;
            std::size_t opposed_normal_samples = 0;
            for (const assets::CpuMesh& mesh : scene->meshes)
            {
                require(mesh.material_index == 0 && !mesh.indices.empty(),
                        "katana primitive did not retain the shared material and indices");
                for (const assets::CpuVertex& vertex : mesh.vertices)
                {
                    require(vertex.normal.is_finite() &&
                                std::abs(vertex.normal.length_squared() - 1.0f) < 0.01f,
                            "katana contains a missing or non-normalized vertex normal");
                }
                for (std::size_t index = 0; index + 2 < mesh.indices.size(); index += 3)
                {
                    const assets::CpuVertex& first = mesh.vertices[mesh.indices[index]];
                    const assets::CpuVertex& second = mesh.vertices[mesh.indices[index + 1]];
                    const assets::CpuVertex& third = mesh.vertices[mesh.indices[index + 2]];
                    const math::Vector3 face_normal =
                        (second.position - first.position)
                            .cross(third.position - first.position)
                            .normalized();
                    for (const assets::CpuVertex* vertex : {&first, &second, &third})
                    {
                        const float alignment = vertex->normal.dot(face_normal);
                        if (alignment > 0.05f)
                            ++aligned_normal_samples;
                        else if (alignment < -0.05f)
                            ++opposed_normal_samples;
                    }
                }
            }
            const std::size_t oriented_normal_samples =
                aligned_normal_samples + opposed_normal_samples;
            require(oriented_normal_samples > 0 &&
                        aligned_normal_samples * 10 >= oriented_normal_samples * 9,
                    "katana authored normals substantially disagree with triangle winding");
            const auto prepared = rendering::prepare_static_scene(*scene, 16.0f / 9.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches.size() == 7,
                    "katana primitive instances did not retain their separate node transforms");
            require(rendering::validate_render_scene_data(*prepared.data).succeeded(),
                    "katana PBR material did not produce valid render data");

            pipeline.shutdown();
            workers.shutdown();
        }

        void imports_glb_and_external_buffer_assets(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 4);

            auto glb = import_fixture(
                pipeline, fixture_path("static_triangle.glb"));
            require(glb.state() == assets::AssetState::Ready,
                glb.error() ? glb.error()->message : "GLB import did not complete");
            require(glb.get()->meshes.size() == 1 &&
                glb.get()->meshes.front().indices.size() == 3,
                "GLB binary geometry was not imported");

            auto external = import_fixture(
                pipeline, fixture_path("external_triangle.gltf"));
            require(external.state() == assets::AssetState::Ready,
                external.error() ? external.error()->message :
                    "external-buffer glTF import did not complete");
            require(external.get()->meshes.size() == 1 &&
                external.get()->meshes.front().vertices.size() == 3,
                "external glTF buffer was not read and decoded");

            pipeline.shutdown();
            workers.shutdown();
        }

        void imports_and_batches_compatible_primitives(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 2);

            auto handle = import_fixture(
                pipeline, fixture_path("static_two_primitives.gltf"));
            require(handle.state() == assets::AssetState::Ready,
                    handle.error() ? handle.error()->message :
                                     "multi-primitive glTF import did not complete");
            const auto scene = handle.get();
            require(scene->meshes.size() == 2 && scene->nodes[1].meshes.size() == 2 &&
                        scene->meshes[0].material_index == scene->meshes[1].material_index,
                    "fixture did not import two primitives with a shared material and node");

            const auto prepared = rendering::prepare_static_scene(*scene, 1.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(prepared.data->batches.size() == 1 &&
                        prepared.data->batches[0].index_count == 6 &&
                        prepared.data->batches[0].instance_count == 1,
                    "compatible imported primitives were not submitted as one batch");

            pipeline.shutdown();
            workers.shutdown();
        }

        void importer_reports_unsupported_formats_and_malformed_assets(
            const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 4);

            auto unsupported = import_fixture(
                pipeline, fixture_path("static_triangle.obj"));
            require(unsupported.state() == assets::AssetState::Failed &&
                unsupported.error() &&
                unsupported.error()->code == assets::AssetErrorCode::UnsupportedFormat,
                "unsupported file format was not reported explicitly");

            auto malformed = import_fixture(
                pipeline, fixture_path("invalid_asset.gltf"));
            require(malformed.state() == assets::AssetState::Failed &&
                malformed.error() &&
                (malformed.error()->code == assets::AssetErrorCode::MalformedAsset ||
                    malformed.error()->code == assets::AssetErrorCode::ResourceLimit),
                "malformed glTF data was not rejected explicitly");
            require(malformed.error()->stage.size() > 0 &&
                malformed.error()->source_path == fixture_path("invalid_asset.gltf"),
                "malformed glTF diagnostic omitted its stage or source path");

            auto unsupported_extension = import_fixture(
                pipeline, fixture_path("required_extension.gltf"));
            require(unsupported_extension.state() == assets::AssetState::Failed &&
                unsupported_extension.error() &&
                unsupported_extension.error()->code ==
                    assets::AssetErrorCode::UnsupportedFeature,
                "required unsupported glTF extension was not rejected explicitly");

            pipeline.shutdown();
            workers.shutdown();
        }
    }

    void register_gltf_importer_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "importer", "embedded-static-triangle",
            imports_embedded_triangle_scene });
        r_tests.push_back({ "importer", "bird-lit-render-fixture",
            imports_bird_model_for_lit_rendering });
        r_tests.push_back({ "importer", "katana-pbr-texture-fixture",
            imports_katana_pbr_textures_for_lit_rendering });
        r_tests.push_back({ "importer", "glb-and-external-buffer",
            imports_glb_and_external_buffer_assets });
        r_tests.push_back({ "importer", "material-compatible-primitives",
            imports_and_batches_compatible_primitives });
        r_tests.push_back({ "importer", "unsupported-and-malformed",
            importer_reports_unsupported_formats_and_malformed_assets });
    }
}
