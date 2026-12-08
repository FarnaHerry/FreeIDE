#include "terminal_session.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace freeide::terminal {

namespace {

std::string DefaultWorkingDirectory() {
  std::error_code ec;
#ifdef _WIN32
  if (const char* home = std::getenv("USERPROFILE"); home && *home) {
    if (std::filesystem::is_directory(home, ec)) return home;
  }
#else
  if (const char* home = std::getenv("HOME"); home && *home) {
    if (std::filesystem::is_directory(home, ec)) return home;
  }
#endif
  const auto current = std::filesystem::current_path(ec);
  return ec ? std::string{} : current.string();
}

std::string ResolveWorkingDirectory(std::string_view requested) {
  std::error_code ec;
  if (!requested.empty()) {
    const std::filesystem::path path(requested);
    if (std::filesystem::is_directory(path, ec)) {
      return path.string();
    }
  }
  return DefaultWorkingDirectory();
}

#ifdef _WIN32
std::wstring Utf8ToWide(std::string_view text) {
  if (text.empty()) return {};
  const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring wide(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), needed);
  return wide;
}
#endif

} // namespace

std::string StripAnsiSequences(std::string_view input) {
  std::string result;
  result.reserve(input.size());
  std::size_t line_start = 0;

  for (std::size_t i = 0; i < input.size(); ++i) {
    const unsigned char ch = static_cast<unsigned char>(input[i]);
    if (ch == 0x1B) {
      if (i + 1 >= input.size()) break;
      const unsigned char next = static_cast<unsigned char>(input[i + 1]);
      if (next == '[') {
        // CSI sequence: ESC [ ... final byte (0x40..0x7E)
        i += 2;
        while (i < input.size()) {
          const unsigned char byte = static_cast<unsigned char>(input[i]);
          if (byte >= 0x40 && byte <= 0x7E) break;
          ++i;
        }
        continue;
      }
      if (next == ']') {
        // OSC sequence: ESC ] ... (BEL or ST)
        i += 2;
        while (i < input.size()) {
          if (input[i] == '\x07') break;
          if (input[i] == '\x1B' && i + 1 < input.size() && input[i + 1] == '\\') {
            ++i;
            break;
          }
          ++i;
        }
        continue;
      }
      // Two-byte ESC sequence
      ++i;
      continue;
    }

    if (ch == '\r') {
      if (i + 1 < input.size() && input[i + 1] == '\n') {
        continue;
      }
      result.resize(line_start);
      continue;
    }

    if (ch == '\b') {
      if (result.size() > line_start) {
        result.pop_back();
      }
      continue;
    }

    if (ch == '\n') {
      result.push_back('\n');
      line_start = result.size();
      continue;
    }

    if (ch >= 0x20 || ch == '\t') {
      result.push_back(static_cast<char>(ch));
    }
  }
  return result;
}

TerminalSession::TerminalSession(std::size_t max_output_bytes)
    : max_output_bytes_(max_output_bytes > 0 ? max_output_bytes : kDefaultMaxOutputBytes) {}

TerminalSession::~TerminalSession() {
  Stop();
}

bool TerminalSession::Start(std::string working_directory) {
  Stop();

  const auto resolved_dir = ResolveWorkingDirectory(working_directory);
  std::lock_guard lock(mutex_);
  stopping_ = false;
  exit_code_ = 0;
  working_directory_ = resolved_dir;

#ifdef _WIN32
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE in_read = nullptr;
  HANDLE in_write = nullptr;
  HANDLE out_read = nullptr;
  HANDLE out_write = nullptr;
  if (!CreatePipe(&in_read, &in_write, &sa, 0) || !CreatePipe(&out_read, &out_write, &sa, 0)) {
    if (in_read) CloseHandle(in_read);
    if (in_write) CloseHandle(in_write);
    if (out_read) CloseHandle(out_read);
    if (out_write) CloseHandle(out_write);
    return false;
  }
  SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = in_read;
  si.hStdOutput = out_write;
  si.hStdError = out_write;

  PROCESS_INFORMATION pi{};
  std::wstring cmdline = L"cmd.exe /Q /K chcp 65001 >nul";
  const std::wstring wide_cwd = Utf8ToWide(resolved_dir);
  const BOOL created = CreateProcessW(
      nullptr, cmdline.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
      nullptr, wide_cwd.empty() ? nullptr : wide_cwd.c_str(), &si, &pi);

  CloseHandle(in_read);
  CloseHandle(out_write);

  if (!created) {
    CloseHandle(in_write);
    CloseHandle(out_read);
    return false;
  }

  CloseHandle(pi.hThread);
  process_handle_ = pi.hProcess;
  process_id_ = pi.dwProcessId;
  stdin_write_ = in_write;
  stdout_read_ = out_read;
  running_ = true;
  ++sequence_;
  reader_thread_ = std::thread(&TerminalSession::ReaderLoop, this);
  cv_.notify_all();
  return true;
#else
  int in_pipe[2]{-1, -1};
  int out_pipe[2]{-1, -1};
  if (pipe(in_pipe) != 0) return false;
  if (pipe(out_pipe) != 0) {
    close(in_pipe[0]);
    close(in_pipe[1]);
    return false;
  }

  const pid_t child = fork();
  if (child < 0) {
    close(in_pipe[0]);
    close(in_pipe[1]);
    close(out_pipe[0]);
    close(out_pipe[1]);
    return false;
  }

  if (child == 0) {
    setsid();
    dup2(in_pipe[0], STDIN_FILENO);
    dup2(out_pipe[1], STDOUT_FILENO);
    dup2(out_pipe[1], STDERR_FILENO);
    close(in_pipe[0]);
    close(in_pipe[1]);
    close(out_pipe[0]);
    close(out_pipe[1]);

    if (!resolved_dir.empty()) {
      (void)chdir(resolved_dir.c_str());
    }
    setenv("TERM", "dumb", 1);

    const char* shell = std::getenv("SHELL");
    if (shell && *shell && access(shell, X_OK) == 0) {
      execl(shell, shell, static_cast<char*>(nullptr));
    }
#ifdef __ANDROID__
    execl("/system/bin/sh", "sh", static_cast<char*>(nullptr));
#else
    execl("/bin/sh", "sh", static_cast<char*>(nullptr));
#endif
    _exit(127);
  }

  close(in_pipe[0]);
  close(out_pipe[1]);
  fcntl(in_pipe[1], F_SETFD, FD_CLOEXEC);
  fcntl(out_pipe[0], F_SETFD, FD_CLOEXEC);

  pid_ = child;
  stdin_fd_ = in_pipe[1];
  stdout_fd_ = out_pipe[0];
  running_ = true;
  ++sequence_;
  reader_thread_ = std::thread(&TerminalSession::ReaderLoop, this);
  cv_.notify_all();
  return true;
#endif
}

void TerminalSession::Stop() {
  std::thread reader;
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
#ifdef _WIN32
    if (stdin_write_) {
      CloseHandle(static_cast<HANDLE>(stdin_write_));
      stdin_write_ = nullptr;
    }
    if (process_handle_) {
      TerminateProcess(static_cast<HANDLE>(process_handle_), 1);
    }
#else
    if (stdin_fd_ >= 0) {
      close(stdin_fd_);
      stdin_fd_ = -1;
    }
    if (pid_ > 0) {
      kill(-pid_, SIGTERM);
    }
#endif
    reader = std::move(reader_thread_);
  }

  if (reader.joinable()) {
    reader.join();
  }

  std::lock_guard lock(mutex_);
  CloseHandlesLocked();
  running_ = false;
  cv_.notify_all();
}

void TerminalSession::CloseHandlesLocked() {
#ifdef _WIN32
  if (stdin_write_) {
    CloseHandle(static_cast<HANDLE>(stdin_write_));
    stdin_write_ = nullptr;
  }
  if (stdout_read_) {
    CloseHandle(static_cast<HANDLE>(stdout_read_));
    stdout_read_ = nullptr;
  }
  if (process_handle_) {
    CloseHandle(static_cast<HANDLE>(process_handle_));
    process_handle_ = nullptr;
  }
  process_id_ = 0;
#else
  if (stdin_fd_ >= 0) {
    close(stdin_fd_);
    stdin_fd_ = -1;
  }
  if (stdout_fd_ >= 0) {
    close(stdout_fd_);
    stdout_fd_ = -1;
  }
  if (pid_ > 0) {
    int status = 0;
    while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) {
      exit_code_ = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
      exit_code_ = 128 + WTERMSIG(status);
    }
    pid_ = -1;
  }
#endif
}

bool TerminalSession::WriteCommand(std::string_view command) {
  std::string payload(command);
#ifdef _WIN32
  if (payload.empty() || payload.back() != '\n') {
    payload += "\r\n";
  }
#else
  if (payload.empty() || payload.back() != '\n') {
    payload.push_back('\n');
  }
#endif

  {
    std::lock_guard lock(mutex_);
    if (!running_) return false;
    std::string echo = "$ ";
    echo += command;
    echo += '\n';
    AppendRawOutput(echo);

#ifdef _WIN32
    if (!stdin_write_) return false;
    DWORD written = 0;
    if (!WriteFile(static_cast<HANDLE>(stdin_write_), payload.data(),
                   static_cast<DWORD>(payload.size()), &written, nullptr)) {
      return false;
    }
#else
    if (stdin_fd_ < 0) return false;
    std::size_t total = 0;
    while (total < payload.size()) {
      const ssize_t n = write(stdin_fd_, payload.data() + total, payload.size() - total);
      if (n < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      total += static_cast<std::size_t>(n);
    }
#endif
  }
  cv_.notify_all();
  return true;
}

bool TerminalSession::Interrupt() {
  std::lock_guard lock(mutex_);
  if (!running_) return false;
#ifdef _WIN32
  if (process_id_ == 0) return false;
  return GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, process_id_) != 0;
#else
  if (pid_ <= 0) return false;
  return kill(-pid_, SIGINT) == 0;
#endif
}

void TerminalSession::ClearOutput() {
  std::lock_guard lock(mutex_);
  output_.clear();
  ++sequence_;
  cv_.notify_all();
}

void TerminalSession::AppendSystemLine(std::string_view line) {
  {
    std::lock_guard lock(mutex_);
    std::string text(line);
    if (text.empty() || text.back() != '\n') text.push_back('\n');
    AppendRawOutput(text);
  }
  cv_.notify_all();
}

TerminalSnapshot TerminalSession::Snapshot() const {
  std::lock_guard lock(mutex_);
  return {sequence_, output_, working_directory_, running_, exit_code_};
}

TerminalSnapshot TerminalSession::WaitForUpdate(std::uint64_t known_sequence,
                                                std::chrono::milliseconds timeout) const {
  std::unique_lock lock(mutex_);
  cv_.wait_for(lock, timeout, [&] {
    return sequence_ != known_sequence || !running_;
  });
  return {sequence_, output_, working_directory_, running_, exit_code_};
}

void TerminalSession::AppendRawOutput(std::string_view chunk) {
  const std::string cleaned = StripAnsiSequences(chunk);
  if (cleaned.empty()) return;
  output_ += cleaned;
  if (output_.size() > max_output_bytes_) {
    const std::size_t excess = output_.size() - max_output_bytes_;
    const std::size_t newline = output_.find('\n', excess);
    if (newline != std::string::npos && newline + 1 < output_.size()) {
      output_.erase(0, newline + 1);
    } else {
      output_.erase(0, excess);
    }
  }
  ++sequence_;
}

void TerminalSession::ReaderLoop() {
  std::array<char, 4096> buffer{};
  while (true) {
#ifdef _WIN32
    HANDLE handle = nullptr;
    {
      std::lock_guard lock(mutex_);
      handle = static_cast<HANDLE>(stdout_read_);
    }
    if (!handle) break;
    DWORD bytes_read = 0;
    const BOOL ok = ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read, nullptr);
    if (!ok || bytes_read == 0) break;
    {
      std::lock_guard lock(mutex_);
      AppendRawOutput(std::string_view(buffer.data(), bytes_read));
    }
    cv_.notify_all();
#else
    int fd = -1;
    {
      std::lock_guard lock(mutex_);
      fd = stdout_fd_;
    }
    if (fd < 0) break;
    const ssize_t bytes_read = read(fd, buffer.data(), buffer.size());
    if (bytes_read < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (bytes_read == 0) break;
    {
      std::lock_guard lock(mutex_);
      AppendRawOutput(std::string_view(buffer.data(), static_cast<std::size_t>(bytes_read)));
    }
    cv_.notify_all();
#endif
  }

  std::lock_guard lock(mutex_);
#ifdef _WIN32
  if (process_handle_) {
    WaitForSingleObject(static_cast<HANDLE>(process_handle_), 2000);
    DWORD code = 0;
    if (GetExitCodeProcess(static_cast<HANDLE>(process_handle_), &code)) {
      exit_code_ = static_cast<int>(code);
    }
  }
#endif
  running_ = false;
  ++sequence_;
  cv_.notify_all();
}

} // namespace freeide::terminal
