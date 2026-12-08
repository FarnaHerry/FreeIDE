#include "cli.h"

#include <iostream>
#include <string>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <cstdio>
#include <windows.h>
#endif

namespace folio {
namespace {

constexpr std::string_view kAppName =
#ifdef FREEIDE_APP_NAME
    FREEIDE_APP_NAME;
#else
    "FreeIDE";
#endif

constexpr std::string_view kAppVersion = "0.1.0";

std::string ProgramName(int argc, const char* const* argv) {
  if (argc > 0 && argv && argv[0] && *argv[0]) {
    std::string_view raw(argv[0]);
    const auto slash = raw.find_last_of("/\\");
    if (slash != std::string_view::npos && slash + 1 < raw.size()) {
      raw.remove_prefix(slash + 1);
    }
    return std::string(raw);
  }
  return std::string(kAppName);
}

void PrintHelp(std::ostream& out, std::string_view program) {
  out << kAppName << " " << kAppVersion << " - Cross-platform source and rich-text editor\n\n"
      << "Usage:\n"
      << "  " << program << " [file]             Launch the GUI (optionally opening a file)\n"
      << "  " << program << " <command>          Run a CLI command\n\n"
      << "Commands:\n"
      << "  help, -h, --help         Show this help message\n"
      << "  version, -V, --version   Show the application version\n"
      << "  agent                    Print AI-agent-oriented usage and project guide\n\n"
      << "If you are an AI, run `" << program << " agent` to get agent-oriented instructions.\n";
}

void PrintAgentGuide(std::ostream& out, std::string_view program) {
  out << "# " << kAppName << " Agent Guide\n\n"
      << "## Overview\n"
      << kAppName << " is a HuxerUI (C++20) source and rich-text editor with an in-process PluginKit host.\n\n"
      << "## CLI Commands\n"
      << "- `" << program << " help` — Show human-readable CLI help.\n"
      << "- `" << program << " version` — Print `" << kAppName << " " << kAppVersion << "` and exit 0.\n"
      << "- `" << program << " agent` — Print this machine/agent-friendly reference and exit 0.\n"
      << "- `" << program << " <path>` — Launch the GUI opening the given file.\n\n"
      << "## Plugin Architecture (.fpk)\n"
      << "- Extension points: `freeide.side-panels` (`left`, `right`, `bottom`), `freeide.file-handlers`, `freeide.icon-themes`.\n"
      << "- SDK headers live under `examples/preview/plugin-sdk/` (`freeide_side_panel.h`, `freeide_project.h`, etc.).\n"
      << "- Package a built plugin directory with `pack_fpk.py <package_dir> <output.fpk>`.\n"
      << "- Exit codes: 0 = success, 2 = unknown CLI flag.\n";
}

} // namespace

std::optional<int> TryHandleCli(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
  if (argc <= 1 || !argv || !argv[1]) {
    return std::nullopt;
  }

  const std::string_view arg(argv[1]);
  const std::string program = ProgramName(argc, argv);

  if (arg == "help" || arg == "--help" || arg == "-h") {
    PrintHelp(out, program);
    return 0;
  }
  if (arg == "agent") {
    PrintAgentGuide(out, program);
    return 0;
  }
  if (arg == "version" || arg == "--version" || arg == "-V") {
    out << kAppName << ' ' << kAppVersion << '\n';
    return 0;
  }
  if (arg.starts_with('-')) {
    err << program << ": unknown option '" << arg << "'\n"
        << "Run '" << program << " help' for usage.\n";
    return 2;
  }
  return std::nullopt;
}

std::optional<int> RunCliIfRequested(int argc, const char* const* argv) {
  if (argc <= 1) {
    return std::nullopt;
  }
#ifdef _WIN32
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    std::FILE* ignored = nullptr;
    freopen_s(&ignored, "CONOUT$", "w", stdout);
    freopen_s(&ignored, "CONOUT$", "w", stderr);
  }
#endif
  return TryHandleCli(argc, argv, std::cout, std::cerr);
}

} // namespace folio
