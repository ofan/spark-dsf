#pragma once

#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace srv::drain {

struct SchedulerWork {
  size_t ready, held, waiting, rotating, flying, deferred;
  bool stopping;

  bool empty() const {
    return !stopping && !(ready || held || waiting || rotating || flying || deferred);
  }
};

struct Counts {
  size_t queued = 0, active = 0;
  bool empty() const { return queued == 0 && active == 0; }
  std::string json() const {
    return "\"queued\":" + std::to_string(queued) + ",\"active\":" + std::to_string(active);
  }
  std::string busy() const { return "{\"version\":1,\"state\":\"busy\"," + json() + "}\n"; }
};

template <class Peers>
std::string acknowledgement(const Peers& peers) {
  std::string ack = "{\"version\":1,\"state\":\"drained\"," + Counts{}.json() +
                    ",\"rank_generations\":[";
  for (const auto& p : peers) {
    if (p.generation == 0) break;
    if (ack.back() != '[') ack += ',';
    ack += "{\"pid\":" + std::to_string(p.pid) + ",\"generation\":\"" +
           std::to_string(p.generation) + "\"}";
  }
  return ack + "]}\n";
}

// A lease follows the Request through every move, even when its client dies.
// A single lock makes the queued -> active transition one coherent snapshot.
class Requests {
 public:
  class Lease {
   public:
    Lease() = default;
    explicit Lease(Requests& owner) : owner_(&owner) {
      std::lock_guard lock(owner_->mu_);
      ++owner_->counts_.queued;
    }
    Lease(Lease&& old) noexcept : owner_(std::exchange(old.owner_, nullptr)), active_(old.active_) {}
    Lease& operator=(Lease&& old) noexcept {
      if (this != &old) {
        release();
        owner_ = std::exchange(old.owner_, nullptr);
        active_ = old.active_;
      }
      return *this;
    }
    ~Lease() { release(); }
    void start() {
      if (!owner_ || active_) return;
      std::lock_guard lock(owner_->mu_);
      --owner_->counts_.queued;
      ++owner_->counts_.active;
      active_ = true;
    }
   private:
    void release() {
      if (!owner_) return;
      std::lock_guard lock(owner_->mu_);
      --(active_ ? owner_->counts_.active : owner_->counts_.queued);
    }
    Requests* owner_ = nullptr;
    bool active_ = false;
  };
  Counts snapshot() {
    std::lock_guard lock(mu_);
    return counts_;
  }
 private:
  std::mutex mu_;
  Counts counts_;
};

// Called by the scheduler, never by an I/O thread. A final check is mandatory:
// IPC can enqueue work while the device/peer acknowledgement runs.
template <class Idle, class Complete>
std::string probe(Requests& requests, Idle idle, Complete complete) {
  const auto before = idle();
  if (!before || !requests.snapshot().empty()) return requests.snapshot().busy();
  std::string ack = complete();
  if (idle() != before || !requests.snapshot().empty()) return requests.snapshot().busy();
  return ack;
}

// Busy replies are available even during synchronous prefill/decode. Only the
// scheduler can complete an idle probe; it owns device and peer commands.
class Socket {
 public:
  Socket(const std::string& parent, const char* name, Requests& requests)
      : path_(parent + '/' + name), requests_(requests) {
    struct stat s{};
    sockaddr_un a{};
    if (lstat(parent.c_str(), &s) != 0 || !S_ISDIR(s.st_mode) || s.st_uid != geteuid() ||
        (s.st_mode & 0777) != 0700 || path_.size() >= sizeof a.sun_path) return;
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path_.c_str(), path_.size() + 1);
    // Bound but not listening until chmod. The parent also restricts access.
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
      if (chmod(path_.c_str(), 0600) == 0 && listen(fd, 4) == 0) {
        fd_ = fd;
        worker_ = std::thread([this] { listen_for_probes(); });
        return;
      }
      unlink(path_.c_str());
    }
    std::fprintf(stderr, "serve: drain status socket unavailable: %s\n", path_.c_str());
    close(fd);
  }
  ~Socket() {
    if (fd_ < 0) return;
    stop_ = true;
    worker_.join();
    if (pending_ >= 0) close(pending_);
    close(fd_);
    unlink(path_.c_str());
  }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;

  template <class Probe>
  void prove(Probe check) {
    int client;
    {
      std::lock_guard lock(mu_);
      client = std::exchange(pending_, -1);
    }
    if (client < 0) return;
    if (waiting(client)) send_reply(client, check());
    close(client);
  }

 private:
  static bool waiting(int client) {
    char byte;
    const auto n = recv(client, &byte, 1, MSG_PEEK);
    return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
  }
  static void send_reply(int client, const std::string& message) {
    // A short or failed send is not a receipt; clients require a complete line.
    send(client, message.data(), message.size(), MSG_NOSIGNAL);
  }
  void listen_for_probes() {
    while (!stop_) {
      pollfd f{fd_, POLLIN, 0};
      if (poll(&f, 1, 50) <= 0 || stop_) continue;
      const int client = accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      if (client < 0) continue;
      if (waiting(client)) {
        const Counts counts = requests_.snapshot();
        if (counts.empty()) {
          std::lock_guard lock(mu_);
          if (pending_ < 0) {
            pending_ = client;
            continue;
          }
        }
        send_reply(client, counts.busy());
      }
      close(client);
    }
  }

  std::string path_;
  Requests& requests_;
  int fd_ = -1;
  std::atomic<bool> stop_{false};
  std::mutex mu_;
  int pending_ = -1;
  std::thread worker_;
};

}  // namespace srv::drain
