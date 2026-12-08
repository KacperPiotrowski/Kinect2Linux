#include "core/auto_capture.hpp"

#include <cassert>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
class FakeDevice : public kinect2::HardwareDevice {
 public:
  int opens = 0, closes = 0, starts = 0, stops = 0;
  bool fail_open = false, fail_start = false;
  bool fail_stop = false;
  kinect2::HardwareFault failure = kinect2::HardwareFault::none;
  std::vector<kinect2::StreamSelection> modes;

  kinect2::ControlResult open() override {
    ++opens;
    return fail_open ? kinect2::ControlResult{false, "fake_open_error"} :
                       kinect2::ControlResult{true, ""};
  }
  void close() noexcept override { ++closes; failure = kinect2::HardwareFault::none; }
  kinect2::ControlResult start_streams(kinect2::StreamSelection selected) override {
    ++starts;
    modes.push_back(selected);
    return fail_start ? kinect2::ControlResult{false, "fake_start_error"} :
                        kinect2::ControlResult{true, ""};
  }
  void stop_streams() noexcept override {
    ++stops;
    if (fail_stop) failure = kinect2::HardwareFault::stop_failed;
  }
  kinect2::HardwareFault fault() const noexcept override { return failure; }
  kinect2::StreamCounters counters() const noexcept override { return {}; }
};
} // namespace

int main() {
  char dir[] = "/tmp/kinect2-auto-XXXXXX";
  assert(::mkdtemp(dir));
  assert(::chmod(dir, 0700) == 0);
  const std::filesystem::path lock = std::string(dir) + "/sensor.lock";
  {
    auto device = std::make_unique<FakeDevice>();
    FakeDevice* fake = device.get();
    kinect2::DeviceSession session(std::move(device), lock);
    kinect2::AutoCapture auto_capture(session);

    auto_capture.reconcile({}); // idle broker must never open USB
    assert(!session.is_open() && fake->opens == 0);

    auto_capture.reconcile({2, 0, 0});  // two independent RGB clients
    assert(session.is_streaming() && session.selection().rgb);
    assert(!session.selection().ir_depth && fake->starts == 1);
    auto_capture.reconcile({1, 0, 0});  // closing one viewer does not stop RGB
    assert(session.is_streaming() && fake->starts == 1 && fake->stops == 0);

    auto_capture.reconcile({1, 1, 0});  // add IR -> physical IR+Depth group
    assert(session.is_streaming() && session.selection().rgb &&
           session.selection().ir_depth);
    assert(fake->starts == 2 && fake->stops == 1);

    // Regression: IR clients disappear while RGB clients are still active.
    // Native stop/start may blink the Kinect status LED, but we must NOT
    // close/reopen USB, release its lock, or kill remaining RGB subscribers.
    auto_capture.reconcile({1, 0, 0});
    assert(session.is_open() && session.is_streaming());
    assert(session.selection().rgb && !session.selection().ir_depth);
    assert(fake->opens == 1 && fake->closes == 0);
    assert(fake->starts == 3 && fake->stops == 2);

    auto_capture.reconcile({1, 1, 0}); // IR comes back, RGB survives
    assert(session.is_streaming() && fake->opens == 1 && fake->closes == 0);
    assert(fake->starts == 4 && fake->stops == 3);

    auto_capture.reconcile({1, 0, 1});  // switch IR -> Depth, no restart
    assert(session.is_streaming() && fake->starts == 4);
    auto_capture.reconcile({0, 0, 1});  // RGB leaves, Depth remains
    assert(session.is_streaming() && !session.selection().rgb &&
           session.selection().ir_depth && fake->starts == 5);
    auto_capture.reconcile({});         // final Depth leaves -> release USB
    assert(!session.is_open() && !session.is_streaming());
    assert(fake->closes == 1);
    assert(fake->stops == 5);

    fake->fail_open = true;
    auto_capture.reconcile({0, 1, 0});
    assert(!session.is_open() && auto_capture.last_error() == "fake_open_error");
    const int open_count = fake->opens;
    auto_capture.reconcile({0, 1, 0}); // no busy retry storms
    assert(fake->opens == open_count);
    auto_capture.reconcile({}); // zero clients resets cooldown
    assert(auto_capture.last_error().empty());
    fake->fail_open = false;
    fake->fail_start = true;
    auto_capture.reconcile({0, 1, 0});
    assert(!session.is_open() && auto_capture.last_error() == "fake_start_error");
    auto_capture.reconcile({});
    fake->fail_start = false;
    auto_capture.reconcile({0, 1, 0});
    assert(session.is_streaming() && session.selection().ir_depth);
    // Loss with unchanged subscription must not be hidden by early return.
    const int before_loss = fake->opens;
    fake->failure = kinect2::HardwareFault::reopen_required;
    auto_capture.reconcile({0, 1, 0});
    assert(!session.is_open() && !session.is_streaming());
    assert(auto_capture.last_error() == "native_reopen_required");
    auto_capture.reconcile({0, 1, 0});
    assert(fake->opens == before_loss);
    std::this_thread::sleep_for(std::chrono::milliseconds(2050));
    auto_capture.reconcile({0, 1, 0});
    assert(session.is_streaming() && fake->opens == before_loss + 1);
    assert(auto_capture.last_error().empty());

    // Reconfiguration with failed stop must not reuse the old handle.
    const int before_start = fake->starts;
    fake->fail_stop = true;
    auto_capture.reconcile({1, 1, 0});
    assert(!session.is_open() && !session.is_streaming());
    assert(fake->starts == before_start);
    assert(auto_capture.last_error() == "native_stop_failed");
    fake->fail_stop = false;
    auto_capture.reconcile({}); // no demand, no automatic reopen
    assert(!session.is_open() && fake->starts == before_start);
    assert(auto_capture.last_error().empty());
  }
  std::filesystem::remove(lock);
  std::filesystem::remove(dir);
}
