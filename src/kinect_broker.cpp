// Kinect2-Linux experimental LOCAL control broker.
// USB can only be opened with an explicitly enabled, hardware-linked build.
// Selected native streams can run only in explicit hardware mode.
// Optional native V4L2 RGB output shares this broker's USB capture.
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <nlohmann/json.hpp>
#include "core/sensor_backend.hpp"
#include "core/device_session.hpp"
#include "core/frame_hub.hpp"
#include "core/frame_sink_fanout.hpp"
#include "core/v4l2_rgb_output.hpp"
#include "core/auto_capture.hpp"
#include "core/usb_disconnect_guard.hpp"
#include "core/worker_process.hpp"
#include <memory>
#include <poll.h>
#include <vector>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#include <unordered_set>

namespace {
constexpr uint32_t MAX_CONTROL_BYTES = 65536;
volatile std::sig_atomic_t running = 1;

void stop_handler(int) { running = 0; }

// The JSON library validates UTF-8, JSON grammar and escaped Unicode.
// A callback also rejects duplicate keys at every object nesting level and
// enforces a depth limit; neither is guaranteed by default json::parse().
using json = nlohmann::json;
constexpr int MAX_JSON_DEPTH = 32;
constexpr std::uint64_t MAX_REQUEST_ID = 9999999999999999ULL;

json parse_control_json(const std::string& payload) {
  int nesting = 0;
  std::vector<std::unordered_set<std::string>> object_keys;
  auto validate = [&](int, json::parse_event_t event, json& parsed) -> bool {
    switch (event) {
      case json::parse_event_t::object_start:
        if (++nesting > MAX_JSON_DEPTH)
          throw std::runtime_error("JSON nesting too deep");
        object_keys.emplace_back();
        break;
      case json::parse_event_t::array_start:
        if (++nesting > MAX_JSON_DEPTH)
          throw std::runtime_error("JSON nesting too deep");
        break;
      case json::parse_event_t::key:
        if (object_keys.empty() ||
            !object_keys.back().insert(parsed.get<std::string>()).second)
          throw std::runtime_error("duplicate JSON object key");
        break;
      case json::parse_event_t::object_end:
        object_keys.pop_back();
        --nesting;
        break;
      case json::parse_event_t::array_end:
        --nesting;
        break;
      default: break;
    }
    return true; // Keep every field for schema validation.
  };
  return json::parse(payload, validate);
}

bool read_exact(int fd, void* dst, size_t size) {
  auto* p = static_cast<char*>(dst);
  while (size) {
    const ssize_t n = recv(fd, p, size, 0);
    if (n > 0) { p += n; size -= static_cast<size_t>(n); continue; }
    if (n < 0 && errno == EINTR && running) continue;
    return false;
  }
  return true;
}

void send_json(int fd, const std::string& body) {
  const uint32_t size = static_cast<uint32_t>(body.size());
  const uint32_t net_size = htonl(size);
  std::string wire(reinterpret_cast<const char*>(&net_size), sizeof(net_size));
  wire += body;
  const char* p = wire.data();
  size_t remaining = wire.size();
  while (remaining) {
    const ssize_t n = send(fd, p, remaining, MSG_NOSIGNAL);
    if (n > 0) { p += n; remaining -= static_cast<size_t>(n); continue; }
    if (n < 0 && errno == EINTR && running) continue;
    return;
  }
}

void handle_client(int fd, const kinect2::SensorBackend& backend,
                   kinect2::DeviceSession* device_session,
                   kinect2::WorkerProcess* worker_process,
                   kinect2::FrameHub* frame_hub,
                   kinect2::V4l2RgbOutput* v4l2_rgb,
                   kinect2::AutoCapture* auto_capture) {
  struct ucred peer {};
  socklen_t size = sizeof(peer);
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 ||
      size != sizeof(peer) || peer.uid != geteuid()) return;
  timeval timeout {2, 0};
  if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0) return;
  if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0) return;
  uint32_t net_length;
  if (!read_exact(fd, &net_length, sizeof(net_length))) return;
  const uint32_t length = ntohl(net_length);
  if (length == 0 || length > MAX_CONTROL_BYTES) return;
  std::string data(length, '\0');
  if (!read_exact(fd, data.data(), length)) return;
  json request;
  try { request = parse_control_json(data); }
  catch (const std::exception&) { return; }

  if (!request.is_object() || !request.contains("protocol_version") ||
      !request["protocol_version"].is_number_unsigned() ||
      request["protocol_version"].get<std::uint64_t>() != 1) return;

  if (!request.contains("request_id") ||
      !request["request_id"].is_number_unsigned()) return;
  const auto request_id = request["request_id"].get<std::uint64_t>();
  if (request_id > MAX_REQUEST_ID) return;

  if (!request.contains("params") || !request["params"].is_object() ||
      !request.contains("op") || !request["op"].is_string()) return;

  json response = {{"protocol_version", 1},
                   {"request_id", request_id}};
  const std::string op = request["op"].get<std::string>();
  if (op == "ping") {
    response["ok"] = true;
    response["result"] = {{"pong", true}};
  } else if (op == "get_status") {
    // "open" describes an acquired handle, NOT an active or healthy stream.
    const auto discovery = backend.discover();
    const bool opened = device_session && device_session->is_open();
    const bool streaming = device_session && device_session->is_streaming();
    const auto selected = device_session ? device_session->selection() :
                                           kinect2::StreamSelection{};
    const auto counters = device_session ? device_session->counters() :
                                           kinect2::StreamCounters{};
    const auto viewers = frame_hub ? frame_hub->subscriptions() :
                                     kinect2::SubscriptionCounts{};
    response["ok"] = true;
    response["result"] = {
      {"state", !device_session ? "unavailable" :
                        (streaming ? "streaming" : (opened ? "open" : "idle"))},
      {"sensor_open", opened},
      {"streaming", streaming}, // active capture configuration, not health proof
      {"device_control_enabled", device_session != nullptr},
#ifdef KINECT2_WITH_K2CORE
      {"hardware_engine", device_session ? "k2core-0.3" : "disabled"},
#else
      {"hardware_engine", device_session ? "legacy" : "disabled"},
#endif
      {"hardware_fault", device_session ? kinect2::fault_code(device_session->fault()) : ""},
      {"frame_preview", {{"enabled", frame_hub != nullptr},
                         {"subscribers", viewers.total()},
                         {"rgb", viewers.rgb}, {"ir", viewers.ir},
                         {"depth", viewers.depth},
                         {"mode", auto_capture ? "automatic" : "manual"},
                         {"last_error", auto_capture ? auto_capture->last_error() : ""}}},
      {"v4l2_rgb", {{"enabled", v4l2_rgb != nullptr},
                     {"ready", v4l2_rgb && v4l2_rgb->active()},
                     {"streaming_clients", v4l2_rgb ? v4l2_rgb->viewers() : 0},
                     {"frames", v4l2_rgb ? v4l2_rgb->frames_written() : 0},
                     {"dropped", v4l2_rgb ? v4l2_rgb->drops() : 0},
                     {"last_error", v4l2_rgb ? v4l2_rgb->last_error() : ""}}},
      {"worker", {{"enabled", worker_process != nullptr},
                  {"pid", worker_process ? worker_process->pid() : 0},
                  {"healthy", worker_process && worker_process->ping()}}},
      {"reason", !device_session ? "sensor_backend_not_implemented" :
                  (auto_capture ? "automatic_subscriber_capture" :
                   (frame_hub ? "experimental_frame_preview" :
                                "frame_transport_not_implemented"))},
      {"selected", {{"rgb", selected.rgb}, {"ir_depth", selected.ir_depth}}},
      {"frame_counts", {{"rgb", counters.rgb_frames},
                        {"ir", counters.ir_frames},
                        {"depth", counters.depth_frames}}},
      {"sequence_gaps", {{"rgb", counters.rgb_seq_gaps},
                         {"ir", counters.ir_seq_gaps},
                         {"depth", counters.depth_seq_gaps}}},
      {"usb_detection", {{"source", "sysfs"},
                         {"scan_ok", discovery.scan_ok},
                         {"device_count", discovery.devices.size()}}}
    };
  } else if (op == "start_streams" || op == "stop_streams") {
    // In auto mode one client must never stop USB for other subscribers.
    if (auto_capture) {
      response["ok"] = false;
      response["error"] = {{"code", "managed_by_subscribers"}};
      send_json(fd, response.dump());
      return;
    }
    const auto& params = request["params"];
    if (!device_session) {
      response["ok"] = false;
      response["error"] = {{"code", "device_control_disabled"}};
    } else if (op == "start_streams") {
      if (params.size() != 2 || !params.contains("rgb") ||
          !params.contains("ir_depth") || !params["rgb"].is_boolean() ||
          !params["ir_depth"].is_boolean()) {
        response["ok"] = false;
        response["error"] = {{"code", "invalid_arguments"}};
      } else {
        const kinect2::StreamSelection selected{
          params["rgb"].get<bool>(), params["ir_depth"].get<bool>()};
        const auto result = device_session->start_streams(selected);
        response["ok"] = result.ok;
        if (result.ok) {
          response["result"] = {{"state", "streaming"}, {"streaming", true},
                                {"selected", {{"rgb", selected.rgb},
                                              {"ir_depth", selected.ir_depth}}}};
        } else {
          response["error"] = {{"code", result.code}};
        }
      }
    } else if (!params.empty()) {
      response["ok"] = false;
      response["error"] = {{"code", "invalid_arguments"}};
    } else {
      const auto fault = device_session->stop_streams();
      response["ok"] = fault == kinect2::HardwareFault::none;
      if (fault == kinect2::HardwareFault::none)
        response["result"] = {{"streaming", false}};
      else
        response["error"] = {{"code", kinect2::fault_code(fault)}};
    }
  } else if (op == "open_device" || op == "close_device") {
    if (auto_capture) {
      response["ok"] = false;
      response["error"] = {{"code", "managed_by_subscribers"}};
      send_json(fd, response.dump());
      return;
    }
    if (!request["params"].empty()) {
      response["ok"] = false;
      response["error"] = {{"code", "invalid_arguments"}};
    } else if (!device_session) {
      response["ok"] = false;
      response["error"] = {{"code", "device_control_disabled"}};
    } else if (op == "open_device") {
      const auto result = device_session->open();
      response["ok"] = result.ok;
      if (result.ok) {
        response["result"] = {{"state", "open"}, {"sensor_open", true},
                              {"streaming", false}};
      } else {
        response["error"] = {{"code", result.code}};
      }
    } else {
      device_session->close(); // Idempotent; safe even after failed open.
      response["ok"] = true;
      response["result"] = {{"state", "idle"}, {"sensor_open", false},
                            {"streaming", false}};
    }
  } else if (op == "list_devices") {
    // Identification metadata only. Do not include serials or claim the USB interface.
    const auto discovery = backend.discover();
    json devices = json::array();
    for (const auto& device : discovery.devices) {
      devices.push_back({{"sysfs_name", device.sysfs_name},
                         {"vendor_id", "045e"}, {"product_id", "02c4"}});
    }
    response["ok"] = true;
    response["result"] = {{"source", "sysfs"}, {"scan_ok", discovery.scan_ok},
                          {"devices", std::move(devices)}};
  } else {
    response["ok"] = false;
    response["error"] = {{"code", "unknown_operation"},
                         {"message", "Unsupported control operation"}};
  }
  send_json(fd, response.dump());
}

bool valid_private_parent(const std::string& path) {
  if (path.empty() || path[0] != '/' || path.size() >= sizeof(sockaddr_un::sun_path))
    return false;
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos || slash == path.size() - 1) return false;
  const std::string parent = slash == 0 ? "/" : path.substr(0, slash);
  struct stat st {};
  // Refuse symlink at immediate parent; private directory must belong to us.
  return lstat(parent.c_str(), &st) == 0 && S_ISDIR(st.st_mode) &&
         st.st_uid == geteuid() && (st.st_mode & 077) == 0;
}

void unlink_control_socket_if_owned(const std::string& path,
                                    const struct stat& created) noexcept {
  // Both regular shutdown and emergency USB-loss exit protect foreign paths.
  struct stat current {};
  if (::lstat(path.c_str(), &current) == 0 && S_ISSOCK(current.st_mode) &&
      current.st_dev == created.st_dev && current.st_ino == created.st_ino)
    (void)::unlink(path.c_str());
}

} // namespace

int main(int argc, char** argv) {
  std::string path;
  bool allow_device_control = false;
  bool enable_frame_preview = false;
  bool auto_streams = false;
  bool enable_v4l2_rgb = false;
  std::string worker_executable;
  if (argc == 2 && std::string_view(argv[1]) == "--help") {
    std::cout << "Usage: kinect2-broker [--socket PATH] [--allow-device-control] [--worker /ABS/PATH] [--frame-preview] [--auto-streams] [--v4l2-rgb]\n"
                 "Device control requires a separate --with-hardware build.\n";
    return 0;
  }
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (arg == "--socket" && i + 1 < argc && path.empty()) path = argv[++i];
    else if (arg == "--allow-device-control" && !allow_device_control)
      allow_device_control = true;
    else if (arg == "--frame-preview" && !enable_frame_preview)
      enable_frame_preview = true;
    else if (arg == "--auto-streams" && !auto_streams)
      auto_streams = true;
    else if (arg == "--v4l2-rgb" && !enable_v4l2_rgb)
      enable_v4l2_rgb = true;
    else if (arg == "--worker" && worker_executable.empty() && i + 1 < argc)
      worker_executable = argv[++i];
    else {
      std::cerr << "Usage: kinect2-broker [--socket PATH] [--allow-device-control]\n";
      return 2;
    }
  }
  if (enable_v4l2_rgb && !auto_streams) {
    std::cerr << "--v4l2-rgb requires --auto-streams (one USB owner).\n";
    return 2;
  }
  if (auto_streams && !enable_frame_preview) {
    std::cerr << "--auto-streams requires --frame-preview and hardware control.\n";
    return 2;
  }
  if (enable_frame_preview && !allow_device_control) {
    std::cerr << "--frame-preview requires --allow-device-control.\n";
    return 2;
  }
  const char* runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (path.empty() && runtime_dir)
    path = std::string(runtime_dir) + "/kinect2-broker.sock";

  std::unique_ptr<kinect2::DeviceSession> device_session;
  if (allow_device_control) {
    auto hardware = kinect2::make_hardware_device();
    if (!hardware) {
      std::cerr << "Hardware support is not compiled in. Rebuild with --with-hardware.\n";
      return 2;
    }
    if (!runtime_dir || !*runtime_dir) {
      std::cerr << "XDG_RUNTIME_DIR is required for the shared sensor lock.\n";
      return 2;
    }
    device_session = std::make_unique<kinect2::DeviceSession>(
        std::move(hardware), std::string(runtime_dir) + "/kinect2-sensor.lock");
  }
  if (!valid_private_parent(path)) {
    std::cerr << "Socket path requires a private 0700 directory owned by current user.\n";
    return 2;
  }
  if (path.find('\0') != std::string::npos) return 2;
  // Never unlink an existing path: it could belong to another active service.
  struct stat existing {};
  if (lstat(path.c_str(), &existing) == 0 || errno != ENOENT) {
    std::cerr << "Socket path already exists (or cannot be inspected): " << path << '\n';
    return 2;
  }
  struct sigaction sa {};
  sa.sa_handler = stop_handler;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  // Spawn before creating the broker listener or opening USB. The child gets
  // only one private IPC descriptor and is never a second sensor owner.
  std::unique_ptr<kinect2::WorkerProcess> worker_process;
  if (!worker_executable.empty()) {
    worker_process = std::make_unique<kinect2::WorkerProcess>();
    if (!worker_process->start(worker_executable)) {
      std::cerr << "Cannot start supervised worker (verify absolute owned executable).\n";
      return 2;
    }
  }
  const mode_t old_mask = umask(0077);
  const int server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (server < 0) { umask(old_mask); perror("socket"); return 1; }
  sockaddr_un addr {};
  addr.sun_family = AF_UNIX;
  std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
  const bool bound = bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
  umask(old_mask);
  if (!bound || chmod(path.c_str(), 0600) != 0 || listen(server, 8) != 0) {
    perror("bind/chmod/listen"); close(server);
    if (bound) unlink(path.c_str());
    return 1;
  }
  struct stat created {};
  if (lstat(path.c_str(), &created) != 0 || !S_ISSOCK(created.st_mode) ||
      created.st_uid != geteuid() || (created.st_mode & 077) != 0) {
    std::cerr << "Unsafe socket permissions.\n";
    close(server); unlink(path.c_str()); return 1;
  }
  std::unique_ptr<kinect2::FrameHub> frame_hub;
  if (enable_frame_preview) {
    frame_hub = std::make_unique<kinect2::FrameHub>();
    const std::string frame_path = std::string(runtime_dir) + "/kinect2-frames.sock";
    if (!frame_hub->start(frame_path)) {
      std::cerr << "Cannot create private frame-preview socket: " << frame_path << '\n';
      close(server);
      unlink(path.c_str()); // Verified inode created by this process above.
      return 2;
    }
    std::cout << "Experimental frame preview socket: " << frame_path << '\n';
  }
  std::unique_ptr<kinect2::V4l2RgbOutput> v4l2_rgb;
  if (enable_v4l2_rgb) {
    v4l2_rgb = std::make_unique<kinect2::V4l2RgbOutput>();
    if (!v4l2_rgb->start()) {
      std::cerr << "Cannot start in-process RGB V4L2 output: "
                << v4l2_rgb->last_error() << '\n'
                << "Stop the legacy kinect2-rgb-webcam.service before enabling "
                   "the broker's V4L2 mode.\n";
      ::close(server);
      ::unlink(path.c_str());
      return 2;
    }
  }
  std::unique_ptr<kinect2::FrameFanout> fanout;
  if (frame_hub) {
    fanout = std::make_unique<kinect2::FrameFanout>(
        *frame_hub, v4l2_rgb.get());
    device_session->set_frame_sink(fanout.get());
  }
  std::unique_ptr<kinect2::AutoCapture> auto_capture;
  if (auto_streams) auto_capture = std::make_unique<kinect2::AutoCapture>(*device_session);
  kinect2::SysfsSensorBackend sensor_backend;
#ifndef KINECT2_WITH_K2CORE
  kinect2::UsbDisconnectGuard usb_disconnect_guard;
#endif
  std::cout << "Kinect2 broker control socket ready: " << path
            << (device_session ? " (hardware control enabled; capture opt-in)\n" :
                                  " (read-only sysfs discovery; hardware control disabled)\n")
            << std::flush;
  while (running) {
#ifndef KINECT2_WITH_K2CORE
    if (auto_capture && device_session) {
      // Before reconciling subscriber departures (which calls the native
      // stop/close on this control thread), check whether the *live* USB
      // handle has lost its physical device. Pinned libfreenect2's
      // TransferPool::cancel() can wait without a timeout after unplug.
      //
      // Never call its teardown on a known-lost handle: remove only our own
      // endpoint names, then exit with failure. The OS releases libusb fds,
      // the sensor lock, and client connections. systemd --user restarts an
      // enabled broker via Restart=on-failure; clients must reconnect.
      const auto discovered = sensor_backend.discover();
      if (usb_disconnect_guard.lost_device(
              device_session->is_streaming(), discovered.scan_ok,
              discovered.devices.size())) {
        std::cerr << "FATAL: active Kinect USB disappeared; skipping unsafe "
                     "native teardown, restarting broker process. "
                     "Frame clients must reconnect.\n" << std::flush;
        if (frame_hub) frame_hub->unlink_endpoint_for_exit();
        unlink_control_socket_if_owned(path, created);
        ::_exit(75); // No C++ cleanup: libfreenect2::stop may never return.
      }
    }
#else
    // K2Core exposes observed transport faults and a tested local drain.
    // AutoCapture handles close/retry on the owner below; manual mode
    // closes but never starts capture without a new client request.
    if (!auto_capture && device_session) {
      const auto fault = device_session->fault();
      if (fault != kinect2::HardwareFault::none) {
        std::cerr << "K2Core session fault: " << kinect2::fault_code(fault) << '\n';
        device_session->close();
      }
    }
#endif
    if (frame_hub) {
      // The FrameHub and USB session never call into each other. The broker
      // thread is the sole owner of all potentially blocking USB operations.
      frame_hub->reap_disconnected();
      if (auto_capture) {
        auto wanted = frame_hub->subscriptions();
        // Count each active Firefox/OBS webcam reader as RGB demand,
        // without pretending it is an SDK Unix socket subscriber.
        if (v4l2_rgb && v4l2_rgb->active())
          wanted.rgb += v4l2_rgb->viewers();
        auto_capture->reconcile(wanted);
      }
    }
    pollfd event{server, POLLIN, 0};
    const int ready = ::poll(&event, 1, 100);
    if (ready < 0 && errno == EINTR) continue;
    if (ready == 0) continue;
    if (ready < 0 || (event.revents & (POLLNVAL | POLLERR))) {
      perror("control poll"); break;
    }
    if (!(event.revents & POLLIN)) continue;
    const int client = accept4(server, nullptr, nullptr, SOCK_CLOEXEC);
    if (client < 0) {
      if (errno == EINTR || errno == EAGAIN) continue;
      perror("accept"); break;
    }
    handle_client(client, sensor_backend, device_session.get(),
                  worker_process.get(), frame_hub.get(), v4l2_rgb.get(),
                  auto_capture.get());
    close(client);
  }
  auto_capture.reset();
  worker_process.reset(); // Gracefully stop/reap child before broker exits.
  device_session.reset(); // Join capture pumps BEFORE destroying sinks.
  fanout.reset();
  v4l2_rgb.reset();
  frame_hub.reset();
  close(server);
  unlink_control_socket_if_owned(path, created);
  return 0;
}
