// CPU-only test of the scheduler's receipt gate, real framed rank IPC (Io), and
// its admin socket. Device and cross-rank completions are controlled stand-ins.
// Build with g++ -std=c++20 -pthread -ffunction-sections -fdata-sections
//   -Iengine -I$CUDA/include engine/server/tests/drain_status_host.cpp
//   -Wl,--gc-sections -o <scratch>/rank-drain-test
// Run with a fresh mode-0700 scratch directory as argv[1].
#include "server/serve.cpp"

#include <cassert>
#include <future>

namespace srv {
void pin_self(int) {}
double now_s() { return 1.; }
}

using namespace std::chrono_literals;

static int connect_to(const std::string& path) {
  auto fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert(fd >= 0);
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  assert(path.size() < sizeof addr.sun_path);
  std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
  assert(connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0);
  return fd;
}

template<class Fn>
static void until(Fn fn) {
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (!fn()) {
    assert(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(1ms);
  }
}

int main(int argc, char** argv) {
  using namespace srv;
  assert(argc == 2);
  const std::string dir = argv[1];
  const std::string engine_path = dir + "/engine.sock";
  Io io(engine_path, {'H'});
  auto& requests = io.drain_requests();
  drain::Socket status(dir, "rank-drain.sock", requests);
  auto request = [&] { return connect_to(dir + "/rank-drain.sock"); };
  auto response = [](int fd) {
    std::string line;
    char buf[512];
    for (;;) {
      pollfd p{fd, POLLIN, 0};
      assert(poll(&p, 1, 3000) == 1);
      const auto n = read(fd, buf, sizeof buf);
      assert(n >= 0);
      if (!n) break;
      line.append(buf, n);
    }
    close(fd);
    return line;
  };
  auto readable = [](int fd, int ms) {
    pollfd p{fd, POLLIN, 0};
    return poll(&p, 1, ms) == 1;
  };
  const auto busy = [](size_t queued, size_t active) {
    return "{\"version\":1,\"state\":\"busy\",\"queued\":" + std::to_string(queued) +
           ",\"active\":" + std::to_string(active) + "}\n";
  };
  const std::array<DrainPeer, 4> peers{{{11, 101}, {12, 102}, {13, 103}, {14, 104}}};
  const std::string drained = "{\"version\":1,\"state\":\"drained\",\"queued\":0,\"active\":0,\"rank_generations\":["
                              "{\"pid\":11,\"generation\":\"101\"},{\"pid\":12,\"generation\":\"102\"},"
                              "{\"pid\":13,\"generation\":\"103\"},{\"pid\":14,\"generation\":\"104\"}]}\n";
  const int fe = connect_to(engine_path);
  until([&] { return readable(fe, 0); });
  until([&] { return !io.drain_idle(); });

  drain::SchedulerWork work{};
  auto idle = [&]() -> std::optional<uint64_t> {
    return work.empty() ? io.drain_idle() : std::nullopt;
  };
  auto through_scheduler = [&](auto check) {
    const int fd = request();
    until([&] {
      status.prove(check);
      return readable(fd, 0);
    });
    return response(fd);
  };
  auto blocked = [&] {
    assert(through_scheduler([&] { return drain::probe(requests, idle, []() -> std::string {
      assert(false && "busy must not start backend completion");
      return {};
    }); }) == busy(0, 0));
  };
  blocked();
  char hello;
  assert(read(fe, &hello, 1) == 1 && hello == 'H');
  until([&] { return io.drain_idle().has_value(); });
  std::puts("PASS rank inflight writer/unread IPC HELLO blocks receipt until read");

  for (auto member : {&drain::SchedulerWork::ready, &drain::SchedulerWork::held,
                      &drain::SchedulerWork::waiting, &drain::SchedulerWork::rotating,
                      &drain::SchedulerWork::flying, &drain::SchedulerWork::deferred}) {
    work.*member = 1;
    blocked();
    work.*member = 0;
  }
  work.stopping = true;
  blocked();
  work.stopping = false;
  std::puts("PASS rank ready/held/wait/rotating/flying/deferred/stopping block receipt");

  fe::SubmitHeader header{};
  const auto bytes = Frame(fe::kSubmit).add(&header).take();
  assert(write_all(fe, bytes.data(), 1));
  until([&] { return !io.drain_idle(); });
  blocked();
  assert(write_all(fe, bytes.data() + 1, bytes.size() - 1));
  assert(write_all(fe, bytes.data(), bytes.size()));
  until([&] { return requests.snapshot().queued == 2; });
  assert(response(request()) == busy(2, 0));
  Event event;
  assert(io.pop(event, 1000));
  // Moving off IPC into a scheduler queue is still queued; start is the only
  // transition into active. No scheduler polling occurs during these samples.
  assert(response(request()) == busy(2, 0));
  Request active = std::move(event.rq);
  active.drain_lease.start();
  assert(response(request()) == busy(1, 1));
  close(fe);
  until([&] { return Io::cancelled(active); });
  assert(response(request()) == busy(1, 1));
  assert(io.pop(event, 1000));
  event = Event{};
  assert(response(request()) == busy(0, 1));
  active = Request{};
  until([&] { return requests.snapshot().empty() && io.drain_idle().has_value(); });
  std::puts("PASS socket counts (queued,active): (2,0) -> (1,1) -> (0,1) -> (0,0); disconnect does not retire work");

  std::promise<void> device, ipc, all_ranks, in_device, in_ipc, in_collective;
  const int fd = request();
  auto scheduler = std::async(std::launch::async, [&] {
    until([&] {
      bool handled = false;
      status.prove([&] {
        handled = true;
        return drain::probe(requests, idle, [&] {
          in_device.set_value();
          device.get_future().wait();
          in_ipc.set_value();
          ipc.get_future().wait();
          in_collective.set_value();
          all_ranks.get_future().wait();
          return drain::acknowledgement(peers);
        });
      });
      return handled;
    });
  });
  assert(in_device.get_future().wait_for(3s) == std::future_status::ready);
  assert(!readable(fd, 30));
  device.set_value();
  assert(in_ipc.get_future().wait_for(3s) == std::future_status::ready);
  assert(!readable(fd, 30));
  ipc.set_value();
  assert(in_collective.get_future().wait_for(3s) == std::future_status::ready);
  assert(!readable(fd, 30));
  all_ranks.set_value();
  assert(response(fd) == drained);
  scheduler.get();
  std::puts("PASS zero counts ACK only after device, IPC and collective completion; all four PIDs/generations present (mock barriers)");

  uint64_t epoch = 1;
  assert(through_scheduler([&] {
    return drain::probe(requests, [&] { return std::optional(epoch); }, [&] {
      ++epoch;
      return drain::acknowledgement(peers);
    });
  }) == busy(0, 0));
  std::puts("PASS rank changed ingress epoch suppresses ACK");
}
