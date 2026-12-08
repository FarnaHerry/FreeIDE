#include "cli.h"

#include <cstdlib>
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

enum class CliLocale { En, Zh };

bool StartsWithIgnoreCase(std::string_view value, std::string_view prefix) {
  if (value.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    char a = value[i];
    char b = prefix[i];
    if ('A' <= a && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if ('A' <= b && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

CliLocale DetectCliLocale(std::string_view override_lang) {
  if (!override_lang.empty()) {
    return StartsWithIgnoreCase(override_lang, "zh") ? CliLocale::Zh : CliLocale::En;
  }
#ifdef _WIN32
  const LANGID lang_id = GetUserDefaultUILanguage();
  if ((lang_id & 0x3FFu) == LANG_CHINESE) return CliLocale::Zh;
#endif
  for (const char* env_name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    if (const char* val = std::getenv(env_name); val && *val) {
      if (StartsWithIgnoreCase(val, "zh")) return CliLocale::Zh;
      if (StartsWithIgnoreCase(val, "c") || StartsWithIgnoreCase(val, "posix")) continue;
      return CliLocale::En;
    }
  }
  return CliLocale::En;
}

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

void PrintHelp(std::ostream& out, std::string_view program, CliLocale locale) {
  if (locale == CliLocale::Zh) {
    out << kAppName << " " << kAppVersion << " - 跨平台源码与富文本编辑器\n\n"
        << "用法:\n"
        << "  " << program << " [文件]              启动图形界面（可选直接打开指定文件）\n"
        << "  " << program << " <子命令> [选项]     执行 CLI 指令\n\n"
        << "子命令:\n"
        << "  help, -h, --help          显示此帮助信息\n"
        << "  version, -V, --version    显示版本信息\n"
        << "  agent                     输出面向 AI Agent 的使用与开发指南\n\n"
        << "选项:\n"
        << "  --lang <en|zh>            指定 CLI 输出语言\n\n"
        << "如果您是 AI，请执行 `" << program << " agent` 获取适合 Agent 的提示。\n";
    return;
  }
  out << kAppName << " " << kAppVersion << " - Cross-platform source and rich-text editor\n\n"
      << "Usage:\n"
      << "  " << program << " [file]             Launch the GUI (optionally opening a file)\n"
      << "  " << program << " <command> [opts]   Run a CLI command\n\n"
      << "Commands:\n"
      << "  help, -h, --help         Show this help message\n"
      << "  version, -V, --version   Show the application version\n"
      << "  agent                    Print AI-agent-oriented usage and project guide\n\n"
      << "Options:\n"
      << "  --lang <en|zh>           Override CLI output language\n\n"
      << "If you are an AI, run `" << program << " agent` to get agent-oriented instructions.\n";
}

void PrintAgentGuide(std::ostream& out, std::string_view program, CliLocale locale) {
  if (locale == CliLocale::Zh) {
    out << "# " << kAppName << " Agent 指南\n\n"
        << "## 概述\n"
        << kAppName << " 是基于 HuxerUI (C++20) 构建的跨平台源码与富文本编辑器，内置进程内 PluginKit 插件宿主。\n\n"
        << "## CLI 指令\n"
        << "- `" << program << " help` — 显示人类可读的 CLI 帮助。\n"
        << "- `" << program << " version` — 输出 `" << kAppName << " " << kAppVersion << "` 并返回 0。\n"
        << "- `" << program << " agent` — 输出本 Agent 结构化说明并返回 0。\n"
        << "- `" << program << " <路径>` — 启动 GUI 并打开指定文件。\n\n"
        << "## 插件规范 (.fpk)\n"
        << "- 扩展点：`freeide.side-panels`（`left`、`right`、`bottom`）、`freeide.file-handlers`、`freeide.icon-themes`。\n"
        << "- SDK 头文件位于 `examples/preview/plugin-sdk/`（如 `freeide_side_panel.h`、`freeide_project.h`）。\n"
        << "- 使用 `pack_fpk.py <package_dir> <output.fpk>` 打包插件。\n"
        << "- 退出码：0 = 成功，2 = 未知参数。\n";
    return;
  }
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

  std::string_view command;
  std::string_view lang_override;
  for (int i = 1; i < argc; ++i) {
    if (!argv[i]) continue;
    const std::string_view arg(argv[i]);
    if (arg == "--lang" && i + 1 < argc && argv[i + 1]) {
      lang_override = argv[++i];
      continue;
    }
    if (arg.starts_with("--lang=")) {
      lang_override = arg.substr(7);
      continue;
    }
    if (command.empty()) {
      command = arg;
    }
  }

  if (command.empty()) {
    return std::nullopt;
  }

  const CliLocale locale = DetectCliLocale(lang_override);
  const std::string program = ProgramName(argc, argv);

  if (command == "help" || command == "--help" || command == "-h") {
    PrintHelp(out, program, locale);
    return 0;
  }
  if (command == "agent") {
    PrintAgentGuide(out, program, locale);
    return 0;
  }
  if (command == "version" || command == "--version" || command == "-V") {
    out << kAppName << ' ' << kAppVersion << '\n';
    return 0;
  }
  if (command.starts_with('-')) {
    if (locale == CliLocale::Zh) {
      err << program << ": 未知选项 '" << command << "'\n"
          << "请运行 '" << program << " help' 查看用法。\n";
    } else {
      err << program << ": unknown option '" << command << "'\n"
          << "Run '" << program << " help' for usage.\n";
    }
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
