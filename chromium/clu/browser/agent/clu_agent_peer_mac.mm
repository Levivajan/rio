// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_peer.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <bsm/libbsm.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_traps.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/un.h>

#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/apple/scoped_mach_port.h"
#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/mac/code_signature.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/process/process_handle.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/sys_string_conversions.h"
#include "clu/browser/agent/clu_agent_rules.h"

namespace clu {
namespace {

using base::apple::ScopedCFTypeRef;

// The running process `attributes` names (kSecGuestAttributeAudit or kSecGuestAttributePid).
ScopedCFTypeRef<SecCodeRef> GuestCode(CFStringRef key, CFTypeRef value) {
  const void* keys[] = {key};
  const void* values[] = {value};
  ScopedCFTypeRef<CFDictionaryRef> attributes(
      CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
  ScopedCFTypeRef<SecCodeRef> code;
  if (SecCodeCopyGuestWithAttributes(nullptr, attributes.get(), kSecCSDefaultFlags, code.InitializeInto()) !=
      errSecSuccess) {
    return ScopedCFTypeRef<SecCodeRef>();
  }
  return code;
}

// The code's file on disk: the executable, or the bundle of an app.
base::FilePath PathOf(SecCodeRef code) {
  ScopedCFTypeRef<CFURLRef> url;
  if (!code || SecCodeCopyPath(code, kSecCSDefaultFlags, url.InitializeInto()) != errSecSuccess) {
    return base::FilePath();
  }
  ScopedCFTypeRef<CFStringRef> path(CFURLCopyFileSystemPath(url.get(), kCFURLPOSIXPathStyle));
  return path ? base::FilePath(base::SysCFStringRefToUTF8(path.get())) : base::FilePath();
}

// True when Apple itself signs `code` (Terminal, /bin/zsh), not a team Apple issued a certificate to.
bool SignedByApple(SecCodeRef code) {
  static base::NoDestructor<ScopedCFTypeRef<SecRequirementRef>> requirement(
      base::mac::RequirementFromString("anchor apple"));
  return code && requirement->get() &&
         SecCodeCheckValidity(code, kSecCSDefaultFlags, requirement->get()) == errSecSuccess;
}

// AgentCodeIdentity of a running process whose signature is valid and matches its file. The team ID counts only when
// a certificate Apple issued to that team signs the code with that identifier; anything else is its cdhash.
std::string CodeIdentity(SecCodeRef code) {
  if (!code || SecCodeCheckValidity(code, kSecCSDefaultFlags, nullptr) != errSecSuccess) {
    return std::string();
  }
  ScopedCFTypeRef<CFDictionaryRef> info;
  if (SecCodeCopySigningInformation(code, kSecCSSigningInformation, info.InitializeInto()) != errSecSuccess) {
    return std::string();
  }
  CFStringRef team = base::apple::GetValueFromDictionary<CFStringRef>(info.get(), kSecCodeInfoTeamIdentifier);
  CFStringRef identifier = base::apple::GetValueFromDictionary<CFStringRef>(info.get(), kSecCodeInfoIdentifier);
  CFDataRef unique = base::apple::GetValueFromDictionary<CFDataRef>(info.get(), kSecCodeInfoUnique);
  std::string team_id = team ? base::SysCFStringRefToUTF8(team) : std::string();
  const std::string signing_id = identifier ? base::SysCFStringRefToUTF8(identifier) : std::string();
  if (!team_id.empty() && !signing_id.empty()) {
    ScopedCFTypeRef<SecRequirementRef> requirement = base::mac::RequirementFromString(
        base::StrCat({"anchor apple generic and certificate leaf[subject.OU] = \"", team_id, "\" and identifier \"",
                      signing_id, "\""}));
    if (!requirement || SecCodeCheckValidity(code, kSecCSDefaultFlags, requirement.get()) != errSecSuccess) {
      team_id.clear();
    }
  }
  const std::string cdhash = unique ? base::HexEncode(base::apple::CFDataToSpan(unique)) : std::string();
  return AgentCodeIdentity(team_id, signing_id, cdhash, SignedByApple(code));
}

// True when `code` is valid and meets `requirement`.
bool Meets(SecCodeRef code, const std::string& requirement) {
  ScopedCFTypeRef<SecRequirementRef> parsed = base::mac::RequirementFromString(requirement);
  return parsed && SecCodeCheckValidity(code, kSecCSDefaultFlags, parsed.get()) == errSecSuccess;
}

// Who signed `code`. `signing_id` passed IsAgentBundleId and `team_id` passes IsAgentTeamId before a requirement quotes
// them.
AgentAppSigner SignerOf(SecCodeRef code, const std::string& team_id, const std::string& signing_id) {
  const std::string identifier = base::StrCat({" and identifier \"", signing_id, "\""});
  if (Meets(code, base::StrCat({"anchor apple", identifier}))) {
    return AgentAppSigner::kApple;
  }
  if (!IsAgentTeamId(team_id)) {
    return AgentAppSigner::kNone;
  }
  if (Meets(code, base::StrCat({"anchor apple generic and certificate 1[field.1.2.840.113635.100.6.2.6] exists and "
                                "certificate leaf[field.1.2.840.113635.100.6.1.13] exists and "
                                "certificate leaf[subject.OU] = \"",
                                team_id, "\"", identifier}))) {
    return AgentAppSigner::kDeveloperId;
  }
  if (Meets(code, base::StrCat({"anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.9] exists",
                                identifier}))) {
    return AgentAppSigner::kAppStore;
  }
  return AgentAppSigner::kNone;
}

// The app `code` is, when its signature is valid and Apple, a Developer ID or the App Store vouches for it. The name
// and bundle id come from the Info.plist the signature seals.
std::optional<AgentVerifiedApp> VerifiedApp(SecCodeRef code) {
  ScopedCFTypeRef<CFDictionaryRef> info;
  if (SecCodeCheckValidity(code, kSecCSDefaultFlags, nullptr) != errSecSuccess ||
      SecCodeCopySigningInformation(code, kSecCSSigningInformation, info.InitializeInto()) != errSecSuccess) {
    return std::nullopt;
  }
  auto text = [](CFDictionaryRef dict, CFStringRef key) {
    CFStringRef value = dict ? base::apple::GetValueFromDictionary<CFStringRef>(dict, key) : nullptr;
    return value ? base::SysCFStringRefToUTF8(value) : std::string();
  };
  CFDictionaryRef plist = base::apple::GetValueFromDictionary<CFDictionaryRef>(info.get(), kSecCodeInfoPList);
  const std::string team_id = text(info.get(), kSecCodeInfoTeamIdentifier);
  const std::string signing_id = text(info.get(), kSecCodeInfoIdentifier);
  if (!IsAgentBundleId(signing_id)) {
    return std::nullopt;
  }
  std::string name = text(plist, CFSTR("CFBundleDisplayName"));
  if (name.empty()) {
    name = text(plist, CFSTR("CFBundleName"));
  }
  return VerifyAgentApp(SignerOf(code, team_id, signing_id), team_id, signing_id,
                        text(plist, CFSTR("CFBundleIdentifier")), name);
}

// The arguments process `pid` was started with (KERN_PROCARGS2), argv[0] first; empty when they can't be read. `env`,
// when given, gets the environment it was started with, which follows them.
std::vector<std::string> ArgumentsOf(base::ProcessId pid, std::vector<std::string>* env = nullptr) {
  int mib[] = {CTL_KERN, KERN_PROCARGS2, static_cast<int>(pid)};
  size_t size = 0;
  if (sysctl(mib, static_cast<u_int>(std::size(mib)), nullptr, &size, nullptr, 0) != 0 || size < sizeof(int)) {
    return {};
  }
  std::vector<char> buffer(size);
  if (sysctl(mib, static_cast<u_int>(std::size(mib)), buffer.data(), &size, nullptr, 0) != 0 || size < sizeof(int)) {
    return {};
  }
  buffer.resize(size);
  int argc = 0;
  base::byte_span_from_ref(argc).copy_from(base::as_byte_span(buffer).first<sizeof(argc)>());
  const std::string_view rest = std::string_view(buffer.begin(), buffer.end()).substr(sizeof(argc));
  // The executable's path, then NULs, then argv.
  size_t at = rest.find('\0');
  if (at == std::string_view::npos) {
    return {};
  }
  at = rest.find_first_not_of('\0', at);
  std::vector<std::string> args;
  while (at != std::string_view::npos && at < rest.size() && static_cast<int>(args.size()) < argc) {
    const size_t end = rest.find('\0', at);
    args.emplace_back(rest.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
    at = end == std::string_view::npos ? end : end + 1;
  }
  if (static_cast<int>(args.size()) != argc) {
    return {};
  }
  // The environment, up to the empty string after it.
  while (env && at != std::string_view::npos && at < rest.size() && rest[at] != '\0') {
    const size_t end = rest.find('\0', at);
    env->emplace_back(rest.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
    at = end == std::string_view::npos ? end : end + 1;
  }
  return args;
}

// The shells /etc/shells lists, symlinks resolved: where a user's login shell, and so an agent's $SHELL, comes from.
std::vector<std::string> ListedShells() {
  std::string text;
  if (!base::ReadFileToStringWithMaxSize(base::FilePath("/etc/shells"), &text, 64 * 1024)) {
    return {};
  }
  std::vector<std::string> shells;
  for (std::string_view line : base::SplitStringPiece(text, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    const base::FilePath real =
        line.starts_with('/') ? base::MakeAbsoluteFilePath(base::FilePath(line)) : base::FilePath();
    if (!real.empty()) {
      shells.push_back(real.value());
    }
  }
  return shells;
}

// A known shell (IsKnownShell: Apple's own in /bin, or a validly signed zsh, bash, fish, ... that /etc/shells lists or
// Homebrew installed, as an agent's Bash tool runs from $SHELL) started to run one command (`-c`, as in
// `zsh -c "rio click e2"` or `bash -lc ...`): it only runs the command it was given, so the program that ran it speaks.
// Agents run each rio command through a new one (Claude Code's and Codex's Bash tools). A shell running a script file,
// or an interactive one, is the program, and so is any other program, so a script that runs rio as its child asks
// for its own grant. A process that execs into such a shell, or into rio, keeps its pid and parent and can't be told
// apart (What it doesn't cover).
bool IsShell(SecCodeRef code) {
  const base::FilePath path = base::MakeAbsoluteFilePath(PathOf(code));
  return !path.empty() && IsKnownShell(path.value(), CodeIdentity(code), SignedByApple(code), ListedShells());
}

bool IsCommandShell(SecCodeRef code, base::ProcessId pid) {
  return IsShell(code) && ShellRunsOneCommand(ArgumentsOf(pid));
}

// The audit token of running process `pid`, from its task name port, which a process of the same user may take. Null
// when the kernel refuses or the token names another process.
std::optional<audit_token_t> AuditTokenOf(base::ProcessId pid) {
  mach_port_t name = MACH_PORT_NULL;
  if (task_name_for_pid(mach_task_self(), pid, &name) != KERN_SUCCESS) {
    return std::nullopt;
  }
  base::apple::ScopedMachSendRight port(name);
  audit_token_t token = {};
  mach_msg_type_number_t count = TASK_AUDIT_TOKEN_COUNT;
  if (task_info(port.get(), TASK_AUDIT_TOKEN, reinterpret_cast<task_info_t>(&token), &count) != KERN_SUCCESS ||
      count != TASK_AUDIT_TOKEN_COUNT || audit_token_to_pid(token) != pid) {
    return std::nullopt;
  }
  return token;
}

ScopedCFTypeRef<SecCodeRef> CodeOfToken(const audit_token_t& token) {
  ScopedCFTypeRef<CFDataRef> data(CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(&token), sizeof(token)));
  return GuestCode(kSecGuestAttributeAudit, data.get());
}

// Process `pid`'s parent and start time, which sysctl gives for any user's process, unlike its audit token.
struct ProcessStart {
  base::ProcessId parent = base::kNullProcessId;
  timeval start = {};
};

std::optional<ProcessStart> StartOf(base::ProcessId pid) {
  kinfo_proc info = {};
  size_t size = sizeof(info);
  int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
  if (sysctl(mib, static_cast<u_int>(std::size(mib)), &info, &size, nullptr, 0) != 0 || size != sizeof(info) ||
      info.kp_proc.p_pid != pid) {
    return std::nullopt;
  }
  return ProcessStart{info.kp_eproc.e_ppid, info.kp_proc.p_starttime};
}

bool SameStart(const timeval& a, const timeval& b) {
  return a.tv_sec == b.tv_sec && a.tv_usec == b.tv_usec;
}

bool StartedAfter(const timeval& a, const timeval& b) {
  return a.tv_sec > b.tv_sec || (a.tv_sec == b.tv_sec && a.tv_usec > b.tv_usec);
}

// The verified app the process of `token` runs inside: the nearest top-level app above `speaker` (the program that
// speaks: that process itself, or the one that ran the rio tool) up its parents, so an unverified app between a
// program and a verified one is the owner and vouches for nothing. The speaker is never its own owner, and an app
// started to run a script in its place owns nothing (AgentOwnerStepOf). Another user's process on
// the way, such as the root login between Terminal and its shell, has no audit token this user may take: its code
// can't be read, so it is walked past only when its program is in no app. Each step's parent counts only while the
// child below it still runs with that parent and the parent started before it, and the parent's start time is the same
// before and after its token is read, so a pid reused during the walk ends it. Null at launchd, at Rio itself, or when
// any step can't be read. `app_path` gets the app's bundle.
std::optional<AgentVerifiedApp> OwningVerifiedApp(audit_token_t token,
                                                  base::ProcessId speaker,
                                                  base::FilePath* app_path) {
  base::ProcessId pid = audit_token_to_pid(token);
  bool above_speaker = false;
  // The process at this step: its audit token when this user may take it, and its start time after the first step.
  std::optional<audit_token_t> current = token;
  std::optional<timeval> started;
  for (int step = 0; step < kMaxAgentProcessDepth; ++step) {
    if (pid <= 1 || pid == base::GetCurrentProcId()) {
      return std::nullopt;
    }
    const std::optional<ProcessStart> self = StartOf(pid);
    if (!self || (started && !SameStart(self->start, *started))) {
      return std::nullopt;
    }
    if (current) {
      ScopedCFTypeRef<SecCodeRef> code = CodeOfToken(*current);
      if (!code) {
        return std::nullopt;
      }
      const base::FilePath path = PathOf(code.get());
      // Its environment by pid counts only while the pid is still this process.
      const audit_token_t self_token = *current;
      switch (AgentOwnerStepOf(path.value(), above_speaker, [&]() -> std::optional<std::vector<std::string>> {
        std::vector<std::string> env;
        ArgumentsOf(pid, &env);
        const std::optional<audit_token_t> again = AuditTokenOf(pid);
        if (env.empty() || !again || audit_token_to_pidversion(*again) != audit_token_to_pidversion(self_token)) {
          return std::nullopt;
        }
        return env;
      })) {
        case AgentOwnerStep::kWalkOn:
          break;
        case AgentOwnerStep::kOwner:
          *app_path = path;
          return VerifiedApp(code.get());
        case AgentOwnerStep::kNoOwner:
          return std::nullopt;
      }
    } else {
      std::vector<char> path(PROC_PIDPATHINFO_MAXSIZE);
      const int length = proc_pidpath(pid, path.data(), static_cast<uint32_t>(path.size()));
      if (length <= 0 ||
          std::string_view(path.begin(), path.end()).substr(0, static_cast<size_t>(length)).find(".app/") !=
              std::string_view::npos) {
        return std::nullopt;
      }
    }
    const base::ProcessId parent = self->parent;
    const std::optional<ProcessStart> before = parent > 1 ? StartOf(parent) : std::optional<ProcessStart>();
    if (!before || StartedAfter(before->start, self->start)) {
      return std::nullopt;
    }
    const std::optional<audit_token_t> parent_token = AuditTokenOf(parent);
    const std::optional<ProcessStart> after = StartOf(parent);
    const std::optional<ProcessStart> child = StartOf(pid);
    if (!after || !SameStart(after->start, before->start) || !child || child->parent != parent ||
        !SameStart(child->start, self->start)) {
      return std::nullopt;
    }
    if (current) {
      const std::optional<audit_token_t> again = AuditTokenOf(pid);
      if (!again || audit_token_to_pidversion(*again) != audit_token_to_pidversion(*current)) {
        return std::nullopt;
      }
    }
    above_speaker = above_speaker || pid == speaker;
    current = parent_token;
    started = before->start;
    pid = parent;
  }
  return std::nullopt;
}

// True for Rio's own rio tool: Rio.app/Contents/Helpers/rio, or rio_cli/rio next to a test binary.
bool IsRioTool(const base::FilePath& exe) {
  base::FilePath dir;
  if (exe.empty() || exe.BaseName().value() != "rio" || !base::PathService::Get(base::DIR_EXE, &dir)) {
    return false;
  }
  const base::FilePath real = base::MakeAbsoluteFilePath(exe);
  for (const base::FilePath& tool :
       {dir.DirName().Append("Helpers").Append("rio"), dir.Append("rio_cli").Append("rio")}) {
    if (!real.empty() && base::MakeAbsoluteFilePath(tool) == real) {
      return true;
    }
  }
  return false;
}

}  // namespace

AgentPeer::AgentPeer() = default;
AgentPeer::AgentPeer(const AgentPeer&) = default;
AgentPeer& AgentPeer::operator=(const AgentPeer&) = default;
AgentPeer::~AgentPeer() = default;

bool AgentProcessRunning(std::string_view process) {
  const size_t dot = process.find('.');
  int pid = 0;
  int version = 0;
  if (dot == std::string_view::npos || !base::StringToInt(process.substr(0, dot), &pid) ||
      !base::StringToInt(process.substr(dot + 1), &version) || pid <= 1) {
    return false;
  }
  const std::optional<audit_token_t> token = AuditTokenOf(pid);
  return token && audit_token_to_pidversion(*token) == version;
}

AgentPeer AgentPeerForProcess(base::ProcessId pid) {
  AgentPeer peer;
  peer.pid = pid;
  if (pid <= 0) {
    return peer;
  }
  ScopedCFTypeRef<CFNumberRef> number(CFNumberCreate(nullptr, kCFNumberIntType, &pid));
  ScopedCFTypeRef<SecCodeRef> code = GuestCode(kSecGuestAttributePid, number.get());
  peer.exe = PathOf(code.get());
  peer.code = CodeIdentity(code.get());
  return peer;
}

AgentPeer ReadAgentPeer(int fd) {
  AgentPeer peer;
  pid_t pid = 0;
  socklen_t pid_size = sizeof(pid);
  if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &pid_size) == 0 && pid_size == sizeof(pid) && pid > 0) {
    peer.pid = pid;
  }
  audit_token_t token = {};
  socklen_t token_size = sizeof(token);
  if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERTOKEN, &token, &token_size) != 0 || token_size != sizeof(token)) {
    // No code identity: the connection is its own identity and asks again.
    return peer;
  }
  // The app counts only for a request its own code made (AgentAppMadeRequest) below it (`speaker`'s owner): a script
  // Terminal runs, Claude Code started from Terminal, or an app's main executable another process runs as a plain
  // program can't use that app's Always allow.
  auto credit = [&](base::ProcessId speaker) {
    base::FilePath app_path;
    const std::optional<AgentVerifiedApp> owner = OwningVerifiedApp(token, speaker, &app_path);
    if (owner && AgentAppMadeRequest(*owner, app_path.value(), peer.exe.value(), peer.code)) {
      peer.app = owner;
    }
  };
  ScopedCFTypeRef<SecCodeRef> code = CodeOfToken(token);
  const base::FilePath exe = PathOf(code.get());
  if (!IsRioTool(exe)) {
    peer.exe = exe;
    peer.code = CodeIdentity(code.get());
    peer.shell = IsShell(code.get());
    credit(audit_token_to_pid(token));
    return peer;
  }
  peer.rio_tool = true;
  // The rio tool relays for the program that ran it, its parent. That program is bound to its exact process: the
  // parent's audit token (pid and pidversion), read as rio connects, which it does as it starts, and its code is read
  // through that token, never by pid. A process that execs after it ran rio has a new pidversion, so it is another
  // process: it shares no session with the program it became, nor an Allow when that is a shell or Apple's code
  // outside an app (AgentCallerProgram). rio still being that pid's child after the token was read means the token
  // named rio's parent. If any of it can't be read, the caller is unknown: its connection alone, and
  // the sheet shows the parent's path as the pid names it now, for information only.
  // A shell started for one command between them only runs it (an agent's Bash tool starts one per command), so the
  // walk goes on up past such shells to the first other program, checking each step the same way: the program, and
  // the grant, stay the same across an agent's commands.
  base::ProcessId child = peer.pid;
  base::ProcessId parent = child > 0 ? base::GetParentProcessId(child) : base::kNullProcessId;
  std::optional<audit_token_t> parent_token;
  ScopedCFTypeRef<SecCodeRef> ran;
  for (int step = 0;; ++step) {
    if (parent <= 1) {
      return peer;
    }
    parent_token = AuditTokenOf(parent);
    ran = parent_token ? CodeOfToken(*parent_token) : ScopedCFTypeRef<SecCodeRef>();
    if (!ran || base::GetParentProcessId(child) != parent || step == kMaxAgentProcessDepth ||
        !IsCommandShell(ran.get(), parent)) {
      break;
    }
    child = parent;
    parent = base::GetParentProcessId(child);
  }
  std::string ran_code = CodeIdentity(ran.get());
  if (ran_code.empty() || IsCommandShell(ran.get(), parent) || base::GetParentProcessId(child) != parent) {
    peer.exe = base::GetProcessExecutablePath(parent);
    return peer;
  }
  peer.exe = PathOf(ran.get());
  peer.code = std::move(ran_code);
  peer.shell = IsShell(ran.get());
  peer.process = base::StrCat({base::NumberToString(audit_token_to_pid(*parent_token)), ".",
                               base::NumberToString(audit_token_to_pidversion(*parent_token))});
  credit(audit_token_to_pid(*parent_token));
  return peer;
}

}  // namespace clu
