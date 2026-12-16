#include "RuntimeProject.hpp"

#include "wednesday/application/ApplicationHost.hpp"
#include "wednesday/platform/GlfwDisplayManager.hpp"
#include "wednesday/rendering/RenderingApplicationSession.hpp"

#include <charconv>
#include <iostream>
#include <memory>
#include <string_view>

namespace
{
    void print_usage()
    {
        std::cout << "Usage: Wednesday Runtime --project <file.wproj> "
                     "[--frames N]\n";
    }
}

int main(int argc, char** argv)
{
    std::filesystem::path project_path;
    std::size_t frame_limit = 0;
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view argument(argv[index]);
        if (argument == "--help")
        {
            print_usage();
            return 0;
        }
        if (argument == "--project" && index + 1 < argc &&
            project_path.empty())
        {
            project_path = argv[++index];
            continue;
        }
        if (argument == "--frames" && index + 1 < argc && frame_limit == 0)
        {
            const char* const begin = argv[++index];
            const char* const end =
                begin + std::char_traits<char>::length(begin);
            const auto conversion = std::from_chars(begin, end, frame_limit);
            if (conversion.ec != std::errc{} || conversion.ptr != end ||
                frame_limit == 0)
            {
                std::cerr << "Frame limit must be a positive integer.\n";
                return 2;
            }
            continue;
        }
        std::cerr << "Invalid or repeated runtime option.\n";
        print_usage();
        return 2;
    }

    if (project_path.empty())
    {
        std::cerr << "A project manifest is required.\n";
        print_usage();
        return 2;
    }

    try
    {
        Wesd::ApplicationHostOptions host_options;
        host_options.engine = {1, 8};
        host_options.frame_limit = frame_limit;
        host_options.display_manager_factory =
            Wesd::platform::create_glfw_display_manager;
        host_options.render_session_factory =
            Wesd::rendering::create_application_render_session;
        Wesd::ApplicationHost host(std::move(host_options), std::cerr);
        host.run(
            project_path,
            [](Wesd::ProjectContext& p_context)
            {
                return create_project(p_context);
            });
        return 0;
    }
    catch (const Wesd::ApplicationHostError& exception)
    {
        std::cerr << "Runtime failed: " << exception.what() << '\n';
        return exception.exit_code();
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Runtime failed: " << exception.what() << '\n';
        return 1;
    }
}
