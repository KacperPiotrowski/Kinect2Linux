#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <vector>

namespace kinect2 {

// Exactly one USB capture; viewers receive immutable snapshots by fd passing.
// The wire protocol is experimental and intentionally separate from JSON IPC.
enum class FrameKind : std::uint8_t { rgb = 1, ir = 2, depth = 3, xyz = 4 };

struct SubscriptionCounts {
  std::size_t rgb = 0;
  std::size_t ir = 0;
  std::size_t depth = 0;
  std::size_t xyz = 0;
  [[nodiscard]] std::size_t total() const noexcept { return rgb + ir + depth + xyz; }
};

class FrameSink {
 public:
  virtual ~FrameSink() = default;
  virtual bool wants_xyz() const noexcept { return false; }
  virtual void publish(FrameKind kind, const std::uint8_t* bytes,
                       std::uint32_t width, std::uint32_t height,
                       std::uint32_t bytes_per_pixel,
                       std::uint32_t sequence) noexcept = 0;
};

class FrameHub final : public FrameSink {
 public:
  FrameHub() = default;
  ~FrameHub() override;
  FrameHub(const FrameHub&) = delete;
  FrameHub& operator=(const FrameHub&) = delete;

  // Path parent must be a current-user 0700 directory; no unlink of old sockets.
  bool start(const std::string& path) noexcept;
  void stop() noexcept;
  // Emergency USB-loss path only: remove this process's own socket pathname
  // without joining threads or touching the still-running USB frame publisher.
  // The caller must immediately _exit() (never resume running after this).
  void unlink_endpoint_for_exit() noexcept;
  void publish(FrameKind kind, const std::uint8_t* bytes,
               std::uint32_t width, std::uint32_t height,
               std::uint32_t bytes_per_pixel,
               std::uint32_t sequence) noexcept override;

  bool wants_xyz() const noexcept override;
  [[nodiscard]] std::size_t subscriber_count() const noexcept;
  [[nodiscard]] SubscriptionCounts subscriptions() const noexcept;
  // Reap disconnected viewers even if their stream has no new frames.
  // Call from the broker loop; never stops or opens USB in FrameHub threads.
  void reap_disconnected() noexcept;

 private:
  struct Client {
    int fd;
    FrameKind kind;
  };
  void accept_loop() noexcept;

  mutable std::mutex mutex_;
  std::vector<Client> clients_;
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
  std::string socket_path_;
  int server_fd_ = -1;
  dev_t socket_dev_ = 0;
  ino_t socket_ino_ = 0;
};

} // namespace kinect2
