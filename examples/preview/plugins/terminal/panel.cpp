#include "terminal_session.h"

#include <freeide_project.h>
#include <freeide_side_panel.h>
#include <huxerui/huxerui.h>
#include <huxerui/pluginkit/plugin.h>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Use the FreeIDE plugin SDK for the same platform and build configuration");

namespace {

using namespace huxerui;
using freeide::plugins::ProjectContext;
using freeide::terminal::TerminalSession;
using freeide::terminal::TerminalSnapshot;

struct Labels {
  bool chinese;
  const char* operator()(const char* english, const char* zh) const { return chinese ? zh : english; }
};

std::string ProjectWorkingDirectory(const ProjectContext& project) {
  if (project.local_directory) {
    return project.local_directory->Path();
  }
  return {};
}

Task<void> PollTerminalOutput(std::shared_ptr<TerminalSession> session,
                              State<TerminalSnapshot> snapshot_state,
                              ScrollController scroll) {
  std::uint64_t known = snapshot_state.Get().sequence;
  while (true) {
    auto next = co_await RunWorker([session, known] {
      return session->WaitForUpdate(known, std::chrono::milliseconds(150));
    });
    if (next.sequence != known) {
      known = next.sequence;
      snapshot_state = std::move(next);
      scroll.ScrollTo(scroll.Metrics().maximum_offset);
    } else if (!next.running) {
      snapshot_state = std::move(next);
      break;
    }
  }
}

View ActiveTerminalView(ProjectContext project) {
  const auto& theme = UseTheme();
  const Labels labels{UseEnvironment<Locale>().LanguageTag().starts_with("zh")};
  const auto tasks = UseTaskScope();
  const auto scroll = UseScrollController();
  const auto session = UseState(std::make_shared<TerminalSession>()).Get();
  const auto snapshot_state = UseState(TerminalSnapshot{});
  const auto command_input = UseState(TextEditingValue{});

  const auto start_session = [session, snapshot_state, scroll, tasks, project, labels] {
    const std::string cwd = ProjectWorkingDirectory(project);
    if (!session->Start(cwd)) {
      session->AppendSystemLine(labels("Failed to start shell session.", "无法启动终端进程。"));
      snapshot_state = session->Snapshot();
      return;
    }
    const auto initial = session->Snapshot();
    snapshot_state = initial;
    tasks.Launch(PollTerminalOutput(session, snapshot_state, scroll));
  };

  Lifecycle(start_session, project.id);

  const auto run_command = [session, snapshot_state, command_input, start_session] {
    const std::string cmd = command_input.Get().text;
    if (cmd.empty()) return;
    if (!session->Snapshot().running) {
      start_session();
    }
    session->WriteCommand(cmd);
    command_input = TextEditingValue{};
    snapshot_state = session->Snapshot();
  };

  const auto snap = snapshot_state.Get();
  const std::string cwd_display = snap.working_directory.empty()
      ? (project.name.empty() ? labels("Default shell", "默认终端") : project.name)
      : snap.working_directory;
  const std::string status_text = snap.running
      ? labels("Running", "运行中")
      : (labels("Exited (", "已退出 (") + std::to_string(snap.exit_code) + ")");

  auto toolbar = Flow{
      Button(labels("Clear", "清空")).OnClick([session, snapshot_state] {
        session->ClearOutput();
        snapshot_state = session->Snapshot();
      }),
      Button(labels("Ctrl+C", "中断")).OnClick([session, labels] {
        if (!session->Interrupt()) {
          session->AppendSystemLine(labels("^C (no active process)", "^C（无运行中进程）"));
        }
      }).With(Enabled(snap.running)),
      Button(labels("Restart", "重启")).OnClick(start_session),
  }.With(Spacing(6.0F));

  auto header = Column{
      std::move(toolbar),
      Row{
          Text(cwd_display, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis)
              .With(Grow(), Foreground(theme.colors.on_surface_variant), Tooltip(cwd_display)),
          Text(status_text, TextRole::Label)
              .With(Foreground(snap.running ? theme.colors.primary : theme.colors.error)),
      }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center)),
  }.With(Padding(8.0F), Spacing(6.0F), CrossAlign(CrossAxisAlignment::Stretch));

  const std::string output_text = snap.output.empty()
      ? std::string(labels("Type a command below and press Enter.", "在下方输入命令并按回车执行。"))
      : snap.output;

  auto output_view = ScrollView(
      Text(output_text)
          .Style(TextStyle{Font::Monospace(12.5F),
                           snap.output.empty() ? theme.colors.on_surface_variant : theme.colors.on_surface})
          .With(Padding(8.0F))
  ).Controller(scroll).With(Grow(), ScrollBar(), Background(theme.colors.surface));

  auto input_bar = Row{
      TextField(command_input)
          .Placeholder(labels("Enter command...", "输入命令..."))
          .OnChanged([command_input](const TextEditingValue& value) mutable { command_input = value; })
          .OnSubmitted(run_command)
          .With(Grow()),
      Button(labels("Run", "运行")).OnClick(run_command),
  }.With(Padding(8.0F), Spacing(6.0F), CrossAlign(CrossAxisAlignment::Center));

  return Column{
      std::move(header),
      Divider(),
      std::move(output_view),
      Divider(),
      std::move(input_bar),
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
