#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace freeide::terminal {

/// Strips ANSI/VT escape sequences and normalizes CRLF / CR line overwrites.
std::string StripAnsiSequences(std::string_view input);

struct TerminalSnapshot {
  std::uint64_t sequence = 0;
  std::string output;
  std::string working_directory;
  bool running = false;
  int exit_code = 0;
};

/// Cross-platform persistent shell session backed by OS pipes.
class TerminalSession {
public:
  static constexpr std::size_t kDefaultMaxOutputBytes = 256 * 1024;

  explicit TerminalSession(std::size_t max_output_bytes = kDefaultMaxOutputBytes);
  ~TerminalSession();

  TerminalSession(const TerminalSession&) = delete;
  TerminalSession& operator=(const TerminalSession&) = delete;

  /// Starts or restarts the shell in `working_directory` (falls back to user home if empty).
  bool Start(std::string working_directory = {});

  /// Stops the running shell process and joins the reader thread.
  void Stop();

  /// Sends a command line (appends newline if missing) to the shell stdin.
  bool WriteCommand(std::string_view command);

  /// Sends an interrupt signal (SIGINT on POSIX, CTRL_BREAK_EVENT on Windows).
  bool Interrupt();

  /// Clears the buffered terminal output while keeping the active shell running.
  void ClearOutput();

  /// Appends a local status/diagnostic line to the terminal buffer.
  void AppendSystemLine(std::string_view line);

  /// Returns the current output snapshot.
  TerminalSnapshot Snapshot() const;

  /// Waits up to `timeout` for `sequence` to advance beyond `known_sequence` or session exit.
  TerminalSnapshot WaitForUpdate(std::uint64_t known_sequence, std::chrono::milliseconds timeout) const;

private:
  void AppendRawOutput(std::string_view chunk);
  void ReaderLoop();
  void CloseHandlesLocked();

  std::size_t max_output_bytes_;

  mutable std::mutex mutex_;
  mutable std::condition_variable cv_;
  std::uint64_t sequence_ = 0;
  std::string output_;
  std::string working_directory_;
  bool running_ = false;
  bool stopping_ = false;
  int exit_code_ = 0;

#ifdef _WIN32
  void* process_handle_ = nullptr;
  void* stdin_write_ = nullptr;
  void* stdout_read_ = nullptr;
  unsigned long process_id_ = 0;
#else
  int pid_ = -1;
  int stdin_fd_ = -1;
  int stdout_fd_ = -1;
#endif

  std::thread reader_thread_;
};

} // namespace freeide::terminal
