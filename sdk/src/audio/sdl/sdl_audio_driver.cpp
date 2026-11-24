/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <algorithm>
#include <rex/thread.h>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#include <rex/assert.h>
#include <rex/chrono/clock.h>
#include <rex/audio/conversion.h>
#include <rex/audio/downmix.h>
#include <rex/audio/flags.h>
#include <rex/audio/sdl/sdl_audio_driver.h>
#include <rex/cvar.h>
#include <rex/dbg.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/perf/counter.h>
#include <rex/thread_audio.h>
#include <SDL3/SDL.h>

#if defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#endif

#if defined(__APPLE__)
constexpr bool kAudioSdlPumpDefault = true;
#else
constexpr bool kAudioSdlPumpDefault = false;
#endif

REXCVAR_DEFINE_BOOL(audio_mute, false, "Audio", "Mute audio output");
REXCVAR_DEFINE_INT32(audio_sdl_burst_frames, 0, "Audio",
                     "Diagnostic: the SDL driver takes the game's frames N at a time, with N "
                     "releases in a row, like the Switch driver with 4-frame buffers; "
                     "0 or 1 = one at a time, as always");
REXCVAR_DEFINE_BOOL(audio_sdl_pump, kAudioSdlPumpDefault, "Audio",
                    "Ask the game for one frame every 5.333 ms instead of releasing requests in "
                    "device-buffer-sized bursts; read when the audio opens");
REXCVAR_DEFINE_INT32(audio_dump_output_s, 0, "Audio",
                     "Diagnostic: seconds of what the SDL driver hands to the device (with the "
                     "silences from missing frames) saved to audio_output.wav; 0 = none");
REXCVAR_DEFINE_INT32(audio_dump_output_since_s, 0, "Audio",
                     "Diagnostic: seconds of SDL output skipped before the dump");

namespace rex::audio::sdl {

namespace {

// Diagnostic audio_dump_output_s and the silence report: only SDL's audio thread uses them.
struct DumpOutput {
  std::vector<float> sample_count;
  uint64_t skipped = 0;  // samples per channel skipped before starting
  bool written = false;
};
DumpOutput dump_output;
uint64_t frames_with_data = 0;
uint64_t silence_frames = 0;
std::chrono::steady_clock::time_point last_report_output{};

void RecordOutput(const float* data, int bytes, uint32_t channels) {
  const int32_t seconds = REXCVAR_GET(audio_dump_output_s);
  if (seconds <= 0 || dump_output.written || !channels || bytes <= 0) {
    return;
  }
  const size_t sample_count = size_t(bytes) / sizeof(float);
  const uint64_t skip = uint64_t(std::max(REXCVAR_GET(audio_dump_output_since_s), 0)) * 48000;
  if (dump_output.skipped < skip) {
    dump_output.skipped += sample_count / channels;
    return;
  }
  dump_output.sample_count.insert(dump_output.sample_count.end(), data, data + sample_count);
  if (dump_output.sample_count.size() < size_t(seconds) * 48000 * channels) {
    return;
  }
  dump_output.written = true;
  // REX_AUDIO_DUMP_DIR keeps the file past a run whose app folder is a temporary copy.
  const char* dump_dir = std::getenv("REX_AUDIO_DUMP_DIR");
  const auto path_str = (dump_dir && *dump_dir ? std::filesystem::path(dump_dir)
                                                : rex::filesystem::GetExecutableFolder()) /
                        "audio_output.wav";
  std::ofstream file(path_str, std::ios::binary | std::ios::trunc);
  if (file) {
    const uint32_t bytes_data = uint32_t(dump_output.sample_count.size() * sizeof(float));
    const auto u32 = [&](uint32_t v) { file.write(reinterpret_cast<const char*>(&v), 4); };
    const auto u16 = [&](uint16_t v) { file.write(reinterpret_cast<const char*>(&v), 2); };
    file.write("RIFF", 4);
    u32(36 + bytes_data);
    file.write("WAVEfmt ", 8);
    u32(16);
    u16(3);  // IEEE float
    u16(uint16_t(channels));
    u32(48000);
    u32(48000 * channels * 4);
    u16(uint16_t(channels * 4));
    u16(32);
    file.write("data", 4);
    u32(bytes_data);
    file.write(reinterpret_cast<const char*>(dump_output.sample_count.data()), bytes_data);
    REXAPU_INFO("[audio] SDL output dump: {} samples per channel, {} channels, in {}",
                dump_output.sample_count.size() / channels, channels, path_str.string());
  }
  dump_output.sample_count = std::vector<float>();
}

// Per-callback statistics for the 10 s report: how often SDL asks, how much it asks for, and how many frames the
// game had queued when it asked. Only SDL's audio thread touches them.
struct CallbackStats {
  uint64_t callbacks = 0;
  uint64_t frames_asked = 0;
  uint64_t max_asked = 0;
  uint64_t depth_sum = 0;  // frames queued at entry
  uint64_t empty_at_entry = 0;
  uint64_t short_callbacks = 0;  // at least one frame of silence
  double interval_sum_ms = 0;
  double interval_max_ms = 0;
  std::chrono::steady_clock::time_point last{};
  bool qos_logged = false;
};
CallbackStats cb_stats;

void CountCallback(size_t depth, int frames_asked, uint64_t silent_in_callback) {
  const auto now = std::chrono::steady_clock::now();
  if (cb_stats.last.time_since_epoch().count() != 0) {
    const double ms = std::chrono::duration<double, std::milli>(now - cb_stats.last).count();
    cb_stats.interval_sum_ms += ms;
    cb_stats.interval_max_ms = std::max(cb_stats.interval_max_ms, ms);
  }
  cb_stats.last = now;
  ++cb_stats.callbacks;
  cb_stats.frames_asked += uint64_t(frames_asked);
  cb_stats.max_asked = std::max<uint64_t>(cb_stats.max_asked, uint64_t(frames_asked));
  cb_stats.depth_sum += depth;
  cb_stats.empty_at_entry += depth == 0;
  cb_stats.short_callbacks += silent_in_callback != 0;
  if (!cb_stats.qos_logged) {
    cb_stats.qos_logged = true;
#if defined(__APPLE__)
    int relative = 0;
    const qos_class_t qos = qos_class_self();
    pthread_get_qos_class_np(pthread_self(), nullptr, &relative);
    sched_param param{};
    int policy = 0;
    pthread_getschedparam(pthread_self(), &policy, &param);
    REXAPU_INFO("[audio] SDL callback thread: QoS class 0x{:X}, policy {}, priority {}", uint32_t(qos), policy,
                param.sched_priority);
#endif
  }
}

void CountFrame(bool silent) {
  ++(silent ? silence_frames : frames_with_data);
  const auto now = std::chrono::steady_clock::now();
  if (now - last_report_output < std::chrono::seconds(10)) {
    return;
  }
  if (last_report_output.time_since_epoch().count() != 0) {
    REXAPU_INFO("[audio] SDL in 10 s: {} frames with data and {} of silence from missing frames",
                frames_with_data, silence_frames);
    const double n = double(std::max<uint64_t>(cb_stats.callbacks, 1));
    REXAPU_INFO("[audio] SDL callbacks in 10 s: {}, every {:.2f} ms (longest gap {:.2f} ms), {:.2f} frames asked "
                "per callback (most {}), {:.2f} frames queued at entry, {} found the queue empty, {} wrote silence",
                cb_stats.callbacks, cb_stats.interval_sum_ms / n, cb_stats.interval_max_ms,
                double(cb_stats.frames_asked) / n, cb_stats.max_asked, double(cb_stats.depth_sum) / n,
                cb_stats.empty_at_entry, cb_stats.short_callbacks);
  }
  const bool logged = cb_stats.qos_logged;
  cb_stats = CallbackStats{};
  cb_stats.qos_logged = logged;
  cb_stats.last = now;
  frames_with_data = 0;
  silence_frames = 0;
  last_report_output = now;
}

}  // namespace

SDLAudioDriver::SDLAudioDriver(memory::Memory* memory, rex::thread::Semaphore* semaphore)
    : AudioDriver(memory), semaphore_(semaphore) {}

SDLAudioDriver::~SDLAudioDriver() {
  if (pump_.joinable()) {
    pump_active_ = false;
    pump_.join();
  }
  assert_true(frames_queued_.empty());
  assert_true(frames_unused_.empty());
}

bool SDLAudioDriver::Initialize() {
  if (REXCVAR_GET(audio_mute)) {
    REXAPU_INFO("audio muted: SDL output submits silence");
  }
  // Set audio category for proper OS audio handling
  SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");

  // Set app name for audio device identification
  SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING, "rexglue");

  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    REXAPU_ERROR("SDL_InitSubSystem(SDL_INIT_AUDIO) failed: {}", SDL_GetError());
    if (!REXCVAR_GET(audio_mute)) {
      return false;
    }
    // Muted with no SDL output (e.g. headless asked for a "dummy" driver this SDL build lacks): a failed driver
    // made some titles (Mass Effect 2) crash in their audio thread, so run a null sink: pump paces, Pump drains.
    pump_active_ = true;
    pump_ = std::thread([this]() { Pump(); });
    return true;
  }
  sdl_initialized_ = true;

  SDL_AudioSpec desired_spec = {};
  SDL_AudioSpec obtained_spec = {};
  desired_spec.freq = frame_frequency_;
  desired_spec.format = SDL_AUDIO_F32LE;
  desired_spec.channels = frame_channels_;
  sdl_device_channels_ = frame_channels_;
  sdl_stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired_spec,
                                          SDLCallback, this);
  if (!sdl_stream_) {
    REXAPU_ERROR("SDL_OpenAudioDeviceStream() failed: {}", SDL_GetError());
    return false;
  }

  SDL_AudioDeviceID sdl_device = SDL_GetAudioStreamDevice(sdl_stream_);
  if (!sdl_device) {
    REXAPU_ERROR("SDL_GetAudioStreamDevice() failed: {}", SDL_GetError());
    return false;
  }

  int device_sample_frames = 0;
  if (!SDL_GetAudioDeviceFormat(sdl_device, &obtained_spec, &device_sample_frames)) {
    REXAPU_WARN("SDL_GetAudioDeviceFormat() failed: {}", SDL_GetError());
    obtained_spec = desired_spec;
  }

  // A 1-channel device gets the stereo fold too, then SDL collapses to mono.
  // Handing it a 6ch stream instead would use SDL's own downmix.
  if (obtained_spec.channels <= 2) {
    SDL_DestroyAudioStream(sdl_stream_);
    sdl_stream_ = nullptr;
    desired_spec.channels = 2;
    sdl_device_channels_ = 2;
    sdl_stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &desired_spec,
                                            SDLCallback, this);
    if (!sdl_stream_) {
      REXAPU_ERROR("SDL_OpenAudioDeviceStream() stereo fallback failed: {}", SDL_GetError());
      return false;
    }
    sdl_device = SDL_GetAudioStreamDevice(sdl_stream_);
    if (!sdl_device) {
      REXAPU_ERROR("SDL_GetAudioStreamDevice() failed after stereo fallback: {}", SDL_GetError());
      return false;
    }
  }

  // The endpoint layout decides which mix the callback runs, and it is the
  // first thing worth knowing when a report says the balance is wrong on one
  // speaker setup and right on another.
  const char* device_name = SDL_GetAudioDeviceName(sdl_device);
  REXAPU_INFO("audio endpoint '{}': {} ch, {} Hz, format 0x{:04X}; submitting {} ch; device buffer {} sample "
              "frames ({:.2f} ms)",
              device_name ? device_name : "?", obtained_spec.channels, obtained_spec.freq,
              static_cast<uint32_t>(obtained_spec.format), static_cast<int>(sdl_device_channels_),
              device_sample_frames,
              obtained_spec.freq ? 1000.0 * device_sample_frames / obtained_spec.freq : 0.0);

  if (!SDL_ResumeAudioDevice(sdl_device)) {
    REXAPU_ERROR("SDL_ResumeAudioDevice() failed: {}", SDL_GetError());
    return false;
  }

  if (REXCVAR_GET(audio_sdl_pump)) {
    pump_active_ = true;
    pump_ = std::thread([this]() { Pump(); });
    REXAPU_INFO("audio: independent frame pump at 187.5 Hz on");
  }

  return true;
}

void SDLAudioDriver::Pump() {
  REXAPU_INFO("[audio] SDL frame pump: {}", rex::thread::SetThreadAudioPriority());
  using Clock = std::chrono::steady_clock;
  const auto interval =
      std::chrono::nanoseconds(1'000'000'000ll * channel_samples_ / frame_frequency_);
  auto deadline = Clock::now() + interval;
  uint64_t guest_next = 0;  // frame-locked: next pump in guest ticks
  while (pump_active_.load(std::memory_order_relaxed)) {
    if (rex::chrono::Clock::frame_locked()) {
      // Bench: one mix per guest-time interval, whatever the wall clock does, so the mixing per frame is the same
      // solo or beside other work. The game's own clock is frame-locked, so wall pacing would mix more when slower.
      const uint64_t hz = rex::chrono::Clock::guest_tick_frequency();
      const uint64_t step = hz * channel_samples_ / frame_frequency_;
      const uint64_t now = rex::chrono::Clock::QueryGuestTickCount();
      if (!guest_next || guest_next > now + 2 * step) guest_next = now + step;  // start, or the clock was rewound
      if (now < guest_next) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      guest_next += step;
      size_t in_queue;
      {
        std::unique_lock<std::mutex> guard(frames_mutex_);
        in_queue = frames_queued_.size();
      }
      if (in_queue <= 64) semaphore_->Release(1, nullptr);  // bound only: the device may play slower than mixed
      continue;
    }
    guest_next = 0;
    const auto now = Clock::now();
    if (now < deadline) {
#if defined(__APPLE__)
      std::this_thread::sleep_until(deadline);
#else
      rex::thread::MaybeYield();  // no sleep: on Windows it can overshoot by several ms
#endif
      continue;
    }
    size_t in_queue;
    {
      std::unique_lock<std::mutex> guard(frames_mutex_);
      in_queue = frames_queued_.size();
    }
    if (in_queue <= 6) {
      semaphore_->Release(1, nullptr);
    }
    if (in_queue < 2) {
      semaphore_->Release(1, nullptr);
    }
    if (!sdl_stream_) {  // null sink: nothing consumes queued frames
      std::unique_lock<std::mutex> guard(frames_mutex_);
      while (!frames_queued_.empty()) {
        frames_unused_.push(frames_queued_.front());
        frames_queued_.pop();
      }
    }
    deadline += interval;
    if (now >= deadline) {
      deadline = now + interval;
    }
  }
}

void SDLAudioDriver::SubmitFrame(uint32_t frame_ptr) {
  const auto input_frame = memory_->TranslateVirtual<float*>(frame_ptr);
  float* output_frame;
  {
    std::unique_lock<std::mutex> guard(frames_mutex_);
    if (frames_unused_.empty()) {
      output_frame = new float[frame_samples_];
    } else {
      output_frame = frames_unused_.top();
      frames_unused_.pop();
    }
  }

  std::memcpy(output_frame, input_frame, frame_samples_ * sizeof(float));

  {
    // Proof statistics on what the guest submits (before the device mute): peak, sum of squares, frames with signal.
    float peak = 0.0f;
    double sum_sq = 0.0;
    for (size_t i = 0; i < frame_samples_; ++i) {
      uint32_t bits;
      std::memcpy(&bits, &input_frame[i], 4);
      bits = __builtin_bswap32(bits);
      float v;
      std::memcpy(&v, &bits, 4);
      if (!(v == v)) {
        continue;
      }
      peak = std::max(peak, std::fabs(v));
      sum_sq += double(v) * double(v);
    }
    static float win_peak = 0.0f;
    static double win_sq = 0.0;
    static uint64_t win_frames = 0, win_loud = 0, total_frames = 0, total_loud = 0;
    static auto win_start = std::chrono::steady_clock::now();
    win_peak = std::max(win_peak, peak);
    win_sq += sum_sq;
    ++win_frames;
    ++total_frames;
    if (peak > 1.0f / 32768.0f) {
      ++win_loud;
      ++total_loud;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - win_start >= std::chrono::seconds(10)) {
      REXAPU_INFO("[audio] submitted mix in 10 s: {} frames, {} with signal, peak {:.5f}, rms {:.5f} (total {} of {} with signal)",
                  win_frames, win_loud, win_peak, std::sqrt(win_sq / double(std::max<uint64_t>(win_frames, 1) * frame_samples_)),
                  total_loud, total_frames);
      win_peak = 0.0f;
      win_sq = 0.0;
      win_frames = win_loud = 0;
      win_start = now;
    }
  }

  static uint32_t sdl_submit_count = 0;
  if (sdl_submit_count < 10) {
    REXAPU_DEBUG("SDLAudioDriver::SubmitFrame: frame_ptr={:08X} queued_count={}", frame_ptr,
                 frames_queued_.size() + 1);
    sdl_submit_count++;
  }

  {
    std::unique_lock<std::mutex> guard(frames_mutex_);
    frames_queued_.push(output_frame);
    PROFILE_BUFFER_QUEUE_DEPTH(static_cast<int64_t>(frames_queued_.size()));
  }
}

void SDLAudioDriver::Shutdown() {
  if (pump_.joinable()) {
    pump_active_ = false;
    pump_.join();
  }
  if (sdl_stream_) {
    SDL_DestroyAudioStream(sdl_stream_);
    sdl_stream_ = nullptr;
  }
  if (sdl_initialized_) {
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    sdl_initialized_ = false;
  }
  std::unique_lock<std::mutex> guard(frames_mutex_);
  while (!frames_unused_.empty()) {
    delete[] frames_unused_.top();
    frames_unused_.pop();
  }
  while (!frames_queued_.empty()) {
    delete[] frames_queued_.front();
    frames_queued_.pop();
  }
}

void SDLAudioDriver::SDLCallback(void* userdata, SDL_AudioStream* stream, int additional_amount,
                                 [[maybe_unused]] int total_amount) {
  SCOPE_profile_cpu_f("apu");
  if (!userdata || !stream) {
    REXAPU_ERROR("SDLAudioDriver::SDLCallback called with nullptr.");
    return;
  }
  const auto driver = static_cast<SDLAudioDriver*>(userdata);
  const int sample_count =
      static_cast<int>(channel_samples_ * std::max<uint8_t>(driver->sdl_device_channels_, 1));
  const int len = static_cast<int>(sizeof(float) * sample_count);
  float* data = SDL_stack_alloc(float, sample_count);
  if (!data) {
    REXAPU_ERROR("SDLAudioDriver::SDLCallback failed to allocate {} samples", sample_count);
    return;
  }
  // Snapshot once. A change mid-callback would split the frame across two mixes.
  const StereoFold fold = GetStereoFold();
  const SurroundMix mix = GetSurroundMix();
  const float gain = GetOutputGain();
  const int32_t burst = REXCVAR_GET(audio_sdl_burst_frames);
  if (burst > 1) {
    // Diagnostic: up to N frames at once, each with its release, into a private buffer SDL feeds from.
    // The game then gets the calls in bursts, as on the Switch.
    while (additional_amount > 0) {
      if (driver->burst_read_ >= driver->burst_.size()) {
        driver->burst_.clear();
        driver->burst_read_ = 0;
        std::unique_lock<std::mutex> guard(driver->frames_mutex_);
        for (int32_t k = 0; k < burst && !driver->frames_queued_.empty(); ++k) {
          float* buffer = driver->frames_queued_.front();
          driver->frames_queued_.pop();
          const size_t start = driver->burst_.size();
          driver->burst_.resize(start + size_t(sample_count));
          if (REXCVAR_GET(audio_mute)) {
            std::fill(driver->burst_.begin() + start, driver->burst_.end(), 0.0f);
          } else if (driver->sdl_device_channels_ == 2) {
            conversion::sequential_6_BE_to_interleaved_2_LE(driver->burst_.data() + start, buffer,
                                                            channel_samples_, fold, gain);
          } else {
            conversion::sequential_6_BE_to_interleaved_6_LE(driver->burst_.data() + start, buffer,
                                                            channel_samples_, mix, gain);
          }
          driver->frames_unused_.push(buffer);
          if (!driver->pump_active_.load(std::memory_order_relaxed)) {
            auto ret = driver->semaphore_->Release(1, nullptr);
            assert_true(ret);
          }
        }
      }
      if (driver->burst_read_ >= driver->burst_.size()) {
        // Nothing queued: silence without a release, as in the normal path.
        std::memset(data, 0, len);
        if (!SDL_PutAudioStreamData(stream, data, len)) {
          break;
        }
        RecordOutput(data, len, driver->sdl_device_channels_);
        CountFrame(true);
        additional_amount -= len;
        continue;
      }
      if (!SDL_PutAudioStreamData(stream, driver->burst_.data() + driver->burst_read_, len)) {
        break;
      }
      RecordOutput(driver->burst_.data() + driver->burst_read_, len, driver->sdl_device_channels_);
      CountFrame(false);
      driver->burst_read_ += size_t(sample_count);
      additional_amount -= len;
    }
    SDL_stack_free(data);
    return;
  }
  size_t depth_at_entry;
  {
    std::unique_lock<std::mutex> guard(driver->frames_mutex_);
    depth_at_entry = driver->frames_queued_.size();
  }
  const int frames_asked = (additional_amount + len - 1) / len;
  uint64_t silent_here = 0;
  while (additional_amount > 0) {
    static uint32_t sdl_callback_count = 0;
    std::unique_lock<std::mutex> guard(driver->frames_mutex_);
    if (driver->frames_queued_.empty()) {
      if (sdl_callback_count < 10) {
        REXAPU_DEBUG("SDLCallback: no frames queued (silence)");
        sdl_callback_count++;
      }
      std::memset(data, 0, len);
      if (!SDL_PutAudioStreamData(stream, data, len)) {
        REXAPU_ERROR("SDL_PutAudioStreamData() failed while filling silence: {}", SDL_GetError());
        break;
      }
      RecordOutput(data, len, driver->sdl_device_channels_);
      ++silent_here;
      CountFrame(true);
      additional_amount -= len;
    } else {
      auto buffer = driver->frames_queued_.front();
      driver->frames_queued_.pop();
      // Muted with audio_dump_output_s set: mix for real, dump the real samples, then send silence.
      const bool mute = REXCVAR_GET(audio_mute);
      bool dumped = false;
      if (mute && REXCVAR_GET(audio_dump_output_s) <= 0) {
        std::memset(data, 0, len);
      } else {
        switch (driver->sdl_device_channels_) {
          case 2:
            conversion::sequential_6_BE_to_interleaved_2_LE(data, buffer, channel_samples_, fold,
                                                            gain);
            break;
          case 6:
            conversion::sequential_6_BE_to_interleaved_6_LE(data, buffer, channel_samples_, mix,
                                                            gain);
            break;
          default:
            assert_unhandled_case(driver->sdl_device_channels_);
            break;
        }
        if (mute) {
          RecordOutput(data, len, driver->sdl_device_channels_);
          dumped = true;
          std::memset(data, 0, len);
        }
      }
      if (!SDL_PutAudioStreamData(stream, data, len)) {
        REXAPU_ERROR("SDL_PutAudioStreamData() failed: {}", SDL_GetError());
        driver->frames_unused_.push(buffer);
        // The frame is dropped; give its request back or the game runs out of requests after a few failures.
        if (!driver->pump_active_.load(std::memory_order_relaxed)) {
          driver->semaphore_->Release(1, nullptr);
        }
        break;
      }
      if (!dumped) {
        RecordOutput(data, len, driver->sdl_device_channels_);
      }
      CountFrame(false);
      driver->frames_unused_.push(buffer);

      if (!driver->pump_active_.load(std::memory_order_relaxed)) {
        auto ret = driver->semaphore_->Release(1, nullptr);
        assert_true(ret);
      }
      additional_amount -= len;
    }
  }
  CountCallback(depth_at_entry, frames_asked, silent_here);
  SDL_stack_free(data);
}

}  // namespace rex::audio::sdl
