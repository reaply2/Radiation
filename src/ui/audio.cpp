#include "ui/audio.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4701 4703 4456 4457 4459 4100 4244 4245 4189 4702)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-value"
#endif
#include <stb_vorbis.c>
#undef L
#undef C
#undef R
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace spline {
namespace {

constexpr int output_rate = 44100;
constexpr std::size_t max_samples = std::size_t{output_rate} * 2 * 60 * 15; // 15 minutes

} // namespace

Result<Sound> decode_sound(const std::string& bytes) {
    const Error damaged{ErrorCode::corrupt, "this sound file is damaged or has an unknown format.", "", "The game plays WAV files, and ET: Legacy also OGG."};
    Sound sound;
    sound.rate = output_rate;
    const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 2, output_rate);
    ma_decoder decoder;
    if (ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &decoder) != MA_SUCCESS) return damaged;
    float block[4096];
    ma_uint64 got = 0;
    while (sound.samples.size() < max_samples && ma_decoder_read_pcm_frames(&decoder, block, std::size(block) / 2, &got) == MA_SUCCESS && got > 0) sound.samples.insert(sound.samples.end(), block, block + got * 2);
    ma_decoder_uninit(&decoder);
    if (sound.samples.empty()) return damaged;
    return sound;
}

Result<std::string> to_game_wav(const std::string& bytes) {
    constexpr ma_uint32 rate = 22050;
    constexpr std::size_t most = std::size_t{rate} * 60 * 15; // 15 minutes
    const ma_decoder_config config = ma_decoder_config_init(ma_format_s16, 1, rate);
    ma_decoder decoder;
    std::vector<ma_int16> samples;
    if (ma_decoder_init_memory(bytes.data(), bytes.size(), &config, &decoder) == MA_SUCCESS) {
        ma_int16 block[4096];
        ma_uint64 got = 0;
        while (samples.size() < most && ma_decoder_read_pcm_frames(&decoder, block, std::size(block), &got) == MA_SUCCESS && got > 0) samples.insert(samples.end(), block, block + got);
        ma_decoder_uninit(&decoder);
    }
    if (samples.empty()) return Error{ErrorCode::corrupt, "this sound file is damaged or has an unknown format.", "", ""};
    const auto size = static_cast<std::uint32_t>(samples.size() * 2);
    std::string out = "RIFF";
    const auto number = [&](std::uint32_t v, int width) { for (int i = 0; i < width; ++i) out += static_cast<char>(v >> i * 8 & 255); };
    number(size + 36, 4), out += "WAVEfmt ", number(16, 4), number(1, 2), number(1, 2), number(rate, 4), number(rate * 2, 4), number(2, 2), number(16, 2), out += "data", number(size, 4);
    out.append(reinterpret_cast<const char*>(samples.data()), size);
    return out;
}

Image draw_wave(const Sound& sound, int width, int height) {
    Image out;
    out.width = width;
    out.height = height;
    out.has_alpha = true;
    out.rgba.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0);
    const int step = std::max(4, width / 32), bars = std::max(1, width / step);
    std::vector<float> loud(static_cast<std::size_t>(bars));
    for (std::size_t i = 0; i < sound.samples.size(); ++i) {
        float& bar = loud[i * static_cast<std::size_t>(bars) / sound.samples.size()];
        bar = std::max(bar, std::abs(sound.samples[i]));
    }
    const float most = std::max(*std::max_element(loud.begin(), loud.end()), 0.02f);
    for (int b = 0; b < bars; ++b) {
        const int high = std::max(1, static_cast<int>(static_cast<float>(height) * 0.42f * loud[static_cast<std::size_t>(b)] / most));
        for (int y = height / 2 - high; y < height / 2 + high; ++y) {
            for (int x = b * step + 1; x < b * step + step - 1; ++x) std::fill_n(out.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4), 4, std::uint8_t{255});
        }
    }
    return out;
}

struct SoundPlayer::Device {
    std::mutex mutex; // only for start and stop, never held by the sound thread
    ma_device device{};
    bool ready = false;
    std::atomic<const Sound*> sound{nullptr};
    std::atomic<std::size_t> position{0}, length{0};
    std::unique_ptr<const Sound> owner;
    std::atomic<std::uint64_t> request{0};

    ~Device() {
        if (ready) ma_device_uninit(&device);
    }
    void silence() {
        if (ready) ma_device_stop(&device); // waits until the callback is done
        sound = nullptr;
        length = 0;
        owner.reset();
    }
};

SoundPlayer::SoundPlayer(JobSystem& jobs) : jobs_(jobs), device_(std::make_shared<Device>()) {}
SoundPlayer::~SoundPlayer() { ++device_->request; }

void SoundPlayer::play(std::shared_ptr<const Vfs> vfs, const std::string& name, std::function<void(const Error&)> failed) {
    name_ = name;
    const std::uint64_t request = ++device_->request;
    jobs_.submit("Play sound", [device = device_, vfs = std::move(vfs), name, request, failed = std::move(failed), &jobs = jobs_](Job&) {
        const auto fail = [&](Error error) {
            if (error.where.empty()) error.where = name;
            jobs.post_to_main([failed, error] { failed(error); });
        };
        const auto bytes = vfs->read(name);
        if (!bytes) return fail(bytes.error());
        auto decoded = decode_sound(*bytes);
        if (!decoded) return fail(decoded.error());
        const std::lock_guard lock(device->mutex);
        if (device->request != request) return; // something newer was chosen
        device->silence();
        if (!device->ready) {
            ma_device_config config = ma_device_config_init(ma_device_type_playback);
            config.playback.format = ma_format_f32;
            config.playback.channels = 2;
            config.sampleRate = output_rate;
            config.pUserData = device.get();
            config.dataCallback = [](ma_device* d, void* out, const void*, ma_uint32 frames) {
                auto& self = *static_cast<Device*>(d->pUserData);
                const Sound* sound = self.sound;
                const std::size_t want = std::size_t{frames} * 2, at = self.position;
                const std::size_t have = sound && at < sound->samples.size() ? std::min(want, sound->samples.size() - at) : 0;
                auto* target = static_cast<float*>(out);
                for (std::size_t i = 0; i < have; ++i) target[i] = sound->samples[at + i] * 0.7f;
                std::memset(target + have, 0, (want - have) * sizeof(float));
                self.position = at + have;
            };
            if (ma_device_init(nullptr, &config, &device->device) != MA_SUCCESS) return fail({ErrorCode::io, "no sound output could be opened.", "", "Check the sound settings of the system."});
            device->ready = true;
        }
        device->owner = std::make_unique<const Sound>(std::move(*decoded));
        device->position = 0;
        device->length = device->owner->samples.size();
        device->sound = device->owner.get();
        ma_device_start(&device->device);
    });
}

void SoundPlayer::stop() {
    name_.clear();
    const std::uint64_t request = ++device_->request;
    jobs_.submit("Stop sound", [device = device_, request](Job&) {
        const std::lock_guard lock(device->mutex);
        if (device->request == request) device->silence();
    });
}

bool SoundPlayer::playing() const {
    return !name_.empty() && device_->position < device_->length;
}

} // namespace spline
