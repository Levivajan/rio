// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_server.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <map>
#include <optional>
#include <utility>

#include "base/atomic_sequence_num.h"
#include "base/containers/span.h"
#include "base/environment.h"
#include "base/functional/bind.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/logging.h"
#include "base/message_loop/message_pump_type.h"
#include "base/path_service.h"
#include "base/posix/eintr_wrapper.h"
#include "base/task/current_thread.h"
#include "base/task/sequenced_task_runner.h"
#include "clu/browser/agent/clu_agent_rules.h"

namespace clu {
namespace {

// Connections at once; more are refused.
constexpr size_t kMaxConnections = 16;
// A connection that buffers more than this without a newline, or this much unsent output, is closed.
constexpr size_t kMaxPendingOut = 32 * 1024 * 1024;

bool SetNonBlocking(int fd) {
  const int flags = fcntl(fd, F_GETFL);
  return flags != -1 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) != -1;
}

base::AtomicSequenceNumber& NextConnectionId() {
  static base::AtomicSequenceNumber ids;
  return ids;
}

}  // namespace

// Lives on the server's IO thread.
class CluAgentServer::Core : public base::MessagePumpForIO::FdWatcher {
 public:
  Core(scoped_refptr<base::SequencedTaskRunner> ui,
       base::WeakPtr<CluAgentServer> server,
       base::FilePath path)
      : ui_(std::move(ui)), server_(std::move(server)), path_(std::move(path)) {
    if (!Listen()) {
      ui_->PostTask(FROM_HERE, base::BindOnce(&CluAgentServer::OnListenFailed, server_));
    }
  }

  ~Core() override {
    connections_.clear();
    listen_watch_.reset();
    if (listen_fd_.is_valid()) {
      listen_fd_.reset();
      unlink(path_.value().c_str());
    }
  }

  void Send(int id, std::string text) {
    auto it = connections_.find(id);
    if (it == connections_.end()) {
      return;
    }
    Connection& c = *it->second;
    if (c.out.size() + text.size() > kMaxPendingOut) {
      Drop(id);
      return;
    }
    c.out += text;
    Flush(id);
  }

  void Close(int id) { Drop(id); }

  // base::MessagePumpForIO::FdWatcher:
  void OnFileCanReadWithoutBlocking(int fd) override {
    if (fd == listen_fd_.get()) {
      Accept();
      return;
    }
    for (auto& [id, c] : connections_) {
      if (c->fd.get() == fd) {
        Read(id);
        return;
      }
    }
  }

  void OnFileCanWriteWithoutBlocking(int fd) override {
    for (auto& [id, c] : connections_) {
      if (c->fd.get() == fd) {
        Flush(id);
        return;
      }
    }
  }

 private:
  struct Connection {
    Connection() : read_watch(FROM_HERE), write_watch(FROM_HERE) {}
    base::ScopedFD fd;
    std::string in;
    std::string out;
    base::MessagePumpForIO::FdWatchController read_watch;
    base::MessagePumpForIO::FdWatchController write_watch;
    bool writing = false;
  };

  bool Listen() {
    const base::FilePath dir = path_.DirName();
    if (!base::CreateDirectory(dir) || chmod(dir.value().c_str(), 0700) != 0) {
      LOG(ERROR) << "agent socket: no folder at " << dir;
      return false;
    }
    sockaddr_un addr = {};
    addr.sun_family = AF_UNIX;
    if (path_.value().size() >= sizeof(addr.sun_path)) {
      LOG(ERROR) << "agent socket: path too long";
      return false;
    }
    base::span(addr.sun_path).copy_prefix_from(path_.value());
    base::ScopedFD fd(socket(AF_UNIX, SOCK_STREAM, 0));
    if (!fd.is_valid() || !SetNonBlocking(fd.get())) {
      return false;
    }
    // A socket a crashed run left behind goes; one another running Rio answers on stays theirs.
    if (base::ScopedFD probe(socket(AF_UNIX, SOCK_STREAM, 0));
        probe.is_valid() && connect(probe.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
      LOG(ERROR) << "agent socket: another Rio is listening at " << path_;
      return false;
    }
    unlink(path_.value().c_str());
    // No umask: it is process-wide and other threads create files meanwhile. The 0700 folder keeps others out until
    // the chmod, and listen comes after it.
    if (bind(fd.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        chmod(path_.value().c_str(), 0600) != 0 || listen(fd.get(), 8) != 0) {
      PLOG(ERROR) << "agent socket: cannot listen";
      unlink(path_.value().c_str());
      return false;
    }
    listen_fd_ = std::move(fd);
    listen_watch_ = std::make_unique<base::MessagePumpForIO::FdWatchController>(FROM_HERE);
    base::CurrentIOThread::Get()->WatchFileDescriptor(listen_fd_.get(), true, base::MessagePumpForIO::WATCH_READ,
                                                     listen_watch_.get(), this);
    return true;
  }

  void Accept() {
    base::ScopedFD fd(HANDLE_EINTR(accept(listen_fd_.get(), nullptr, nullptr)));
    if (!fd.is_valid()) {
      return;
    }
    // Only the same user: another account on the Mac never reaches Rio's tabs.
    uid_t uid = 0;
    gid_t gid = 0;
    if (getpeereid(fd.get(), &uid, &gid) != 0 || uid != geteuid() || connections_.size() >= kMaxConnections ||
        !SetNonBlocking(fd.get())) {
      return;
    }
    // Never reused in the run, across Stop and Start too, so an answer or close for an old connection finds none.
    const int id = NextConnectionId().GetNext() + 1;
    // The peer's code identity comes from the audit token of this exact connection, read before any line.
    ui_->PostTask(FROM_HERE, base::BindOnce(&CluAgentServer::OnOpened, server_, id, ReadAgentPeer(fd.get())));
    auto c = std::make_unique<Connection>();
    c->fd = std::move(fd);
    base::CurrentIOThread::Get()->WatchFileDescriptor(c->fd.get(), true, base::MessagePumpForIO::WATCH_READ,
                                                     &c->read_watch, this);
    connections_.emplace(id, std::move(c));
  }

  void Read(int id) {
    Connection& c = *connections_[id];
    char buffer[16 * 1024];
    const ssize_t n = HANDLE_EINTR(read(c.fd.get(), buffer, sizeof(buffer)));
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
      Drop(id);
      return;
    }
    if (n < 0) {
      return;
    }
    c.in.append(buffer, static_cast<size_t>(n));
    size_t start = 0;
    for (size_t nl = c.in.find('\n'); nl != std::string::npos; nl = c.in.find('\n', start)) {
      std::string line = c.in.substr(start, nl - start);
      start = nl + 1;
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      if (!line.empty()) {
        ui_->PostTask(FROM_HERE, base::BindOnce(&CluAgentServer::OnLine, server_, id, std::move(line)));
      }
    }
    c.in.erase(0, start);
    if (c.in.size() > kAgentMaxLineBytes) {
      Drop(id);
    }
  }

  void Flush(int id) {
    auto it = connections_.find(id);
    if (it == connections_.end()) {
      return;
    }
    Connection& c = *it->second;
    while (!c.out.empty()) {
      const ssize_t n = HANDLE_EINTR(write(c.fd.get(), c.out.data(), c.out.size()));
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        break;
      }
      if (n <= 0) {
        Drop(id);
        return;
      }
      c.out.erase(0, static_cast<size_t>(n));
    }
    if (!c.out.empty() && !c.writing) {
      c.writing = true;
      base::CurrentIOThread::Get()->WatchFileDescriptor(c.fd.get(), true, base::MessagePumpForIO::WATCH_WRITE,
                                                       &c.write_watch, this);
    } else if (c.out.empty() && c.writing) {
      c.writing = false;
      c.write_watch.StopWatchingFileDescriptor();
    }
  }

  void Drop(int id) {
    if (connections_.erase(id)) {
      ui_->PostTask(FROM_HERE, base::BindOnce(&CluAgentServer::OnClosed, server_, id));
    }
  }

  scoped_refptr<base::SequencedTaskRunner> ui_;
  base::WeakPtr<CluAgentServer> server_;
  base::FilePath path_;
  base::ScopedFD listen_fd_;
  std::unique_ptr<base::MessagePumpForIO::FdWatchController> listen_watch_;
  std::map<int, std::unique_ptr<Connection>> connections_;
};

CluAgentServer::CluAgentServer(OpenedCallback on_opened, LineCallback on_line, ClosedCallback on_closed)
    : on_opened_(std::move(on_opened)), on_line_(std::move(on_line)), on_closed_(std::move(on_closed)) {}

CluAgentServer::~CluAgentServer() = default;

// static
base::FilePath CluAgentServer::SocketPath() {
  if (std::optional<std::string> path = base::Environment::Create()->GetVar("CLU_AGENT_SOCKET");
      path && !path->empty()) {
    return base::FilePath(*path);
  }
  base::FilePath support;
  if (!base::PathService::Get(base::DIR_APP_DATA, &support)) {
    return base::FilePath();
  }
  return support.Append("Rio").Append(kAgentSocketName);
}

bool CluAgentServer::Start() {
  if (running()) {
    return false;
  }
  const base::FilePath path = SocketPath();
  if (path.empty()) {
    return false;
  }
  if (!thread_) {
    thread_ = std::make_unique<base::Thread>("CluAgentSocket");
    if (!thread_->StartWithOptions(base::Thread::Options(base::MessagePumpType::IO, 0))) {
      thread_.reset();
      return false;
    }
  }
  core_ = base::SequenceBound<Core>(thread_->task_runner(), base::SequencedTaskRunner::GetCurrentDefault(),
                                    weak_factory_.GetWeakPtr(), path);
  return true;
}

void CluAgentServer::OnListenFailed() {
  Stop();
}

void CluAgentServer::Stop() {
  core_.Reset();
  // Lines, opens and closes the old socket posted before it closed never arrive.
  weak_factory_.InvalidateWeakPtrs();
}

void CluAgentServer::Send(int id, std::string text) {
  if (running()) {
    core_.AsyncCall(&Core::Send).WithArgs(id, std::move(text));
  }
}

void CluAgentServer::Close(int id) {
  if (running()) {
    core_.AsyncCall(&Core::Close).WithArgs(id);
  }
}

}  // namespace clu
