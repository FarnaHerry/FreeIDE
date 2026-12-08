#include <freeide_project.h>
#include <freeide_side_panel.h>
#include <huxerui/huxerui.h>
#include <huxerui/pluginkit/plugin.h>
#include <huxerui/terminal.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Use the FreeIDE plugin SDK for the same platform and build configuration");

namespace {

using namespace huxerui;
using namespace huxerui::terminal;
using freeide::plugins::ProjectContext;

struct Labels {
  bool chinese;
  const char* operator()(const char* english, const char* zh) const { return chinese ? zh : english; }
};

struct PanelState {
  std::optional<TerminalSession> session;
  std::string error;
  bool loading = false;
};

std::optional<std::filesystem::path> ResolveWorkingDirectory(const ProjectContext& project) {
  std::error_code ec;
  if (project.local_directory) {
    const std::string raw = project.local_directory->Path();
    const std::u8string_view utf8(reinterpret_cast<const char8_t*>(raw.data()), raw.size());
    std::filesystem::path dir(utf8);
    if (std::filesystem::is_directory(dir, ec)) return dir;
  }
#ifdef _WIN32
  if (const char* home = std::getenv("USERPROFILE"); home && *home) {
    std::filesystem::path dir(home);
    if (std::filesystem::is_directory(dir, ec)) return dir;
  }
#else
  if (const char* home = std::getenv("HOME"); home && *home) {
    std::filesystem::path dir(home);
    if (std::filesystem::is_directory(dir, ec)) return dir;
  }
#endif
  return std::nullopt;
}

std::optional<TerminalShellOptions> DefaultShellOptions(std::optional<std::filesystem::path> cwd) {
#ifdef _WIN32
  return TerminalShellOptions{
      .executable = "powershell.exe",
      .arguments = {"-NoLogo", "-NoProfile"},
      .working_directory = std::move(cwd),
  };
#elif defined(__linux__) && !defined(__ANDROID__)
  const char* shell = std::getenv("SHELL");
  return TerminalShellOptions{
      .executable = (shell && *shell) ? shell : "/bin/bash",
      .arguments = {},
      .working_directory = std::move(cwd),
      .environment = {},
  };
#elif defined(__APPLE__) && TARGET_OS_OSX
  const char* shell = std::getenv("SHELL");
  return TerminalShellOptions{
      .executable = (shell && *shell) ? shell : "/bin/zsh",
      .arguments = {},
      .working_directory = std::move(cwd),
      .environment = {},
  };
#else
  (void)cwd;
  return std::nullopt;
#endif
}

TerminalResult<TerminalSession> OpenFallbackCommands(const std::optional<std::filesystem::path>& cwd) {
  return CreateCommandSession({
      .prompt = "freeide \xE2\x9D\xAF ",
      .commands = {
          {.name = "pwd", .help = "Print working directory",
           .handler = [cwd](TerminalCommandContext context) -> Task<int> {
             const std::string line = cwd ? cwd->string() + '\n' : std::string("(no local directory)\n");
             co_return (co_await context.output.WriteAsync(line)).Succeeded() ? 0 : 1;
           }},
          {.name = "ls", .help = "List files in the current directory",
           .handler = [cwd](TerminalCommandContext context) -> Task<int> {
             if (!cwd) {
               co_return (co_await context.output.WriteAsync("(no local directory)\n")).Succeeded() ? 0 : 1;
             }
             std::error_code ec;
             std::string listing;
             for (const auto& entry : std::filesystem::directory_iterator(*cwd, ec)) {
               if (context.stop_token.stop_requested()) co_return 1;
               listing += entry.path().filename().string();
               if (entry.is_directory(ec)) listing += '/';
               listing += '\n';
             }
             if (ec) {
               (void)co_await context.output.WriteAsync(ec.message() + '\n');
               co_return 1;
             }
             co_return (co_await context.output.WriteAsync(std::move(listing))).Succeeded() ? 0 : 1;
           }},
          {.name = "echo", .help = "Print arguments",
           .handler = [](TerminalCommandContext context) -> Task<int> {
             std::string line;
             for (const auto& argument : context.arguments) {
               if (!line.empty()) line += ' ';
               line += argument;
             }
             co_return (co_await context.output.WriteAsync(line + '\n')).Succeeded() ? 0 : 1;
           }},
      },
  });
}

std::string StatusText(const TerminalSnapshot& snapshot, Labels labels) {
  if (snapshot.error) return snapshot.error->message;
  if (snapshot.active_command) {
    return snapshot.active_command->cancelling
        ? labels("Stopping", "正在停止")
        : std::string(labels("Running ", "运行中 ")) + snapshot.active_command->name;
  }
  switch (snapshot.status) {
  case TerminalStatus::Open: return labels("Ready", "就绪");
  case TerminalStatus::Closing: return labels("Closing", "正在关闭");
  case TerminalStatus::Closed: return labels("Closed", "已关闭");
  case TerminalStatus::Failed: return labels("Failed", "失败");
  case TerminalStatus::Exited:
    if (snapshot.exit && snapshot.exit->code) {
      return std::string(labels("Exited (", "已退出 (")) + std::to_string(*snapshot.exit->code) + ")";
    }
    return labels("Disconnected", "已断开");
  }
  return {};
}

View ActiveTerminalView(ProjectContext project) {
  const auto& theme = UseTheme();
  const Labels labels{UseEnvironment<Locale>().LanguageTag().starts_with("zh")};
  const auto tasks = UseTaskScope();
  const auto app_tasks = UseApplicationTaskScope();
  const auto focus = UseViewHandle();
  const auto state = UseState(PanelState{});
  const auto cwd = ResolveWorkingDirectory(project);

  const auto close_existing = [state, app_tasks] {
    if (const auto current = state->session) {
      app_tasks.Launch([current]() -> Task<void> { (void)co_await current->CloseAsync(); });
    }
  };

  const auto start_session = [state, tasks, app_tasks, focus, cwd, close_existing] {
    close_existing();
    state = PanelState{.session = std::nullopt, .error = {}, .loading = true};
    tasks.Launch([state, app_tasks, focus, cwd]() -> Task<void> {
      auto shell = DefaultShellOptions(cwd);
      auto result = shell
          ? co_await OpenShellAsync(std::move(*shell))
          : OpenFallbackCommands(cwd);
      if (result.Succeeded()) {
        state = PanelState{.session = std::move(result).Value(), .error = {}, .loading = false};
        focus.RequestFocus();
      } else {
        state = PanelState{.session = std::nullopt, .error = std::move(result).Error().message, .loading = false};
      }
    });
  };

  Lifecycle([start_session, close_existing] {
    start_session();
    return [close_existing] { close_existing(); };
  }, project.id);

  const auto current = state.Get();

  View body;
  View status_bar;
  if (current.session) {
    const auto snapshot = current.session->Snapshot();
    const bool ended = snapshot.status == TerminalStatus::Exited ||
                       snapshot.status == TerminalStatus::Failed ||
                       snapshot.status == TerminalStatus::Closed;
    const auto size_label = std::to_string(snapshot.size.columns) + " \xC3\x97 " + std::to_string(snapshot.size.rows);
    TerminalStyle terminal_style{
        .font = Font::Monospace(13.0F),
        .line_height_scale = 1.2F,
        .foreground = theme.colors.on_surface,
        .background = theme.colors.surface,
        .cursor = theme.colors.primary,
        .selection = theme.colors.primary_container,
        .ansi = std::nullopt,
    };
    body = Terminal(*current.session, std::move(terminal_style))
        .With(Grow(), focus, Semantics{.identifier = "freeide-terminal"});
    status_bar = Row{
        Text(StatusText(snapshot, labels))
            .Style({Font::System(12.0F), snapshot.error ? theme.colors.error : theme.colors.on_surface_variant})
            .LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow()),
        ended ? View(Button(labels("Revive", "唤醒")).OnClick(start_session)) : View{},
        Text(size_label).Style({Font::Monospace(12.0F), theme.colors.on_surface_variant}),
    }.With(Padding(EdgeInsets::Symmetric(8.0F, 4.0F)), Spacing(8.0F),
           CrossAlign(CrossAxisAlignment::Center), Background(theme.colors.surface_container));
  } else if (current.loading) {
    body = Column{ProgressBar()}.With(Grow(), Padding(12.0F));
  } else if (!current.error.empty()) {
    body = Column{
        Text(current.error).With(Foreground(theme.colors.error)),
        Button(labels("Retry", "重试")).OnClick(start_session),
    }.With(Grow(), Padding(12.0F), Spacing(8.0F), CrossAlign(CrossAxisAlignment::Start));
  } else {
    body = Column{
        Text(labels("Terminal is suspended.", "终端已挂起。")).With(Foreground(theme.colors.on_surface_variant)),
        Button(labels("Start", "启动")).OnClick(start_session),
    }.With(Grow(), Padding(12.0F), Spacing(8.0F), CrossAlign(CrossAxisAlignment::Start));
  }

  return Column{
      std::move(body),
      std::move(status_bar),
  }.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch), ClipChildren());
}

View TerminalPanel() {
  return Scope([]() -> View {
    auto project = UseEnvironment<ProjectContext>();
    const auto key = project.id.empty() ? std::string("__default__") : project.id;
    return Scope(ActiveTerminalView, std::move(project)).Key(key);
  });
}

class TerminalSidePanel final : public freeide::plugins::SidePanel {
public:
  View Content() override { return TerminalPanel(); }
};

constexpr auto factory = huxerui::pluginkit::BindExtension<freeide::plugins::SidePanel, TerminalSidePanel>(
    freeide::plugins::SidePanels);

} // namespace

HPK_EXPORT_PLUGIN(nullptr, nullptr, factory)
