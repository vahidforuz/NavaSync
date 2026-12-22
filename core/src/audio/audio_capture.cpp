#include "navasync/audio/audio_capture.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <dlfcn.h>
#endif

namespace navasync::audio {

int64_t steadyNowNs() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

namespace {

#if defined(__ANDROID__)

// --- Android: AAudio ------------------------------------------------------------
//
// Loaded at run time like the metronome's output stream. A blocking read
// with a 200 ms timeout runs on the capture thread (no work happens in an
// audio callback). The UNPROCESSED input preset (API 28) disables AGC, noise
// suppression and echo cancellation where the device supports it; otherwise
// VOICE_RECOGNITION, which Android also specifies without AGC, is used.
constexpr int32_t kDirectionInput = 1;
constexpr int32_t kFormatI16 = 1;
constexpr int32_t kFormatFloat = 2;
constexpr int32_t kPerformanceLowLatency = 12;
constexpr int32_t kPresetVoiceRecognition = 6;
constexpr int32_t kPresetUnprocessed = 9;
constexpr int32_t kClockMonotonic = 1;

class AAudioCapture final : public CaptureBackend {
 public:
  ~AAudioCapture() override { close(); }
  const char* name() const noexcept override { return "aaudio"; }

  bool open(const CaptureConfig& config, std::string& error) override {
    library_ = dlopen("libaaudio.so", RTLD_NOW | RTLD_LOCAL);
    if (!library_) {
      error = "AAudio is not available (Android 8.0 or later is required)";
      return false;
    }
    const bool ok = load(create_builder_, "AAudio_createStreamBuilder") &&
                    load(set_direction_, "AAudioStreamBuilder_setDirection") &&
                    load(set_rate_, "AAudioStreamBuilder_setSampleRate") &&
                    load(set_channels_, "AAudioStreamBuilder_setChannelCount") &&
                    load(set_format_, "AAudioStreamBuilder_setFormat") &&
                    load(set_performance_, "AAudioStreamBuilder_setPerformanceMode") &&
                    load(set_device_, "AAudioStreamBuilder_setDeviceId") &&
                    load(open_stream_, "AAudioStreamBuilder_openStream") &&
                    load(delete_builder_, "AAudioStreamBuilder_delete") &&
                    load(request_start_, "AAudioStream_requestStart") &&
                    load(request_stop_, "AAudioStream_requestStop") &&
                    load(close_stream_, "AAudioStream_close") &&
                    load(get_rate_, "AAudioStream_getSampleRate") &&
                    load(get_format_, "AAudioStream_getFormat") &&
                    load(get_channels_, "AAudioStream_getChannelCount") &&
                    load(read_, "AAudioStream_read") &&
                    load(frames_read_, "AAudioStream_getFramesRead") &&
                    load(timestamp_, "AAudioStream_getTimestamp");
    if (!ok) {
      error = "AAudio functions are missing";
      close();
      return false;
    }
    set_preset_ = reinterpret_cast<SetInt>(dlsym(library_, "AAudioStreamBuilder_setInputPreset"));  // API 28
    get_buffer_size_ = reinterpret_cast<StreamInt>(dlsym(library_, "AAudioStream_getBufferSizeInFrames"));
    int device = 0;
    if (!config.device_id.empty()) {
      try {
        device = std::stoi(config.device_id);
      } catch (...) {
        device = 0;
      }
    }
    // Most specific first; fall back when a device refuses a combination.
    const int32_t presets[] = {config.unprocessed ? kPresetUnprocessed : 0, kPresetVoiceRecognition, 0};
    const int32_t formats[] = {kFormatFloat, kFormatI16};
    int32_t result = -1;
    for (int32_t preset : presets) {
      if (preset != 0 && !set_preset_) continue;
      for (int32_t format : formats) {
        result = tryOpen(config, device, preset, format);
        if (result == 0) {
          preset_ = preset;
          goto opened;
        }
      }
    }
    error = "the microphone could not be opened (AAudio error " + std::to_string(result) +
            "); check the microphone permission";
    close();
    return false;
  opened:
    rate_ = get_rate_(stream_);
    format_ = get_format_(stream_);
    channels_ = std::max(1, get_channels_(stream_));
    if (request_start_(stream_) != 0) {
      error = "the microphone stream could not be started";
      close();
      return false;
    }
    return true;
  }

  int sampleRate() const noexcept override { return rate_; }

  int read(float* out, int frames, int64_t& timestamp_ns, std::string& error) override {
    if (!stream_) {
      error = "the stream is closed";
      return -1;
    }
    const size_t needed = static_cast<size_t>(frames) * static_cast<size_t>(channels_);
    if (format_ == kFormatFloat) {
      scratch_f_.resize(needed);
    } else {
      scratch_i_.resize(needed);
    }
    const int64_t first = frames_read_(stream_);
    void* buffer = format_ == kFormatFloat ? static_cast<void*>(scratch_f_.data()) : scratch_i_.data();
    const int32_t n = read_(stream_, buffer, frames, 200'000'000LL);
    if (n < 0) {
      error = n == -899 ? "the microphone was disconnected or taken by another app"
                        : "microphone read failed (AAudio error " + std::to_string(n) + ")";
      return -1;
    }
    for (int i = 0; i < n; ++i) {
      double sum = 0.0;
      for (int c = 0; c < channels_; ++c) {
        const size_t k = static_cast<size_t>(i) * channels_ + c;
        sum += format_ == kFormatFloat ? scratch_f_[k] : scratch_i_[k] / 32768.0;
      }
      out[i] = static_cast<float>(sum / channels_);
    }
    int64_t position = 0, time_ns = 0;
    if (timestamp_(stream_, kClockMonotonic, &position, &time_ns) == 0 && rate_ > 0) {
      timestamp_ns = time_ns + (first - position) * 1'000'000'000LL / rate_;
    } else {
      timestamp_ns = steadyNowNs() - static_cast<int64_t>(n) * 1'000'000'000LL / std::max(1, rate_);
    }
    return n;
  }

  double latencyMs() noexcept override {
    if (!stream_ || !get_buffer_size_ || rate_ <= 0) return -1.0;
    return 1000.0 * get_buffer_size_(stream_) / rate_;
  }

  std::string inputPath() const override {
    return preset_ == kPresetUnprocessed       ? "unprocessed"
           : preset_ == kPresetVoiceRecognition ? "voice recognition (no AGC)"
                                                : "default";
  }

  void close() noexcept override {
    if (stream_) {
      if (request_stop_) request_stop_(stream_);
      if (close_stream_) close_stream_(stream_);
    }
    stream_ = nullptr;
    if (library_) dlclose(library_);
    library_ = nullptr;
  }

 private:
  using CreateBuilder = int32_t (*)(void**);
  using SetInt = void (*)(void*, int32_t);
  using OpenStream = int32_t (*)(void*, void**);
  using StreamCall = int32_t (*)(void*);
  using StreamInt = int32_t (*)(void*);
  using Read = int32_t (*)(void*, void*, int32_t, int64_t);
  using Frames = int64_t (*)(void*);
  using Timestamp = int32_t (*)(void*, int32_t, int64_t*, int64_t*);

  template <typename F>
  bool load(F& f, const char* symbol) {
    f = reinterpret_cast<F>(dlsym(library_, symbol));
    return f != nullptr;
  }

  int32_t tryOpen(const CaptureConfig& config, int device, int32_t preset, int32_t format) {
    void* builder = nullptr;
    if (create_builder_(&builder) != 0 || !builder) return -1;
    set_direction_(builder, kDirectionInput);
    set_rate_(builder, config.sample_rate);
    set_channels_(builder, 1);
    set_format_(builder, format);
    set_performance_(builder, kPerformanceLowLatency);
    if (device > 0) set_device_(builder, device);
    if (preset != 0 && set_preset_) set_preset_(builder, preset);
    void* stream = nullptr;
    const int32_t result = open_stream_(builder, &stream);
    delete_builder_(builder);
    if (result != 0 || !stream) return result != 0 ? result : -1;
    stream_ = stream;
    return 0;
  }

  void* library_ = nullptr;
  void* stream_ = nullptr;
  int rate_ = 0, channels_ = 1;
  int32_t format_ = kFormatFloat, preset_ = 0;
  std::vector<float> scratch_f_;
  std::vector<int16_t> scratch_i_;
  CreateBuilder create_builder_ = nullptr;
  SetInt set_direction_ = nullptr, set_rate_ = nullptr, set_channels_ = nullptr, set_format_ = nullptr,
         set_performance_ = nullptr, set_device_ = nullptr, set_preset_ = nullptr;
  OpenStream open_stream_ = nullptr;
  StreamCall delete_builder_ = nullptr, request_start_ = nullptr, request_stop_ = nullptr, close_stream_ = nullptr;
  StreamInt get_rate_ = nullptr, get_format_ = nullptr, get_channels_ = nullptr, get_buffer_size_ = nullptr;
  Read read_ = nullptr;
  Frames frames_read_ = nullptr;
  Timestamp timestamp_ = nullptr;
};

#elif defined(__linux__)

// --- Linux: PulseAudio ------------------------------------------------------------
//
// The simple API records 32-bit float mono at the requested rate (the
// server resamples). The fragment size equals one block, which bounds the
// server-side buffering. PulseAudio applies no AGC or noise suppression to a
// plain source unless module-echo-cancel is configured as the default source.
struct PulseSpec {
  int format;
  uint32_t rate;
  uint8_t channels;
};
struct PulseBuffer {
  uint32_t maxlength, tlength, prebuf, minreq, fragsize;
};
constexpr int kPaSampleFloat32Le = 5;
constexpr int kPaStreamRecord = 2;

class PulseCapture final : public CaptureBackend {
 public:
  ~PulseCapture() override { close(); }
  const char* name() const noexcept override { return "pulseaudio"; }

  bool open(const CaptureConfig& config, std::string& error) override {
    library_ = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!library_) {
      error = "PulseAudio (libpulse-simple.so.0) is not installed";
      return false;
    }
    create_ = reinterpret_cast<New>(dlsym(library_, "pa_simple_new"));
    read_ = reinterpret_cast<Read>(dlsym(library_, "pa_simple_read"));
    free_ = reinterpret_cast<Free>(dlsym(library_, "pa_simple_free"));
    latency_ = reinterpret_cast<Latency>(dlsym(library_, "pa_simple_get_latency"));
    strerror_ = reinterpret_cast<StrError>(dlsym(library_, "pa_strerror"));
    if (!create_ || !read_ || !free_ || !latency_) {
      error = "PulseAudio functions are missing";
      close();
      return false;
    }
    rate_ = config.sample_rate;
    const PulseSpec spec{kPaSampleFloat32Le, static_cast<uint32_t>(rate_), 1};
    const uint32_t fragment = static_cast<uint32_t>(sizeof(float)) * static_cast<uint32_t>(config.block_frames);
    const PulseBuffer buffer{UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, fragment};
    int code = 0;
    stream_ = create_(nullptr, "MaestroVision", kPaStreamRecord,
                      config.device_id.empty() ? nullptr : config.device_id.c_str(), "Pitch detection", &spec,
                      nullptr, &buffer, &code);
    if (!stream_) {
      error = std::string("the microphone could not be opened: ") +
              (strerror_ ? strerror_(code) : ("PulseAudio error " + std::to_string(code)).c_str());
      close();
      return false;
    }
    return true;
  }

  int sampleRate() const noexcept override { return rate_; }

  int read(float* out, int frames, int64_t& timestamp_ns, std::string& error) override {
    int code = 0;
    if (read_(stream_, out, sizeof(float) * static_cast<size_t>(frames), &code) < 0) {
      error = std::string("microphone read failed: ") +
              (strerror_ ? strerror_(code) : ("PulseAudio error " + std::to_string(code)).c_str());
      return -1;
    }
    // The newest sample is `latency` old; the first one a block older.
    const int64_t now = steadyNowNs();
    int lcode = 0;
    const uint64_t queued_us = latency_(stream_, &lcode);
    const int64_t queued_ns = lcode == 0 && queued_us != UINT64_MAX ? static_cast<int64_t>(queued_us) * 1000 : 0;
    last_latency_ms_ = lcode == 0 && queued_us != UINT64_MAX ? queued_us / 1000.0 : -1.0;
    timestamp_ns = now - queued_ns - static_cast<int64_t>(frames) * 1'000'000'000LL / std::max(1, rate_);
    return frames;
  }

  double latencyMs() noexcept override { return last_latency_ms_; }
  std::string inputPath() const override { return "PulseAudio source (no processing unless configured)"; }

  void close() noexcept override {
    if (stream_ && free_) free_(stream_);
    stream_ = nullptr;
    if (library_) dlclose(library_);
    library_ = nullptr;
  }

 private:
  using New = void* (*)(const char*, const char*, int, const char*, const char*, const PulseSpec*, const void*,
                        const PulseBuffer*, int*);
  using Read = int (*)(void*, void*, size_t, int*);
  using Free = void (*)(void*);
  using Latency = uint64_t (*)(void*, int*);
  using StrError = const char* (*)(int);
  void* library_ = nullptr;
  void* stream_ = nullptr;
  int rate_ = 48000;
  double last_latency_ms_ = -1.0;
  New create_ = nullptr;
  Read read_ = nullptr;
  Free free_ = nullptr;
  Latency latency_ = nullptr;
  StrError strerror_ = nullptr;
};

// Source enumeration with the asynchronous libpulse API, driven by a private
// main loop for at most two seconds. Only the leading fields of the
// introspection structs are read; their layout is fixed by the PulseAudio ABI.
struct PaSourceInfoHead {
  const char* name;
  uint32_t index;
  const char* description;
};
struct PaServerInfoHead {
  const char* user_name;
  const char* host_name;
  const char* server_version;
  const char* server_name;
  PulseSpec sample_spec;
  const char* default_sink_name;
  const char* default_source_name;
};

std::vector<InputDevice> listPulseSources() {
  std::vector<InputDevice> out;
  void* lib = dlopen("libpulse.so.0", RTLD_NOW | RTLD_LOCAL);
  if (!lib) return out;
  using MainloopNew = void* (*)();
  using MainloopApi = void* (*)(void*);
  using MainloopIterate = int (*)(void*, int, int*);
  using MainloopFree = void (*)(void*);
  using ContextNew = void* (*)(void*, const char*);
  using ContextConnect = int (*)(void*, const char*, int, const void*);
  using ContextState = int (*)(void*);
  using ContextVoid = void (*)(void*);
  using SourceCb = void (*)(void*, const PaSourceInfoHead*, int, void*);
  using ServerCb = void (*)(void*, const PaServerInfoHead*, void*);
  using GetSources = void* (*)(void*, SourceCb, void*);
  using GetServer = void* (*)(void*, ServerCb, void*);
  using OperationState = int (*)(void*);
  using OperationUnref = void (*)(void*);
  auto sym = [&](const char* s) { return dlsym(lib, s); };
  auto ml_new = reinterpret_cast<MainloopNew>(sym("pa_mainloop_new"));
  auto ml_api = reinterpret_cast<MainloopApi>(sym("pa_mainloop_get_api"));
  auto ml_iterate = reinterpret_cast<MainloopIterate>(sym("pa_mainloop_iterate"));
  auto ml_free = reinterpret_cast<MainloopFree>(sym("pa_mainloop_free"));
  auto ctx_new = reinterpret_cast<ContextNew>(sym("pa_context_new"));
  auto ctx_connect = reinterpret_cast<ContextConnect>(sym("pa_context_connect"));
  auto ctx_state = reinterpret_cast<ContextState>(sym("pa_context_get_state"));
  auto ctx_disconnect = reinterpret_cast<ContextVoid>(sym("pa_context_disconnect"));
  auto ctx_unref = reinterpret_cast<ContextVoid>(sym("pa_context_unref"));
  auto get_sources = reinterpret_cast<GetSources>(sym("pa_context_get_source_info_list"));
  auto get_server = reinterpret_cast<GetServer>(sym("pa_context_get_server_info"));
  auto op_state = reinterpret_cast<OperationState>(sym("pa_operation_get_state"));
  auto op_unref = reinterpret_cast<OperationUnref>(sym("pa_operation_unref"));
  if (!ml_new || !ml_api || !ml_iterate || !ml_free || !ctx_new || !ctx_connect || !ctx_state || !ctx_disconnect ||
      !ctx_unref || !get_sources || !get_server || !op_state || !op_unref) {
    dlclose(lib);
    return out;
  }
  void* ml = ml_new();
  void* ctx = ml ? ctx_new(ml_api(ml), "MaestroVision") : nullptr;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  auto pump = [&](auto done) {
    while (!done() && std::chrono::steady_clock::now() < deadline) {
      if (ml_iterate(ml, 0, nullptr) < 0) return false;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return done();
  };
  struct Collected {
    std::vector<InputDevice> devices;
    std::string default_source;
  } collected;
  if (ctx && ctx_connect(ctx, nullptr, 1 /* PA_CONTEXT_NOAUTOSPAWN */, nullptr) >= 0 &&
      pump([&] { const int s = ctx_state(ctx); return s == 4 || s == 5 || s == 6; }) && ctx_state(ctx) == 4) {
    void* op = get_server(
        ctx,
        [](void*, const PaServerInfoHead* info, void* user) {
          if (info && info->default_source_name) static_cast<Collected*>(user)->default_source = info->default_source_name;
        },
        &collected);
    if (op) {
      pump([&] { return op_state(op) != 0; });
      op_unref(op);
    }
    op = get_sources(
        ctx,
        [](void*, const PaSourceInfoHead* info, int eol, void* user) {
          if (eol || !info || !info->name) return;
          const std::string name = info->name;
          if (name.size() >= 8 && name.compare(name.size() - 8, 8, ".monitor") == 0) return;  // speaker loopback
          static_cast<Collected*>(user)->devices.push_back(
              {name, info->description ? info->description : name, false});
        },
        &collected);
    if (op) {
      pump([&] { return op_state(op) != 0; });
      op_unref(op);
    }
  }
  if (ctx) {
    ctx_disconnect(ctx);
    ctx_unref(ctx);
  }
  if (ml) ml_free(ml);
  dlclose(lib);
  for (auto& d : collected.devices) d.is_default = d.id == collected.default_source;
  return collected.devices;
}

#endif

}  // namespace

std::unique_ptr<CaptureBackend> makePlatformCaptureBackend() {
#if defined(__ANDROID__)
  return std::make_unique<AAudioCapture>();
#elif defined(__linux__)
  return std::make_unique<PulseCapture>();
#else
  return nullptr;
#endif
}

bool platformCaptureSupported() noexcept {
#if defined(__linux__)
  return true;
#else
  return false;
#endif
}

const char* platformCaptureName() noexcept {
#if defined(__ANDROID__)
  return "aaudio";
#elif defined(__linux__)
  return "pulseaudio";
#else
  return "none";
#endif
}

std::vector<InputDevice> listInputDevices() {
#if defined(__linux__) && !defined(__ANDROID__)
  return listPulseSources();
#else
  return {};
#endif
}

}  // namespace navasync::audio
