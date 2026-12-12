#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/assets/AssetPipeline.hpp"
#include "wednesday/core/Logger.hpp"
#include "wednesday/core/WorkerPool.hpp"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace Wesd::tests
{
    namespace
    {
        class TestImporter final : public assets::StaticSceneImporter
        {
        public:
            explicit TestImporter(
                bool p_block = false,
                bool p_throw = false,
                bool p_malformed = false,
                bool p_invalid_metallic_roughness = false,
                bool p_invalid_normal_image = false)
                : m_block(p_block), m_throw(p_throw), m_malformed(p_malformed),
                  m_invalid_metallic_roughness(p_invalid_metallic_roughness),
                  m_invalid_normal_image(p_invalid_normal_image)
            {
            }

            std::string identifier() const override
            {
                return "test-importer-v1";
            }

            assets::CpuStaticScene import(
                const assets::AssetKey&,
                const assets::ImportCancellationToken& p_cancellation) override
            {
                {
                    std::unique_lock<std::mutex> lock(m_mutex);
                    ++m_calls;
                    m_condition.notify_all();
                    while (m_block && !m_released &&
                        !p_cancellation.is_cancelled())
                    {
                        m_condition.wait_for(lock, std::chrono::milliseconds(2));
                    }
                }

                if (p_cancellation.is_cancelled())
                    throw std::runtime_error("import cancelled");
                if (m_throw)
                    throw std::runtime_error("deliberate importer failure");

                assets::CpuStaticScene scene;
                scene.nodes.emplace_back();
                scene.nodes.front().name = "root";
                scene.root_nodes.push_back(0);
                if (m_malformed)
                    scene.nodes.front().meshes.push_back(1);
                if (m_invalid_metallic_roughness)
                {
                    scene.materials.emplace_back();
                    scene.materials.back().metallic_roughness_image = 0;
                }
                if (m_invalid_normal_image)
                {
                    scene.images.push_back({ "two-channel-normal", 1, 1, 2, {128, 255} });
                    scene.materials.emplace_back();
                    scene.materials.back().normal_image = 0;
                }
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_finished = true;
                }
                m_condition.notify_all();
                return scene;
            }

            bool wait_for_calls(std::size_t p_count)
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                return m_condition.wait_for(
                    lock, std::chrono::seconds(2),
                    [this, p_count]() { return m_calls >= p_count; });
            }

            bool wait_for_finished()
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                return m_condition.wait_for(
                    lock, std::chrono::seconds(2),
                    [this]() { return m_finished; });
            }

            std::size_t calls() const
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                return m_calls;
            }

            void release()
            {
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_released = true;
                }
                m_condition.notify_all();
            }

        private:
            const bool m_block;
            const bool m_throw;
            const bool m_malformed;
            const bool m_invalid_metallic_roughness;
            const bool m_invalid_normal_image;
            mutable std::mutex m_mutex;
            std::condition_variable m_condition;
            std::size_t m_calls = 0;
            bool m_released = false;
            bool m_finished = false;
        };

        bool pump_until(
            assets::AssetPipeline& p_pipeline,
            const assets::StaticSceneHandle& p_handle,
            assets::AssetState p_target)
        {
            const auto deadline = std::chrono::steady_clock::now() +
                std::chrono::seconds(2);
            while (std::chrono::steady_clock::now() < deadline)
            {
                p_pipeline.pump_completions();
                if (p_handle.state() == p_target)
                    return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return p_handle.state() == p_target;
        }

        void asset_requests_deduplicate_and_publish_on_owner(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<TestImporter>(true);
            assets::AssetPipeline pipeline(workers, importer, 4);

            const auto source = std::filesystem::path("content") / "mesh.glb";
            auto first = pipeline.request_static_scene(source);
            auto second = pipeline.request_static_scene(
                std::filesystem::path("content") / "." / "mesh.glb");
            require(importer->wait_for_calls(1), "deduplicated import did not start");
            require(importer->calls() == 1, "same-key requests started duplicate imports");
            require(first.state() == assets::AssetState::Loading &&
                second.state() == assets::AssetState::Loading,
                "deduplicated handles do not share loading state");

            importer->release();
            require(importer->wait_for_finished(), "blocked importer did not finish");
            require(first.state() != assets::AssetState::Ready,
                "worker published Ready before the owner pumped completions");
            require(pump_until(pipeline, first, assets::AssetState::Ready),
                "owner did not publish the completed asset");
            require(first.get() == second.get(),
                "deduplicated handles do not share immutable asset data");
            require(first.get()->nodes.size() == 1,
                "published scene data was not retained");
        }

        void asset_keys_include_import_options(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<TestImporter>();
            assets::AssetPipeline pipeline(workers, importer, 4);

            auto first = pipeline.request_static_scene("content/mesh.glb", "quality=low");
            auto second = pipeline.request_static_scene("content/mesh.glb", "quality=high");
            require(pump_until(pipeline, first, assets::AssetState::Ready),
                "first option variant did not finish");
            require(pump_until(pipeline, second, assets::AssetState::Ready),
                "second option variant did not finish");
            require(importer->calls() == 2,
                "different importer options were incorrectly deduplicated");
        }

        void asset_consumer_cancellation_is_independent(const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<TestImporter>(true);
            assets::AssetPipeline pipeline(workers, importer, 4);

            auto first = pipeline.request_static_scene("content/shared.glb");
            auto second = pipeline.request_static_scene("content/shared.glb");
            require(importer->wait_for_calls(1), "shared import did not start");
            first.cancel();
            require(!first.is_valid(), "cancelled consumer handle remained valid");
            require(second.is_valid() &&
                second.state() == assets::AssetState::Loading,
                "one consumer cancelled work still used by another");

            second.cancel();
            require(second.state() == assets::AssetState::Cancelled,
                "final consumer release did not cancel its request");
            pipeline.shutdown();
            require(second.state() == assets::AssetState::Cancelled,
                "cancelled request was published during shutdown");
        }

        void asset_consumer_reacquisition_races_safely_with_cancellation(
            const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(2, 8, logger);
            auto importer = std::make_shared<TestImporter>(true);
            assets::AssetPipeline pipeline(workers, importer, 4);

            auto original = pipeline.request_static_scene("content/racing.glb");
            require(importer->wait_for_calls(1), "race-test import did not start");
            std::thread cancellation([&original]() { original.cancel(); });
            auto replacement = pipeline.request_static_scene("content/racing.glb");
            cancellation.join();

            require(replacement.is_valid() &&
                replacement.state() != assets::AssetState::Cancelled,
                "new consumer inherited cancellation from a released lease");
            importer->release();
            require(pump_until(pipeline, replacement, assets::AssetState::Ready),
                "replacement consumer did not receive a completed import");
        }

        void asset_pipeline_bounds_admission_and_reports_import_errors(
            const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<TestImporter>(true);
            assets::AssetPipeline pipeline(workers, importer, 1);

            auto admitted = pipeline.request_static_scene("content/first.glb");
            require(importer->wait_for_calls(1), "admitted import did not start");
            auto rejected = pipeline.request_static_scene("content/second.glb");
            require(rejected.state() == assets::AssetState::Failed &&
                rejected.error()->code == assets::AssetErrorCode::QueueFull,
                "pipeline did not report its in-flight admission limit");
            importer->release();
            require(pump_until(pipeline, admitted, assets::AssetState::Ready),
                "admitted work did not finish after release");

            pipeline.shutdown();
            workers.shutdown();

            std::ostringstream second_log_output;
            Logger second_logger(second_log_output);
            WorkerPool second_workers(1, 8, second_logger);
            auto failing_importer = std::make_shared<TestImporter>(false, true);
            assets::AssetPipeline failing_pipeline(second_workers, failing_importer, 2);
            auto failed = failing_pipeline.request_static_scene("content/broken.glb");
            require(pump_until(failing_pipeline, failed, assets::AssetState::Failed),
                "importer exception was not surfaced as a failed asset");
            require(failed.error() &&
                failed.error()->code == assets::AssetErrorCode::ImportFailed &&
                failed.error()->message == "deliberate importer failure",
                "importer failure details were lost");

            std::ostringstream malformed_log_output;
            Logger malformed_logger(malformed_log_output);
            WorkerPool malformed_workers(1, 8, malformed_logger);
            auto malformed_importer =
                std::make_shared<TestImporter>(false, false, true);
            assets::AssetPipeline malformed_pipeline(
                malformed_workers, malformed_importer, 2);
            auto malformed =
                malformed_pipeline.request_static_scene("content/malformed.glb");
            require(pump_until(malformed_pipeline, malformed, assets::AssetState::Failed),
                "invalid CPU scene data was published instead of rejected");
            require(malformed.error() &&
                malformed.error()->code == assets::AssetErrorCode::InvalidAsset &&
                malformed.error()->stage == "validate",
                "invalid CPU scene validation error was not retained");
        }

        void asset_pipeline_reports_stopped_workers_and_shuts_down_cooperatively(
            const TestOptions&)
        {
            std::ostringstream stopped_log_output;
            Logger stopped_logger(stopped_log_output);
            WorkerPool stopped_workers(1, 8, stopped_logger);
            stopped_workers.shutdown();
            auto stopped_importer = std::make_shared<TestImporter>();
            assets::AssetPipeline stopped_pipeline(
                stopped_workers, stopped_importer, 2);
            auto stopped = stopped_pipeline.request_static_scene("content/stopped.glb");
            require(stopped.state() == assets::AssetState::Failed &&
                stopped.error()->code == assets::AssetErrorCode::WorkerPoolStopped,
                "stopped worker pool failure was not reported");

            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<TestImporter>(true);
            assets::AssetPipeline pipeline(workers, importer, 2);
            auto handle = pipeline.request_static_scene("content/shutdown.glb");
            require(importer->wait_for_calls(1), "shutdown test import did not start");
            pipeline.shutdown();
            require(handle.state() == assets::AssetState::Cancelled,
                "shutdown did not cooperatively cancel pending import work");
            require(pipeline.in_flight_count() == 0,
                "shutdown left worker jobs tracked as in flight");
        }

        void asset_pipeline_rejects_invalid_metallic_roughness_image(
            const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<TestImporter>(
                false, false, false, true);
            assets::AssetPipeline pipeline(workers, importer, 2);

            auto invalid =
                pipeline.request_static_scene("content/invalid-material.glb");
            require(pump_until(pipeline, invalid, assets::AssetState::Failed),
                "material with an out-of-range metallic-roughness image was published");
            require(invalid.error() &&
                invalid.error()->code == assets::AssetErrorCode::InvalidAsset &&
                invalid.error()->stage == "validate",
                "metallic-roughness image validation error was not retained");
        }

        void asset_pipeline_rejects_invalid_normal_image(
            const TestOptions&)
        {
            std::ostringstream log_output;
            Logger logger(log_output);
            WorkerPool workers(1, 8, logger);
            auto importer = std::make_shared<TestImporter>(
                false, false, false, false, true);
            assets::AssetPipeline pipeline(workers, importer, 2);

            auto invalid =
                pipeline.request_static_scene("content/invalid-normal.glb");
            require(pump_until(pipeline, invalid, assets::AssetState::Failed),
                "material with a two-channel normal image was published");
            require(invalid.error() &&
                invalid.error()->code == assets::AssetErrorCode::InvalidAsset &&
                invalid.error()->stage == "validate",
                "normal image validation error was not retained");
        }
    }

    void register_asset_pipeline_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "assets", "deduplication-and-publication",
            asset_requests_deduplicate_and_publish_on_owner });
        r_tests.push_back({ "assets", "key-options", asset_keys_include_import_options });
        r_tests.push_back({ "assets", "consumer-cancellation",
            asset_consumer_cancellation_is_independent });
        r_tests.push_back({ "assets", "consumer-reacquisition-race",
            asset_consumer_reacquisition_races_safely_with_cancellation });
        r_tests.push_back({ "assets", "bounded-admission-and-errors",
            asset_pipeline_bounds_admission_and_reports_import_errors });
        r_tests.push_back({ "assets", "worker-stop-and-shutdown",
            asset_pipeline_reports_stopped_workers_and_shuts_down_cooperatively });
        r_tests.push_back({ "assets", "invalid-metallic-roughness-image",
            asset_pipeline_rejects_invalid_metallic_roughness_image });
        r_tests.push_back({ "assets", "invalid-normal-image",
            asset_pipeline_rejects_invalid_normal_image });
    }
}
