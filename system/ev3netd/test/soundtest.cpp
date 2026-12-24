// Plays files of many formats and measures the time, run inside QEMU.
#include "ev3/sound.hpp"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace ev3;
using Clock = std::chrono::steady_clock;
static int fails = 0;
static void check(bool ok, const std::string& text) {
    std::printf("%s%s\n", ok ? "ok    " : "FAIL  ", text.c_str());
    std::fflush(stdout);
    fails += !ok;
}
static long ms(Clock::time_point since) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
}
static void put(std::string& s, uint32_t v, int n) { while (n--) { s += static_cast<char>(v); v >>= 8; } }
static void wav(const char* path, int rate, int channels, int bits, int format, int length_ms, bool extra = false) {
    std::string data;
    const int frames = static_cast<int>(static_cast<long long>(rate) * length_ms / 1000);
    for (int i = 0; i < frames; ++i) {
        const double v = std::sin(i * 2 * M_PI * 440 / rate) * 0.8;
        for (int c = 0; c < channels; ++c) {
            if (format == 3) { const float f = static_cast<float>(v); data.append(reinterpret_cast<const char*>(&f), 4); }
            else if (bits == 8) data += static_cast<char>(128 + static_cast<int>(v * 127));
            else put(data, static_cast<uint32_t>(static_cast<int32_t>(v * 2147483647.0) >> (32 - bits)), bits / 8);
        }
    }
    std::string s = "RIFF"; put(s, static_cast<uint32_t>(36 + data.size()), 4); s += "WAVE";
    if (extra) { s += "LIST"; put(s, 5, 4); s += std::string("abcde\0", 6); }
    s += "fmt "; put(s, 16, 4); put(s, static_cast<uint32_t>(format), 2); put(s, static_cast<uint32_t>(channels), 2);
    put(s, static_cast<uint32_t>(rate), 4); put(s, static_cast<uint32_t>(rate * channels * bits / 8), 4);
    put(s, static_cast<uint32_t>(channels * bits / 8), 2); put(s, static_cast<uint32_t>(bits), 2);
    s += "data"; put(s, static_cast<uint32_t>(data.size()), 4); s += data;
    FILE* f = std::fopen(path, "wb"); std::fwrite(s.data(), 1, s.size(), f); std::fclose(f);
}

int main() {
    struct { int rate, channels, bits, format; } formats[] = {
        {8000, 1, 8, 1}, {11025, 1, 16, 1}, {16000, 1, 16, 1}, {22050, 1, 16, 1}, {22050, 2, 16, 1},
        {44100, 2, 16, 1}, {48000, 2, 24, 1}, {48000, 1, 32, 1}, {44100, 2, 32, 3}, {96000, 2, 16, 1}, {4000, 1, 16, 1}};
    for (const auto& f : formats) {
        wav("/tmp/t.wav", f.rate, f.channels, f.bits, f.format, 1000, f.channels == 2);
        const auto t = Clock::now();
        const bool ok = Sound::play_file("/tmp/t.wav");
        const long took = ms(t);
        char text[120];
        std::snprintf(text, sizeof(text), "%d Hz, %d x %d bits%s: %ld ms %s", f.rate, f.channels, f.bits,
                      f.format == 3 ? " float" : "", took, Sound::last_error().c_str());
        check(ok && took > 900 && took < 1700, text);
    }
    check(!Sound::play_file("/tmp/none.wav") && !Sound::last_error().empty(), "missing file: " + Sound::last_error());
    FILE* f = std::fopen("/tmp/bad.wav", "wb"); std::fputs("this is not a sound at all", f); std::fclose(f);
    check(!Sound::play_file("/tmp/bad.wav"), "bad file: " + Sound::last_error());

    wav("/tmp/long.wav", 22050, 1, 16, 1, 6000);
    auto t = Clock::now();
    check(Sound::play_file("/tmp/long.wav", false) && ms(t) < 150 && Sound::is_playing(), "start in the background");
    check(!Sound::wait(500), "wait with a limit");
    t = Clock::now(); Sound::stop();
    check(ms(t) < 200 && !Sound::is_playing(), "stop at once: " + std::to_string(ms(t)) + " ms");
    Sound::play_file("/tmp/long.wav", false); Sound::wait(400);
    t = Clock::now(); Sound::play_tone(440, 200);
    check(ms(t) < 500, "a tone replaces a file: " + std::to_string(ms(t)) + " ms");
    wav("/tmp/t.wav", 22050, 1, 16, 1, 500);
    Sound::play_tone(880, 3000, -1, false);
    check(Sound::play_file("/tmp/t.wav"), "a file replaces a tone " + Sound::last_error());
    Sound::set_volume(30);
    Sound::play_tone(880, 50, 90);
    check(Sound::volume() == 30, "volume " + std::to_string(Sound::volume()));
    t = Clock::now(); Sound::play_tone(0, 200);
    check(ms(t) >= 200 && ms(t) < 400, "a pause");
    std::printf("RESULT %d failures\n", fails);
    return fails;
}
