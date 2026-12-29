// Copyright 2026 The Rio Authors. All rights reserved.

// The rio command line tool. It talks to a running Rio over the agent socket at
// ~/Library/Application Support/Rio/agent.sock (CLU_AGENT_SOCKET overrides it), which exists only while
// New features (beta) > Let agents use Rio is on. `rio mcp` relays an MCP client's stdio to the same socket, and stays up
// while Rio is closed.

#ifdef UNSAFE_BUFFERS_BUILD
// A small POSIX tool: sockaddr_un, write() and stdio.
#pragma allow_unsafe_buffers
#pragma allow_unsafe_libc_calls
#endif

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <optional>
#include <string>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "clu/browser/agent/rio_cli_args.h"
#include "clu/browser/agent/rio_cli_relay.h"

namespace {

std::string SocketPath() {
  const char* override_path = getenv("CLU_AGENT_SOCKET");
  if (override_path && *override_path) {
    return override_path;
  }
  const char* home = getenv("HOME");
  return std::string(home ? home : "") + "/Library/Application Support/Rio/agent.sock";
}

int Connect() {
  const std::string path = SocketPath();
  sockaddr_un addr = {};
  addr.sun_family = AF_UNIX;
  if (path.size() >= sizeof(addr.sun_path)) {
    return -1;
  }
  strlcpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path));
  const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    return -1;
  }
  // Rio closing mid-write gives an error, not a silent SIGPIPE.
  const int on = 1;
  setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
  if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    close(fd);
    return -1;
  }
  return fd;
}

bool WriteAll(int fd, const std::string& text) {
  size_t done = 0;
  while (done < text.size()) {
    const ssize_t n = write(fd, text.data() + done, text.size() - done);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      return false;
    }
    done += static_cast<size_t>(n);
  }
  return true;
}

// Takes the whole lines off the front of `in`.
std::vector<std::string> TakeLines(std::string& in) {
  std::vector<std::string> lines;
  for (size_t nl = in.find('\n'); nl != std::string::npos; nl = in.find('\n')) {
    lines.push_back(in.substr(0, nl));
    in.erase(0, nl + 1);
  }
  return lines;
}

// `rio mcp`: stdin's lines to the socket and the socket's to stdout, until stdin ends. Rio may close and come back
// meanwhile (RioRelay).
int RelayMcp(int sock) {
  clu::RioRelay relay;
  std::string from_client;
  std::string from_rio;
  char buffer[64 * 1024];
  while (true) {
    // poll skips a socket of -1.
    pollfd fds[2] = {{STDIN_FILENO, POLLIN, 0}, {sock, POLLIN, 0}};
    if (poll(fds, 2, -1) < 0) {
      if (errno == EINTR) {
        continue;
      }
      return clu::kRioRefused;
    }
    if (sock >= 0 && fds[1].revents) {
      const ssize_t n = read(sock, buffer, sizeof(buffer));
      std::string out;
      if (n <= 0) {
        close(sock);
        sock = -1;
        from_rio.clear();
        out = relay.RioClosed();
      } else {
        from_rio.append(buffer, static_cast<size_t>(n));
        for (const std::string& line : TakeLines(from_rio)) {
          out += relay.FromRio(line);
        }
      }
      if (!WriteAll(STDOUT_FILENO, out)) {
        return clu::kRioRefused;
      }
    }
    if (!fds[0].revents) {
      continue;
    }
    const ssize_t n = read(STDIN_FILENO, buffer, sizeof(buffer));
    if (n <= 0) {
      return clu::kRioDone;
    }
    from_client.append(buffer, static_cast<size_t>(n));
    for (const std::string& line : TakeLines(from_client)) {
      if (sock < 0) {
        sock = Connect();
        if (sock >= 0 && !WriteAll(sock, relay.RioOpened())) {
          close(sock);
          sock = -1;
        }
      }
      clu::RioRelay::Out out = relay.FromClient(line, sock >= 0);
      if (!out.to_rio.empty() && !WriteAll(sock, out.to_rio)) {
        close(sock);
        sock = -1;
        out.to_client += relay.RioClosed();
      }
      if (!WriteAll(STDOUT_FILENO, out.to_client)) {
        return clu::kRioRefused;
      }
    }
  }
}

// Reads lines until the answer with id 1; says once that it waits if it takes a while.
std::optional<base::DictValue> ReadAnswer(int sock) {
  std::string in;
  bool told = false;
  char buffer[64 * 1024];
  while (true) {
    pollfd p = {sock, POLLIN, 0};
    const int ready = poll(&p, 1, told ? -1 : 1500);
    if (ready == 0) {
      fputs("Waiting for Rio. It may be asking the user.\n", stderr);
      told = true;
      continue;
    }
    if (ready < 0 && errno == EINTR) {
      continue;
    }
    const ssize_t n = ready < 0 ? -1 : read(sock, buffer, sizeof(buffer));
    if (n <= 0) {
      return std::nullopt;
    }
    in.append(buffer, static_cast<size_t>(n));
    for (const std::string& line : TakeLines(in)) {
      std::optional<base::Value> message = base::JSONReader::Read(line, base::JSON_PARSE_RFC);
      if (message && message->is_dict() && message->GetDict().FindInt("id") == 1) {
        return std::move(message->GetDict());
      }
    }
  }
}

// Paths as the user typed them mean this directory, and Rio runs in another.
std::string FullPath(const std::string& path) {
  if (path.starts_with('/')) {
    return path;
  }
  char here[PATH_MAX];
  return getcwd(here, sizeof(here)) ? std::string(here) + "/" + path : path;
}

std::string ReadStdin() {
  std::string text;
  char buffer[64 * 1024];
  for (ssize_t n = read(STDIN_FILENO, buffer, sizeof(buffer)); n > 0; n = read(STDIN_FILENO, buffer, sizeof(buffer))) {
    text.append(buffer, static_cast<size_t>(n));
  }
  return text;
}

int Fail(int code, const std::string& why) {
  fprintf(stderr, "rio: %s\n", clu::RioTerminalText(why).c_str());
  return code;
}

// Prints one part of an answer, or puts its picture or PDF in a file and prints the file's path.
bool Show(const base::DictValue& item, bool failed, const std::string& out, int& files) {
  const std::string* type = item.FindString("type");
  if (!type) {
    return true;
  }
  if (*type == "text") {
    const std::string* text = item.FindString("text");
    std::string shown = clu::RioTerminalText(text ? *text : "");
    if (!shown.ends_with('\n')) {
      shown += '\n';
    }
    fputs(shown.c_str(), failed ? stderr : stdout);
    return true;
  }
  const bool picture = *type == "image";
  const std::string* data = picture ? item.FindString("data") : item.FindStringByDottedPath("resource.blob");
  if (!data) {
    return true;
  }
  const std::string path = clu::RioOutFile(out, picture ? "rio-screenshot.png" : "rio-page.pdf", files++);
  std::optional<std::vector<uint8_t>> bytes = base::Base64Decode(*data);
  if (!bytes || !base::WriteFile(base::FilePath(path), *bytes)) {
    return false;
  }
  printf("%s\n", path.c_str());
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  const char* env_client = getenv("RIO_AGENT_NAME");
  std::string error;
  std::optional<clu::RioCliCall> call = clu::ParseRioArgs(args, env_client ? env_client : "", &error);
  if (!call) {
    return Fail(clu::kRioBadArguments, error + (error == "no command" ? ". rio help lists them" : ""));
  }
  if (call->kind == clu::RioCliCall::Kind::kHelp) {
    fputs(call->help.c_str(), stdout);
    return clu::kRioDone;
  }
  if (call->kind == clu::RioCliCall::Kind::kMcp) {
    return RelayMcp(Connect());
  }
  if (call->calls_from_stdin && !clu::SetRioBatchCalls(ReadStdin(), *call)) {
    return Fail(clu::kRioBadArguments, "stdin holds no JSON list of calls");
  }
  if (base::ListValue* paths = call->tool == "upload" ? call->args.FindList("files") : nullptr) {
    for (base::Value& path : *paths) {
      path = base::Value(FullPath(path.GetString()));
    }
  }
  const int sock = Connect();
  if (sock < 0) {
    return Fail(clu::kRioUnreachable, clu::kRioUnreachableText);
  }
  if (!WriteAll(sock, clu::RioInitializeLine(call->client)) || !WriteAll(sock, clu::RioCallLine(*call))) {
    close(sock);
    return Fail(clu::kRioUnreachable, "Rio closed the connection.");
  }
  std::optional<base::DictValue> answer = ReadAnswer(sock);
  close(sock);
  if (!answer) {
    return Fail(clu::kRioUnreachable, "Rio closed the connection.");
  }
  if (const std::string* message = answer->FindStringByDottedPath("error.message")) {
    return Fail(clu::kRioRefused, *message);
  }
  const base::DictValue* result = answer->FindDict("result");
  const bool failed = !result || result->FindBool("isError").value_or(false);
  if (call->json) {
    std::string json;
    if (result) {
      base::JSONWriter::Write(*result, &json);
    }
    // Escapes are JSON's own, so it stays JSON.
    printf("%s\n", clu::RioTerminalText(json).c_str());
    return failed ? clu::kRioRefused : clu::kRioDone;
  }
  const base::ListValue* content = result ? result->FindList("content") : nullptr;
  int files = 0;
  if (content) {
    for (const base::Value& part : *content) {
      if (part.is_dict() && !Show(part.GetDict(), failed, call->out, files)) {
        return Fail(clu::kRioRefused, "could not write the file");
      }
    }
  }
  return failed ? clu::kRioRefused : clu::kRioDone;
}
