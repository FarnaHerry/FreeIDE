#include "terminal_session.h"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

using freeide::terminal::StripAnsiSequences;
using freeide::terminal::TerminalSession;

namespace {

bool WaitUntilOutputContains(TerminalSession& session, std::string_view needle,
                             std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  auto snap = session.Snapshot();
  while (std::chrono::steady_clock::now() < deadline) {
    if (snap.output.find(needle) != std::string::npos) {
      return true;
    }
    snap = session.WaitForUpdate(snap.sequence, std::chrono::milliseconds(50));
  }
  return snap.output.find(needle) != std::string::npos;
}

void TestStripAnsiSequences() {
  assert(StripAnsiSequences("\x1b[32mhello\x1b[0m world\r\n") == "hello world\n");
  assert(StripAnsiSequences("\x1b]0;Window Title\x07prompt> ") == "prompt> ");
  assert(StripAnsiSequences("first\rsecond\nnext") == "second\nnext");
  assert(StripAnsiSequences("abc\bd\n") == "abd\n");
}

void TestShellExecutionAndWorkingDirectory() {
  const auto temp_dir = std::filesystem::temp_directory_path();
  TerminalSession session;
  assert(session.Start(temp_dir.string()));
  assert(session.Snapshot().running);

  assert(session.WriteCommand("echo freeide-terminal-ok"));
  assert(WaitUntilOutputContains(session, "freeide-terminal-ok"));

#ifndef _WIN32
  assert(session.WriteCommand("pwd"));
  assert(WaitUntilOutputContains(session, temp_dir.filename().string()));
#endif

  session.ClearOutput();
  assert(session.Snapshot().output.empty());

  session.Stop();
  assert(!session.Snapshot().running);
}

void TestOutputTruncation() {
  TerminalSession session(64);
  assert(session.Start());
  for (int i = 0; i < 10; ++i) {
    session.AppendSystemLine("0123456789abcdef");
  }
  const auto snap = session.Snapshot();
  assert(snap.output.size() <= 64);
  session.Stop();
}

} // namespace

int main() {
  TestStripAnsiSequences();
  TestShellExecutionAndWorkingDirectory();
  TestOutputTruncation();
  std::cout << "terminal_tests passed\n";
  return 0;
}
