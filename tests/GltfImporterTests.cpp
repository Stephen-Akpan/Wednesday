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
                std::chrono::seconds(60);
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

        void imports_katana_metallic_roughness_assets(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 1);

            const auto handle = import_fixture(pipeline, fixture_path("katana.glb"));
            require(handle.state() == assets::AssetState::Ready,
                    handle.error() ? handle.error()->message : "Katana import did not complete");
            const auto scene = handle.get();
            const auto metallic_material = std::find_if(
                scene->materials.begin(), scene->materials.end(),
                [](const assets::CpuMaterial& p_material)
                { return p_material.metallic > 0.9f && p_material.metallic_roughness_image; });
            require(metallic_material != scene->materials.end(),
                    "Katana metallic material did not retain its packed texture");
            require(*metallic_material->metallic_roughness_image < scene->images.size() &&
                        scene->images[*metallic_material->metallic_roughness_image].channels >= 3,
                    "Katana packed metallic-roughness image was not decoded as RGB data");

            const rendering::RenderScenePreparation prepared =
                rendering::prepare_static_scene(*scene, 16.0f / 9.0f);
            require(prepared.succeeded(), prepared.diagnostic);
            require(std::none_of(
                        prepared.data->warnings.begin(), prepared.data->warnings.end(),
                        [](const std::string& p_warning)
                        {
                            return p_warning.find("metallic-roughness lighting is not implemented") !=
                                   std::string::npos;
                        }),
                    "supported metallic-roughness materials were still reported as unlit");
            pipeline.shutdown();
            workers.shutdown();
        }

        void imports_third_party_normal_texture_material(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 1);

            const auto handle =
                import_fixture(pipeline, fixture_path("cube_-_normal_map_test.glb"));
            require(handle.state() == assets::AssetState::Ready,
                    handle.error() ? handle.error()->message :
                                     "normal-map cube GLB import did not complete");
            const auto scene = handle.get();
            const auto material = std::find_if(
                scene->materials.begin(), scene->materials.end(),
                [](const assets::CpuMaterial& p_material)
                { return p_material.normal_image.has_value(); });
            require(material != scene->materials.end() && material->normal_image == 0 &&
                        std::abs(material->normal_scale - 1.0f) < 0.0001f,
                    "third-party cube normal texture reference or scale was not imported");
            require(material->normal_sampler.mag_filter ==
                        assets::CpuTextureFilter::Linear &&
                        material->normal_sampler.wrap_s ==
                            assets::CpuTextureAddressMode::Repeat &&
                        scene->images[*material->normal_image].channels >= 3,
                    "third-party cube normal texture sampler or RGB image was not imported");
            require(!scene->meshes.empty() && scene->meshes[0].vertices.size() == 328 &&
                        scene->meshes[0].indices.size() == 612,
                    "third-party normal-map cube geometry was not imported");
            require(std::none_of(
                        scene->warnings.begin(), scene->warnings.end(),
                        [](const std::string& p_warning)
                        { return p_warning.find("normal") != std::string::npos; }),
                    "third-party cube normal texture was reported as unsupported");

            pipeline.shutdown();
            workers.shutdown();
        }

        void imports_generated_normal_texture_material(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<assets::GltfStaticSceneImporter>();
            assets::AssetPipeline pipeline(workers, importer, 1);

            const auto generated_handle =
                import_fixture(pipeline, fixture_path("normal_map.gltf"));
            require(generated_handle.state() == assets::AssetState::Ready,
                    generated_handle.error() ? generated_handle.error()->message :
                                               "generated normal-map fixture import failed");
            const auto generated_scene = generated_handle.get();
            require(generated_scene->materials.size() == 1 &&
                        generated_scene->materials[0].normal_image == 0 &&
                        std::abs(generated_scene->materials[0].normal_scale - 0.75f) < 0.0001f &&
                        generated_scene->materials[0].normal_sampler.wrap_s ==
                            assets::CpuTextureAddressMode::ClampToEdge,
                    "generated normal texture scale or sampler was not imported");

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
        r_tests.push_back({ "importer", "glb-and-external-buffer",
            imports_glb_and_external_buffer_assets });
        r_tests.push_back({ "importer", "material-compatible-primitives",
            imports_and_batches_compatible_primitives });
        if (std::filesystem::exists(fixture_path("katana.glb")))
        {
            r_tests.push_back({ "importer", "katana-metallic-roughness",
                imports_katana_metallic_roughness_assets });
        }
        r_tests.push_back({ "importer", "normal-texture-generated",
            imports_generated_normal_texture_material });
        if (std::filesystem::exists(fixture_path("cube_-_normal_map_test.glb")))
        {
            r_tests.push_back({ "importer", "normal-texture-third-party",
                imports_third_party_normal_texture_material });
        }
        r_tests.push_back({ "importer", "unsupported-and-malformed",
            importer_reports_unsupported_formats_and_malformed_assets });
    }
}
