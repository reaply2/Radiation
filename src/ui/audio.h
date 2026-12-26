#pragma once
// Plays one sound at a time, for the asset browser.
#include "core/jobs.h"
#include "vfs/image.h"
#include "vfs/vfs.h"

#include <functional>

#include <memory>
#include <string>

namespace spline {

class SoundPlayer {
public:
    explicit SoundPlayer(JobSystem& jobs);
    ~SoundPlayer();
    // Reads, decodes and starts in a job. Errors arrive on the main thread.
    void play(std::shared_ptr<const Vfs> vfs, const std::string& name, std::function<void(const Error&)> failed);
    void stop();
    const std::string& name() const { return name_; }
    bool playing() const;

private:
    struct Device;
    JobSystem& jobs_;
    std::shared_ptr<Device> device_;
    std::string name_;
};

struct Sound {
    std::vector<float> samples; // left, right
    int rate = 0;
    double seconds() const { return rate > 0 ? static_cast<double>(samples.size()) / 2 / rate : 0; }
};
Result<Sound> decode_sound(const std::string& bytes); // WAV and OGG
// One channel, 16 bits and 22050 Hz, as S_LoadSound in snd_mem.c wants it. It
// also takes MP3 and FLAC, which the games do not play.
Result<std::string> to_game_wav(const std::string& bytes);
// How loud it is from beginning to end, as white bars on nothing.
Image draw_wave(const Sound& sound, int width, int height);

} // namespace spline
