#pragma once

// Microphone capture backends (step 23.1). Capture is independent of pitch
// detection: a backend only delivers mono float PCM blocks with monotonic
// capture timestamps. Threads, bounded buffers and the detector are wired
// together by the C ABI layer.
//
// Backends are loaded at run time (dlopen), so the engine keeps no link-time
// dependency on a sound system and still loads where none is present:
//   Linux    PulseAudio simple API (also PipeWire's pulse service, WSLg)
//   Android  AAudio (API 26+); RECORD_AUDIO must be granted by the app
// Other platforms report "unsupported".

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace navasync::audio {

struct CaptureConfig {
  int sample_rate = 48000;   ///< requested; the backend reports the actual rate
  int block_frames = 512;    ///< frames per read
  std::string device_id;     ///< empty = system default
  /// Ask for an input path without speech processing (AGC, noise
  /// suppression, echo cancellation) where the platform allows it.
  bool unprocessed = true;
};

struct InputDevice {
  std::string id;
  std::string name;
  bool is_default = false;
};

class CaptureBackend {
 public:
  virtual ~CaptureBackend() = default;
  virtual const char* name() const noexcept = 0;
  /// Opens and starts the stream. False with `error` set on failure.
  virtual bool open(const CaptureConfig& config, std::string& error) = 0;
  virtual int sampleRate() const noexcept = 0;
  /// Reads up to `frames` samples (blocking for at most ~200 ms). Returns the
  /// number read (0 on timeout) or −1 when the stream failed or was
  /// disconnected (`error` set). `timestamp_ns` receives the steady-clock
  /// time of the first sample's capture.
  virtual int read(float* out, int frames, int64_t& timestamp_ns, std::string& error) = 0;
  /// Input latency reported by the platform in ms, −1 when unknown.
  virtual double latencyMs() noexcept = 0;
  /// Description of the input processing obtained ("unprocessed", ...).
  virtual std::string inputPath() const { return "default"; }
  virtual void close() noexcept = 0;
};

/// The platform backend, or nullptr when this platform has none.
std::unique_ptr<CaptureBackend> makePlatformCaptureBackend();
/// True when a capture backend exists for this platform (the device or the
/// permission may still be unavailable).
bool platformCaptureSupported() noexcept;
/// Name of the platform backend ("pulseaudio", "aaudio", "none").
const char* platformCaptureName() noexcept;
/// Input devices the backend can enumerate (Linux). Empty when enumeration
/// is not available here (Android enumerates through the Java AudioManager).
std::vector<InputDevice> listInputDevices();

/// Steady-clock time in ns (the clock of all capture timestamps).
int64_t steadyNowNs() noexcept;

}  // namespace navasync::audio
