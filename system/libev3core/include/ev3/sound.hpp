#ifndef EV3_SOUND_HPP
#define EV3_SOUND_HPP

#include <cstdint>
#include <string>
#include <string_view>

namespace ev3 {

/// Speaker of the brick. It plays one thing at a time, a new sound ends the previous one.
class Sound {
public:
    /// Short tones.
    static void beep(int count = 1);
    /// One tone, the frequency 0 is a pause. A negative volume is the one from the settings.
    static void play_tone(int32_t frequency_hz, int32_t time_ms, int32_t volume = -1, bool wait = true);
    /// Plays a file: WAV (8 to 32 bits or float, any rate, mono or stereo) or the RSF format
    /// of the LEGO software. False if it cannot be played, see last_error(), or if stop()
    /// ended it.
    static bool play_file(std::string_view path, bool wait = true);

    /// A sound is playing.
    static bool is_playing();
    /// Waits for the end of the sound. False when the time is up (0 = no limit).
    static bool wait(int32_t timeout_ms = 0);
    /// Ends the sound immediately, also from another thread.
    static void stop();

    /// Volume from the settings, 0 to 100 %.
    static int32_t volume();
    /// 0 to 100 %, also for the menu.
    static void set_volume(int32_t percent);

    /// Why the last file could not be played, empty after success.
    static std::string last_error();
};

} // namespace ev3

#endif // EV3_SOUND_HPP
