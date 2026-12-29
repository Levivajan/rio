// Copyright 2026 The Rio Authors. All rights reserved.

// A stand-in for an agent's own program in clu_browsertests: not a shell, and signed by neither Apple nor a team, as
// an ad hoc signed pyenv python or a Homebrew node is, so Rio remembers an Allow for it across its runs
// (AgentCallerProgram). It runs its arguments as one command and exits with that command's status.

#ifdef UNSAFE_BUFFERS_BUILD
// A small POSIX tool: argv and posix_spawn.
#pragma allow_unsafe_buffers
#endif

#include <errno.h>
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;

int main(int argc, char** argv) {
  if (argc < 2) {
    return 2;
  }
  pid_t pid = 0;
  if (posix_spawn(&pid, argv[1], nullptr, nullptr, argv + 1, environ) != 0) {
    return 127;
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      return 127;
    }
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
