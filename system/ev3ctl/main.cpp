// Control of the brick from the command line.
#include <charconv>
#include <cstdio>
#include <ev3/ev3.hpp>
#include <iostream>
#include <string>
#include <vector>

using namespace ev3;

namespace {

constexpr const char* kUsage =
    R"(ev3ctl - motors, sensors and sound of the brick

  ev3ctl battery                        voltage, current and charge
  ev3ctl board                          model and serial number
  ev3ctl buttons                        pressed buttons
  ev3ctl led <left> [right]             off, green, red or orange
  ev3ctl motor <A-D>                    position, speed and state
  ev3ctl motor <A-D> run [speed]        turns until stop, degrees per second
  ev3ctl motor <A-D> power <percent>    the same without a regulation of the speed
  ev3ctl motor <A-D> angle <deg> [speed]
  ev3ctl motor <A-D> target <deg> [speed]
  ev3ctl motor <A-D> stop [coast|brake|hold]
  ev3ctl sensor <1-4>                   name, mode and values
  ev3ctl sensor <1-4> mode <name>
  ev3ctl beep [count]
  ev3ctl tone <hertz> <ms> [volume]
  ev3ctl play <file>                    WAV or RSF
  ev3ctl volume [percent]

With --json the state is printed for other programs.
)";

int fail(const std::string& text) {
    std::cerr << "ev3ctl: " << text << '\n';
    return 1;
}

struct Usage {};

// One state as lines or as JSON
class Output {
public:
    explicit Output(bool json) : json_(json) {}
    ~Output() { if (json_) std::cout << (first_ ? "{" : "") << "}\n"; }
    void add(const char* name, const std::string& text) {
        std::string quoted = "\"";
        for (const char c : text) {
            if (c == '"' || c == '\\') quoted += '\\';
            if (static_cast<unsigned char>(c) >= 0x20) quoted += c;
        }
        raw(name, json_ ? quoted + '"' : text);
    }
    void add(const char* name, int32_t number) { raw(name, std::to_string(number)); }
    void add(const char* name, bool yes) { raw(name, json_ ? (yes ? "true" : "false") : (yes ? "yes" : "no")); }
    void add(const char* name, const std::vector<int32_t>& all) {
        std::string text;
        for (const int32_t v : all) (text += text.empty() ? "" : json_ ? "," : " ") += std::to_string(v);
        raw(name, json_ ? '[' + text + ']' : text);
    }

private:
    void raw(const char* name, const std::string& value) {
        if (json_) std::cout << (first_ ? "{\"" : ",\"") << name << "\":" << value;
        else std::printf("%-12s %s\n", name, value.c_str());
        first_ = false;
    }
    bool json_, first_{true};
};

class Arguments {
public:
    Arguments(int argc, char** argv) {
        for (int i = 1; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--json") json = true;
            else words_.emplace_back(argv[i]);
        }
    }
    bool more() const { return at_ < words_.size(); }
    std::string word() {
        if (!more()) throw Usage{};
        return words_[at_++];
    }
    int32_t number() {
        const std::string text = word();
        int32_t v = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), v);
        if (error != std::errc() || end != text.data() + text.size()) throw Usage{};
        return v;
    }
    int32_t number(int32_t otherwise) { return more() ? number() : otherwise; }
    template <typename T>
    T one_of(std::initializer_list<std::pair<const char*, T>> names) {
        const std::string text = word();
        for (const auto& [name, value] : names)
            if (text == name) return value;
        throw Usage{};
    }
    bool json{false};

private:
    std::vector<std::string> words_;
    size_t at_{0};
};

int motor(Arguments& args) {
    Motor m(args.one_of<Port>({{"A", Port::A}, {"B", Port::B}, {"C", Port::C}, {"D", Port::D},
                               {"a", Port::A}, {"b", Port::B}, {"c", Port::C}, {"d", Port::D}}));
    if (!m.is_connected()) {
        m.position();
        return fail(last_error());
    }
    if (!args.more()) {
        Output out(args.json);
        out.add("name", m.name());
        out.add("position", m.position());
        out.add("speed", m.speed());
        out.add("running", m.is_running());
        out.add("stalled", m.is_stalled());
        return 0;
    }
    const std::string command = args.word();
    bool ok;
    if (command == "run") {
        ok = m.run(args.number(360));
    } else if (command == "power") {
        ok = m.run_direct(args.number());
    } else if (command == "angle") {
        const int32_t angle = args.number();
        ok = m.run_angle(angle, args.number(360));
    } else if (command == "target") {
        const int32_t position = args.number();
        ok = m.run_target(position, args.number(360));
    } else if (command == "stop") {
        ok = m.stop(args.more() ? args.one_of<Stop>({{"coast", Stop::Coast}, {"brake", Stop::Brake}, {"hold", Stop::Hold}})
                                : Stop::Brake);
    } else {
        throw Usage{};
    }
    return ok ? 0 : fail(last_error());
}

int sensor(Arguments& args) {
    Sensor s(args.one_of<Port>({{"1", Port::S1}, {"2", Port::S2}, {"3", Port::S3}, {"4", Port::S4}}));
    if (const std::string error = last_error(); !error.empty()) return fail(error);
    if (args.more()) {
        if (args.word() != "mode") throw Usage{};
        return s.set_mode(args.word()) ? 0 : fail(last_error());
    }
    Output out(args.json);
    out.add("name", s.name());
    out.add("mode", s.mode());
    out.add("values", s.values());
    out.add("units", s.units());
    return 0;
}

int run(Arguments& args) {
    const std::string command = args.word();
    if (command == "battery") {
        Output out(args.json);
        out.add("voltage_mv", Battery::voltage_mv());
        out.add("current_ma", Battery::current_ma());
        out.add("percentage", Battery::percentage());
        out.add("rechargeable", Battery::is_rechargeable());
    } else if (command == "board") {
        Output out(args.json);
        out.add("model", Board::model());
        out.add("hw_rev", Board::hw_rev());
        out.add("serial", Board::serial_num());
    } else if (command == "buttons") {
        static constexpr const char* names[] = {"up", "down", "left", "right", "enter", "back"};
        Output out(args.json);
        for (int i = 0; i < 6; ++i) out.add(names[i], Buttons::is_pressed(static_cast<Button>(i)));
    } else if (command == "led") {
        const auto color = [&] {
            return args.one_of<LedColor>({{"off", LedColor::Off}, {"green", LedColor::Green}, {"red", LedColor::Red},
                                          {"orange", LedColor::Orange}});
        };
        const LedColor left = color();
        Leds::set(left, args.more() ? color() : left);
    } else if (command == "motor") {
        return motor(args);
    } else if (command == "sensor") {
        return sensor(args);
    } else if (command == "beep") {
        Sound::beep(args.number(1));
    } else if (command == "tone") {
        const int32_t hertz = args.number(), ms = args.number();
        Sound::play_tone(hertz, ms, args.number(-1));
    } else if (command == "play") {
        if (!Sound::play_file(args.word())) return fail(Sound::last_error());
    } else if (command == "volume") {
        if (args.more()) Sound::set_volume(args.number());
        else std::cout << Sound::volume() << '\n';
    } else {
        throw Usage{};
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Arguments args(argc, argv);
    try {
        return run(args);
    } catch (const Usage&) {
        std::cerr << kUsage;
        return 2;
    }
}
