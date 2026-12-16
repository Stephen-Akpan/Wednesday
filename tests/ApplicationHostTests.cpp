#include "TestAssertions.hpp"
#include "TestRunner.hpp"

#include "wednesday/application/ApplicationHost.hpp"

#include "wednesday/scene/RenderNodes.hpp"
#include "wednesday/scene/World.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Wesd::tests
{
    namespace
    {
        class HostProject final : public Project
        {
        public:
            HostProject(
                std::size_t& r_initializations,
                std::size_t& r_processes,
                std::size_t& r_finalizations,
                bool p_fail_during_process = false)
                : Project(make_config()),
                  m_initializations(r_initializations),
                  m_processes(r_processes),
                  m_finalizations(r_finalizations),
                  m_fail_during_process(p_fail_during_process)
            {
            }

            void initialise() override
            {
                Project::initialise();
                ++m_initializations;
            }

            bool process(float p_delta) override
            {
                if (!Project::process(p_delta))
                    return false;
                ++m_processes;
                if (m_fail_during_process)
                    throw std::runtime_error("project process failure");
                return is_running();
            }

            void finalise() override
            {
                Project::finalise();
                ++m_finalizations;
            }

        private:
            static ProjectConfig make_config()
            {
                ProjectConfig config;
                config.title = "HostProject";
                config.window_width = 640;
                config.window_height = 480;
                return config;
            }

            std::size_t& m_initializations;
            std::size_t& m_processes;
            std::size_t& m_finalizations;
            bool m_fail_during_process;
        };

        class TracingNode final : public scene::Node
        {
        public:
            TracingNode(std::string p_name, std::vector<std::string>& r_events)
                : Node(std::move(p_name)), m_events(r_events)
            {
            }

            std::function<void()> process_callback;

        protected:
            void on_enter_tree() override
            {
                m_events.push_back(name() + ":enter");
            }

            void on_process(float) override
            {
                m_events.push_back(name() + ":process:start");
                if (process_callback)
                    process_callback();
                m_events.push_back(name() + ":process:end");
            }

            void on_exit_tree() override
            {
                m_events.push_back(name() + ":exit");
            }

        private:
            std::vector<std::string>& m_events;
        };

        class SceneChangeProject final : public Project
        {
        public:
            SceneChangeProject(
                const std::filesystem::path& p_project_path,
                const std::filesystem::path& p_scene_path,
                std::vector<std::string>& r_events)
                : Project(make_config(p_project_path)),
                  m_events(r_events),
                  m_scene_path(p_scene_path)
            {
                auto world = std::make_unique<scene::World>();
                auto node = std::make_unique<TracingNode>("old", m_events);
                node->process_callback = [this]()
                {
                    m_events.push_back("callback:start");
                    request_scene_change(m_scene_path);
                    m_events.push_back("callback:end");
                };
                world->add_child(world->root(), std::move(node));
                set_initial_world(std::move(world));
            }

            bool process(float p_delta) override
            {
                m_events.push_back("project:process");
                return Project::process(p_delta);
            }

        private:
            static ProjectConfig make_config(
                const std::filesystem::path& p_project_path)
            {
                ProjectConfig config;
                config.project_path = p_project_path;
                return config;
            }

            std::vector<std::string>& m_events;
            std::filesystem::path m_scene_path;
        };

        class FrameHookProject final : public Project
        {
        public:
            explicit FrameHookProject(std::vector<std::string>& r_events)
                : Project(ProjectConfig{}), m_events(r_events)
            {
                auto world = std::make_unique<scene::World>();
                world->add_child(
                    world->root(),
                    std::make_unique<TracingNode>("node", m_events));
                set_initial_world(std::move(world));
            }

            bool begin_frame(float p_delta) override
            {
                m_events.push_back("begin");
                return Project::begin_frame(p_delta);
            }

            bool process(float p_delta) override
            {
                m_events.push_back("process");
                return Project::process(p_delta);
            }

            bool physics_process(float p_fixed_delta) override
            {
                m_events.push_back("physics");
                return Project::physics_process(p_fixed_delta);
            }

            bool end_frame(float p_delta) override
            {
                m_events.push_back("end");
                return Project::end_frame(p_delta);
            }

        private:
            std::vector<std::string>& m_events;
        };

        class RenderHostProject final : public Project
        {
        public:
            explicit RenderHostProject(std::vector<std::string>& r_events)
                : Project(make_config()), m_events(r_events)
            {
                auto world = std::make_unique<scene::World>();
                world->add_child(
                    world->root(),
                    std::make_unique<TracingNode>("render-node", m_events));
                auto camera = std::make_unique<scene::CameraNode>("camera");
                camera->set_perspective(1.0f, 0.1f, 100.0f);
                world->add_child(world->root(), std::move(camera));
                set_initial_world(std::move(world));
            }

            void initialise() override
            {
                Project::initialise();
                m_events.push_back("project:init");
            }

            bool process(float p_delta) override
            {
                m_events.push_back("project:process");
                scene::World& world = scene_host().active_world();
                if (m_process_count++ == 0)
                {
                    world.add_child(
                        world.root(),
                        std::make_unique<scene::Node>("structural-change"));
                }
                else
                {
                    auto replacement = std::make_unique<scene::World>();
                    auto camera =
                        std::make_unique<scene::CameraNode>("replacement-camera");
                    camera->set_perspective(1.0f, 0.1f, 100.0f);
                    replacement->add_child(
                        replacement->root(), std::move(camera));
                    scene_host().request_replace(std::move(replacement));
                }
                return Project::process(p_delta);
            }

            bool end_frame(float p_delta) override
            {
                m_events.push_back("project:end");
                return Project::end_frame(p_delta);
            }

        private:
            static ProjectConfig make_config()
            {
                ProjectConfig config;
                config.display_enabled = true;
                config.rendering_enabled = true;
                return config;
            }

            std::vector<std::string>& m_events;
            std::size_t m_process_count = 0;
        };

        struct RenderSessionObservation
        {
            scene::SceneEpoch initial_epoch;
            std::vector<scene::SceneEpoch> frame_epochs;
            bool camera_present_at_initialization = false;
            bool camera_present_at_frame = false;
        };

        class TracingRenderSession final : public RenderSession
        {
        public:
            TracingRenderSession(
                std::vector<std::string>& r_events,
                RenderSessionObservation& r_observation)
                : m_events(r_events), m_observation(r_observation)
            {
            }

            ApplicationServiceResult initialize(
                const rendering::RenderFrameSnapshot& p_snapshot,
                const platform::NativeWindowHandle&,
                std::uint32_t,
                std::uint32_t,
                scene::SceneEpoch p_scene_epoch) override
            {
                m_events.push_back("renderer:init");
                m_observation.initial_epoch = p_scene_epoch;
                m_observation.camera_present_at_initialization =
                    p_snapshot.active_camera().has_value();
                return { true, 0, {} };
            }

            ApplicationServiceResult render_frame(
                const rendering::RenderFrameSnapshot& p_snapshot,
                std::uint32_t,
                std::uint32_t,
                scene::SceneEpoch p_scene_epoch) override
            {
                m_events.push_back("renderer:frame");
                m_observation.camera_present_at_frame =
                    p_snapshot.active_camera().has_value();
                m_observation.frame_epochs.push_back(p_scene_epoch);
                return { true, 0, {} };
            }

            ApplicationServiceResult shutdown() override
            {
                m_events.push_back("renderer:shutdown");
                return { true, 0, {} };
            }

        private:
            std::vector<std::string>& m_events;
            RenderSessionObservation& m_observation;
        };

        class QueuedDisplay final : public DisplayManager
        {
        public:
            explicit QueuedDisplay(InputBus& r_input) : m_input(r_input) {}

            void poll_events() override
            {
                if (!m_event_sent)
                {
                    m_input.post(KeyInputEvent{KeyCode::A, InputAction::Press, false});
                    m_event_sent = true;
                }
            }
            bool should_close() const override { return false; }
            void request_close() override {}
            platform::NativeWindowHandle native_window_handle() const override
            {
                return {};
            }
            void framebuffer_size(int& r_width, int& r_height) const override
            {
                r_width = 640;
                r_height = 480;
            }
            void set_size(std::uint32_t, std::uint32_t) override {}
            void wait_events(double) override {}
            void set_cursor_captured(bool) override {}

        private:
            InputBus& m_input;
            bool m_event_sent = false;
        };

        class DisplayProject final : public Project
        {
        public:
            explicit DisplayProject(bool& r_observed_input)
                : Project(make_config()),
                  m_observed_input(r_observed_input)
            {
            }

            bool begin_frame(float p_delta) override
            {
                int width = 0;
                int height = 0;
                display().framebuffer_size(width, height);
                m_observed_input = width == 640 && height == 480 &&
                    input().was_key_pressed(KeyCode::A);
                return Project::begin_frame(p_delta);
            }

        private:
            static ProjectConfig make_config()
            {
                ProjectConfig config;
                config.display_enabled = true;
                return config;
            }

            bool& m_observed_input;
        };

        void application_host_runs_bounded_project_lifecycle(const TestOptions&)
        {
            std::size_t initializations = 0;
            std::size_t processes = 0;
            std::size_t finalizations = 0;
            std::ostringstream log_output;
            ApplicationHost host(
                { { 1, 8 }, 3 },
                log_output);

            const int result = host.run(
                [&initializations, &processes, &finalizations](ProjectContext&)
                {
                    return std::make_unique<HostProject>(
                        initializations, processes, finalizations);
                });

            require(result == 0, "bounded application host run failed");
            require(initializations == 1 && processes == 3 && finalizations == 1,
                "application host did not execute the exact project lifecycle");
            require(host.engine().is_shutdown(),
                "application host did not shut down its engine context");
        }

        void application_host_owns_opt_in_display_and_dispatches_input(
            const TestOptions&)
        {
            bool observed_input = false;
            std::ostringstream log_output;
            ApplicationHost host(
                {{1, 8}, 1,
                 [](const ProjectConfig&, InputBus& r_input, std::string&)
                 {
                     return std::make_unique<QueuedDisplay>(r_input);
                 }},
                log_output);
            host.run(
                [&observed_input](ProjectContext&)
                {
                    return std::make_unique<DisplayProject>(observed_input);
                });
            require(observed_input,
                    "ApplicationHost did not poll its display and dispatch input before project hooks");
        }

        void application_host_orders_frame_hooks_around_scene_processing(
            const TestOptions&)
        {
            std::vector<std::string> events;
            std::ostringstream log_output;
            ApplicationHostOptions options;
            options.engine = { 1, 8 };
            options.frame_limit = 1;
            options.physics_fixed_step = 1.0e-9f;
            options.max_physics_steps = 1;
            ApplicationHost host(std::move(options), log_output);
            host.run(
                [&events](ProjectContext&)
                {
                    return std::make_unique<FrameHookProject>(events);
                });

            const auto begin = std::find(events.begin(), events.end(), "begin");
            const auto process = std::find(events.begin(), events.end(), "process");
            const auto physics = std::find(events.begin(), events.end(), "physics");
            const auto node_process =
                std::find(events.begin(), events.end(), "node:process:start");
            const auto end = std::find(events.begin(), events.end(), "end");
            require(begin < process && process < physics &&
                    physics < node_process && node_process < end,
                "application host did not order frame, physics, scene, and end hooks");
        }

        void application_host_owns_render_session_and_tracks_scene_epoch(
            const TestOptions&)
        {
            std::vector<std::string> events;
            RenderSessionObservation observation;
            std::ostringstream log_output;
            ApplicationHostOptions options;
            options.engine = { 1, 8 };
            options.frame_limit = 2;
            options.display_manager_factory =
                [](const ProjectConfig&, InputBus& r_input, std::string&)
                {
                    return std::make_unique<QueuedDisplay>(r_input);
                };
            options.render_session_factory =
                [&events, &observation](const ProjectConfig&, std::string&)
                {
                    return std::make_unique<TracingRenderSession>(
                        events, observation);
                };
            ApplicationHost host(std::move(options), log_output);
            host.run(
                [&events](ProjectContext&)
                {
                    return std::make_unique<RenderHostProject>(events);
                });

            const auto project_init =
                std::find(events.begin(), events.end(), "project:init");
            const auto render_init =
                std::find(events.begin(), events.end(), "renderer:init");
            const auto project_process =
                std::find(events.begin(), events.end(), "project:process");
            const auto node_process =
                std::find(events.begin(), events.end(), "render-node:process:start");
            const auto project_end =
                std::find(events.begin(), events.end(), "project:end");
            const auto render_frame =
                std::find(events.begin(), events.end(), "renderer:frame");
            const auto render_shutdown =
                std::find(events.begin(), events.end(), "renderer:shutdown");
            require(project_init < render_init && render_init < project_process &&
                    project_process < node_process && node_process < project_end &&
                    project_end < render_frame && render_frame < render_shutdown,
                "application host did not own renderer session ordering");
            require(observation.camera_present_at_initialization &&
                    observation.camera_present_at_frame,
                "application host did not extract active-world snapshots");
            require(observation.frame_epochs.size() == 2 &&
                    observation.frame_epochs.front().structure_revision >
                        observation.initial_epoch.structure_revision,
                "application host did not report structural scene changes");
            require(observation.frame_epochs.back().generation >
                    observation.initial_epoch.generation,
                "application host did not report a safe-point scene replacement");
        }

        void application_host_finalizes_after_project_failure(const TestOptions&)
        {
            std::size_t initializations = 0;
            std::size_t processes = 0;
            std::size_t finalizations = 0;
            std::ostringstream log_output;
            ApplicationHost host(
                { { 1, 8 }, 1 },
                log_output);

            bool failure_reported = false;
            try
            {
                host.run(
                    [&initializations, &processes, &finalizations](ProjectContext&)
                    {
                        return std::make_unique<HostProject>(
                            initializations, processes, finalizations, true);
                    });
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }

            require(failure_reported, "application host hid project process failure");
            require(initializations == 1 && processes == 1 && finalizations == 1,
                "application host did not finalize a failed project");
            require(host.engine().is_shutdown(),
                "application host did not shut down after project failure");
        }

        void application_host_rejects_missing_factory(const TestOptions&)
        {
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            bool rejected = false;
            try
            {
                host.run({});
            }
            catch (const std::invalid_argument&)
            {
                rejected = true;
            }
            require(rejected, "application host accepted a missing project factory");
            require(host.engine().is_shutdown(),
                "application host did not shut down after invalid factory");
        }

        void application_host_finalizes_engine_after_factory_failure(const TestOptions&)
        {
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            bool failure_reported = false;
            try
            {
                host.run([](ProjectContext&) -> std::unique_ptr<Project>
                {
                    throw std::runtime_error("factory failure");
                });
            }
            catch (const std::runtime_error&)
            {
                failure_reported = true;
            }
            require(failure_reported, "application host hid project factory failure");
            require(host.engine().is_shutdown(),
                "application host did not shut down after factory failure");
        }

        void application_host_loads_project_configuration(const TestOptions&)
        {
            std::size_t initializations = 0;
            std::size_t processes = 0;
            std::size_t finalizations = 0;
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            const std::filesystem::path project_path =
                std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                "tests" / "fixtures" / "minimal.wproj.json";
            bool context_checked = false;

            const int result = host.run(
                project_path,
                [&context_checked, &initializations, &processes, &finalizations](
                    ProjectContext& p_context)
                {
                    require(p_context.project != nullptr &&
                            p_context.project_path != nullptr &&
                            p_context.scene_path != nullptr &&
                            p_context.asset_root != nullptr,
                        "application host did not provide project context");
                    require(p_context.project->name == "Minimal Project" &&
                            p_context.project->window_width == 1280 &&
                            p_context.project->window_height == 720 &&
                            p_context.project->renderer_backend == "d3d12" &&
                            p_context.project->renderer_vsync == true,
                        "application host exposed incorrect project settings");
                    require(p_context.project_config.title == "Minimal Project" &&
                            p_context.project_config.window_width == 1280 &&
                            p_context.project_config.window_height == 720 &&
                            p_context.project_config.scene_path.filename() ==
                                "minimal.wscene.json" &&
                            p_context.project_config.asset_root.filename() == "assets",
                        "application host did not build project configuration");
                    require(p_context.scene_path->filename() == "minimal.wscene.json" &&
                            p_context.asset_root->filename() == "assets",
                        "application host did not resolve project-relative paths");
                    context_checked = true;
                    return std::make_unique<HostProject>(
                        initializations, processes, finalizations);
                });

            require(result == 0 && context_checked,
                "application host did not run a manifest-backed project");
            require(initializations == 1 && processes == 1 && finalizations == 1,
                "manifest-backed project lifecycle was incorrect");
        }

        void application_host_rejects_invalid_project_before_factory(
            const TestOptions&)
        {
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            const std::filesystem::path project_path =
                std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                "tests" / "fixtures" / "invalid.wproj.json";
            bool factory_called = false;
            bool rejected = false;
            try
            {
                host.run(
                    project_path,
                    [&factory_called](ProjectContext&) -> std::unique_ptr<Project>
                    {
                        factory_called = true;
                        return {};
                    });
            }
            catch (const std::runtime_error&)
            {
                rejected = true;
            }
            require(rejected && !factory_called,
                "invalid project manifest reached the client factory");
            require(host.engine().is_shutdown(),
                "application host did not shut down after manifest failure");
        }

        void project_scene_change_is_deferred_until_node_callback_returns(
            const TestOptions&)
        {
            std::vector<std::string> events;
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            const std::filesystem::path project_path =
                std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                "tests" / "fixtures" / "minimal.wproj.json";

            const int result = host.run(
                [&project_path, &events](ProjectContext&)
                {
                    return std::make_unique<SceneChangeProject>(
                        project_path, "minimal.wscene.json", events);
                });

            require(result == 0, "project scene transition failed");
            require(events == std::vector<std::string>({
                "old:enter",
                "project:process",
                "old:process:start",
                "callback:start",
                "callback:end",
                "old:process:end",
                "old:exit"
            }), "scene change interrupted the active node callback");
        }

        void project_scene_change_reports_invalid_paths_and_load_failures(
            const TestOptions&)
        {
            const std::filesystem::path project_path =
                std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                "tests" / "fixtures" / "minimal.wproj.json";

            const auto expect_scene_change_failure =
                [&project_path](const std::filesystem::path& p_scene_path,
                    bool p_expect_invalid_argument)
            {
                std::vector<std::string> events;
                std::ostringstream log_output;
                ApplicationHost host({ { 1, 8 }, 1 }, log_output);
                bool failure_reported = false;
                try
                {
                    host.run(
                        [&project_path, &p_scene_path, &events](ProjectContext&)
                        {
                            return std::make_unique<SceneChangeProject>(
                                project_path, p_scene_path, events);
                        });
                }
                catch (const std::invalid_argument&)
                {
                    failure_reported = p_expect_invalid_argument;
                }
                catch (const std::runtime_error&)
                {
                    failure_reported = !p_expect_invalid_argument;
                }

                require(failure_reported,
                    "scene-change failure was not surfaced with the expected error");
                require(!events.empty() && events.back() == "old:exit",
                    "project failure did not exit the active world");
                require(host.engine().is_shutdown(),
                    "project failure did not shut down the engine");
            };

            expect_scene_change_failure(
                std::filesystem::path("..") / "outside.wscene.json", true);
            expect_scene_change_failure(
                std::filesystem::path("\\rooted.wscene.json"), true);
            expect_scene_change_failure("missing.wscene.json", false);
        }

        void project_initial_scene_is_loaded_and_entered(const TestOptions&)
        {
            std::ostringstream log_output;
            ApplicationHost host({ { 1, 8 }, 1 }, log_output);
            const std::filesystem::path project_path =
                std::filesystem::path(WEDNESDAY_SOURCE_DIR) /
                "tests" / "fixtures" / "minimal.wproj.json";
            bool scene_checked = false;

            const int result = host.run(
                project_path,
                [&scene_checked](ProjectContext& p_context)
                {
                    class CheckingProject final : public Project
                    {
                    public:
                        CheckingProject(ProjectConfig p_config, bool& r_checked)
                            : Project(std::move(p_config)), m_checked(r_checked)
                        {
                        }

                        void initialise() override
                        {
                            Project::initialise();
                            const scene::World& world =
                                scene_host().active_world();
                            const scene::NodeHandle root = world.root();
                            const scene::Node* root_node = world.try_get(root);
                            require(root_node != nullptr &&
                                    root_node->children().size() == 1,
                                "manifest scene was not loaded into the project");
                            require(world.global_position(
                                        root_node->children().front()) ==
                                    math::Vector3{ 1.0f, 2.0f, 3.0f },
                                "manifest scene transform was not preserved");
                            m_checked = true;
                        }

                    private:
                        bool& m_checked;
                    };

                    return std::make_unique<CheckingProject>(
                        p_context.project_config, scene_checked);
                });

            require(result == 0 && scene_checked,
                "project did not enter its configured main scene");
        }
    }

    void register_application_host_tests(std::vector<TestCase>& r_tests)
    {
        r_tests.push_back({ "application", "bounded-lifecycle",
            application_host_runs_bounded_project_lifecycle });
        r_tests.push_back({ "application", "display-input-lifecycle",
            application_host_owns_opt_in_display_and_dispatches_input });
        r_tests.push_back({ "application", "frame-hook-order",
            application_host_orders_frame_hooks_around_scene_processing });
        r_tests.push_back({ "application", "host-render-session",
            application_host_owns_render_session_and_tracks_scene_epoch });
        r_tests.push_back({ "application", "failure-cleanup",
            application_host_finalizes_after_project_failure });
        r_tests.push_back({ "application", "missing-factory",
            application_host_rejects_missing_factory });
        r_tests.push_back({ "application", "factory-failure",
            application_host_finalizes_engine_after_factory_failure });
        r_tests.push_back({ "application", "project-context",
            application_host_loads_project_configuration });
        r_tests.push_back({ "application", "invalid-project",
            application_host_rejects_invalid_project_before_factory });
        r_tests.push_back({ "application", "project-scene-transition",
            project_scene_change_is_deferred_until_node_callback_returns });
        r_tests.push_back({ "application", "project-scene-change-errors",
            project_scene_change_reports_invalid_paths_and_load_failures });
        r_tests.push_back({ "application", "project-initial-scene",
            project_initial_scene_is_loaded_and_entered });
    }
} // namespace Wesd::tests
