#include "application.hpp"
#include "core/build_info.hpp"
#include "core/logger.hpp"

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace
{
bool parse_unsigned(std::string_view text, std::uint32_t& value)
{
    if (text.empty())
    {
        return false;
    }
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parse_endpoint(std::string_view endpoint, std::string& host, std::uint16_t& port)
{
    std::string_view host_part;
    std::string_view port_part;
    if (!endpoint.empty() && endpoint.front() == '[')
    {
        const std::size_t closing_bracket = endpoint.find(']');
        if (closing_bracket == std::string_view::npos || closing_bracket + 1 >= endpoint.size() ||
            endpoint[closing_bracket + 1] != ':')
        {
            return false;
        }
        host_part = endpoint.substr(1, closing_bracket - 1);
        port_part = endpoint.substr(closing_bracket + 2);
    }
    else
    {
        const std::size_t separator = endpoint.rfind(':');
        if (separator == std::string_view::npos)
        {
            return false;
        }
        host_part = endpoint.substr(0, separator);
        port_part = endpoint.substr(separator + 1);
    }
    std::uint32_t numeric_port = 0;
    if (host_part.empty() || !parse_unsigned(port_part, numeric_port) || numeric_port == 0 ||
        numeric_port > 65535)
    {
        return false;
    }
    host.assign(host_part);
    port = static_cast<std::uint16_t>(numeric_port);
    return true;
}

void print_usage(const char* executable)
{
    SPDLOG_INFO("Usage: {} [--connect <host:port> --name <player>] "
                "[--sim-latency-ms <n>] [--sim-loss-percent <n>] "
                "[--present-mode fifo|mailbox|immediate] [--no-validation] [--unfocused-fps <n>]",
                executable);
}

void print_help(const char* executable)
{
    std::cout
        << "Deadblizz Engine " << db::core::BUILD_VERSION << '\n'
        << "Usage: " << executable << " [options]\n"
        << "Options:\n"
        << "  --connect <host:port>          Connect to a server (IPv6: [host]:port)\n"
        << "  --name <player>                Set the network player name (requires --connect)\n"
        << "  --sim-latency-ms <n>           Simulated network latency in milliseconds\n"
        << "  --sim-loss-percent <0..100>    Simulated packet loss percentage\n"
        << "  --present-mode <mode>          fifo, mailbox, or immediate (default: fifo)\n"
        << "  --no-validation                Disable Vulkan validation layers\n"
        << "  --unfocused-fps <n>            Unfocused render cap, 0 disables it (default: 30)\n"
        << "  --help, -h                     Show this help and exit\n";
}
} // namespace

int main(int argc, char** argv)
{
    db::core::initialize_logger();
    SPDLOG_INFO("Deadblizz Engine version {}", db::core::BUILD_VERSION);
    std::optional<db::NetworkConnectionOptions> network;
    db::ClientRuntimeOptions runtime;
    std::string endpoint;
    std::string player_name = "Player";
    std::uint32_t simulated_latency_ms = 0;
    std::uint32_t simulated_loss_percent = 0;
    bool name_provided = false;

    for (int index = 1; index < argc; ++index)
    {
        const std::string argument(argv[index]);
        if (argument == "--help" || argument == "-h")
        {
            print_help(argv[0]);
            return EXIT_SUCCESS;
        }
        if (argument == "--no-validation")
        {
            runtime.validation = false;
            continue;
        }
        if (argument == "--connect" || argument == "--name" || argument == "--sim-latency-ms" ||
            argument == "--sim-loss-percent" || argument == "--present-mode" ||
            argument == "--unfocused-fps")
        {
            if (index + 1 >= argc || argv[index + 1][0] == '\0')
            {
                SPDLOG_ERROR("{} requires a value", argument);
                print_usage(argv[0]);
                return EXIT_FAILURE;
            }
            const std::string value(argv[++index]);
            if (argument == "--connect")
            {
                if (!endpoint.empty())
                {
                    SPDLOG_ERROR("--connect may be specified only once");
                    return EXIT_FAILURE;
                }
                endpoint = value;
            }
            else if (argument == "--name")
            {
                player_name = value;
                name_provided = true;
            }
            else if (argument == "--present-mode")
            {
                if (value == "fifo")
                    runtime.present_mode = db::renderer::PresentModeChoice::Fifo;
                else if (value == "mailbox")
                    runtime.present_mode = db::renderer::PresentModeChoice::Mailbox;
                else if (value == "immediate")
                    runtime.present_mode = db::renderer::PresentModeChoice::Immediate;
                else
                {
                    SPDLOG_ERROR("--present-mode must be fifo, mailbox, or immediate");
                    return EXIT_FAILURE;
                }
            }
            else
            {
                std::uint32_t numeric_value = 0;
                if (!parse_unsigned(value, numeric_value))
                {
                    SPDLOG_ERROR("{} requires an unsigned integer", argument);
                    return EXIT_FAILURE;
                }
                if (argument == "--unfocused-fps")
                {
                    if (numeric_value > 1000)
                    {
                        SPDLOG_ERROR("--unfocused-fps must be in [0, 1000]");
                        return EXIT_FAILURE;
                    }
                    runtime.unfocused_fps = numeric_value;
                }
                else if (argument == "--sim-latency-ms")
                {
                    if (numeric_value > 10000)
                    {
                        SPDLOG_ERROR("--sim-latency-ms must not exceed 10000");
                        return EXIT_FAILURE;
                    }
                    simulated_latency_ms = numeric_value;
                }
                else
                {
                    if (numeric_value > 100)
                    {
                        SPDLOG_ERROR("--sim-loss-percent must be in [0, 100]");
                        return EXIT_FAILURE;
                    }
                    simulated_loss_percent = numeric_value;
                }
            }
        }
        else
        {
            SPDLOG_ERROR("Unknown client argument: {}", argument);
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (!endpoint.empty())
    {
        db::NetworkConnectionOptions options;
        if (!parse_endpoint(endpoint, options.host, options.port))
        {
            SPDLOG_ERROR("--connect expects host:port or [IPv6]:port");
            return EXIT_FAILURE;
        }
        if (player_name.empty())
        {
            SPDLOG_ERROR("--name must not be empty");
            return EXIT_FAILURE;
        }
        options.player_name = std::move(player_name);
        options.simulated_latency_ms = simulated_latency_ms;
        options.simulated_loss_percent = static_cast<std::uint8_t>(simulated_loss_percent);
        network = std::move(options);
    }
    else if (name_provided || simulated_latency_ms != 0 || simulated_loss_percent != 0)
    {
        SPDLOG_ERROR("--name and network simulation options require --connect");
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    db::Application application;
    if (!application.init(std::move(network), runtime))
    {
        return EXIT_FAILURE;
    }

    application.run();
    application.shutdown();
    return EXIT_SUCCESS;
}
