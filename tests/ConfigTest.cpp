#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include "app/Config.h"

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static bool rejects(const char* toml, const char* expectedText)
{
    try
    {
        fdve::parseConfig(toml);
    }
    catch (const std::runtime_error& e)
    {
        return std::string(e.what()).find(expectedText) != std::string::npos;
    }
    return false;
}

int main()
{
    // The shipped example must parse and hold the documented values.
    auto example = fdve::loadConfig(EXAMPLE_CONFIG);
    CHECK(example.mode == "RADEV2" && !example.modeMigrated);
    CHECK(example.radio.captureDevice == "plughw:CARD=Device,DEV=0");
    CHECK(example.headset.playbackDevice == "plughw:CARD=Device_1,DEV=0");
    CHECK(example.pttInput.type == "gpio");
    CHECK(example.pttInput.gpio.line == 17);
    CHECK(example.pttInput.gpio.activeLow);
    CHECK(example.pttInput.gpio.bias == fdve::GpioLine::Bias::PullUp);
    CHECK(example.pttInput.gpio.debounceMs == 20);
    CHECK(example.pttOutput.type == "none");
    CHECK(example.txTailMs == 150);
    CHECK(example.display.refreshMs == 250);
    CHECK(example.display.types == std::vector<std::string>{"console"});
    CHECK(example.logLevel == fdve::LogLevel::Info);
    CHECK(!example.startAnalog);
    CHECK(example.modeSwitch.type == "none");

    // Values override defaults.
    auto c = fdve::parseConfig(R"(
        [modem]
        callsign = "N0CALL"
        [audio.radio]
        sample_rate = 44100
        [ptt.input]
        type = "none"
        [ptt.output]
        type = "gpio"
        line = 27
        tx_delay_ms = 50
    )");
    CHECK(c.callsign == "N0CALL");
    CHECK(c.radio.sampleRate == 44100);
    CHECK(c.headset.sampleRate == 48000);
    CHECK(c.pttOutput.gpio.line == 27);
    CHECK(c.txDelayMs == 50);

    CHECK(fdve::parseConfig("[ptt.input]\ntype = \"console\"\n").pttInput.type == "console");
    CHECK(rejects("[ptt.input]\ntype = \"keyboard\"\n", "ptt.input.type"));

    // Log level, analog mode, mode switch, display list.
    const char* quiet = "[ptt.input]\ntype = \"none\"\n";
    auto d = fdve::parseConfig(std::string(quiet) + R"(
        [log]
        level = "debug"
        [modem]
        start_mode = "analog"
        [mode_switch]
        type = "gpio"
        line = 22
        action = "level"
        bias = "pull-up"
        [display]
        type = ["ssd1306", "console"]
        i2c_address = 0x3D
        rotate = true
    )");
    CHECK(d.logLevel == fdve::LogLevel::Debug);
    CHECK(d.startAnalog);
    CHECK(d.modeSwitch.type == "gpio" && d.modeSwitch.gpio.line == 22 && d.modeSwitch.action == "level");
    CHECK(d.modeSwitch.gpio.bias == fdve::GpioLine::Bias::PullUp);
    CHECK((d.display.types == std::vector<std::string>{"ssd1306", "console"}));
    CHECK(d.display.i2cAddress == 0x3D && d.display.rotate);
    CHECK(fdve::parseConfig(std::string(quiet) + "[display]\ntype = \"none\"\n").display.types.size() == 1);
    auto q = [&](const char* extra) { return std::string(quiet) + extra; };
    CHECK(rejects(q("[log]\nlevel = \"verbose\"\n").c_str(), "log.level"));
    CHECK(rejects(q("[modem]\nstart_mode = \"fm\"\n").c_str(), "modem.start_mode"));
    CHECK(rejects(q("[mode_switch]\ntype = \"gpio\"\n").c_str(), "'mode_switch.line' is required"));
    CHECK(rejects(q("[mode_switch]\naction = \"hold\"\n").c_str(), "mode_switch.action"));
    CHECK(rejects(q("[display]\ntype = [\"console\", 3]\n").c_str(), "only strings"));
    CHECK(rejects(q("[display]\ni2c_address = 0x80\n").c_str(), "between"));

    // Menu input and stored volumes.
    CHECK(example.menu.type == "none" && example.menu.i2cAddress == 0x36 && example.menu.timeoutS == 30);
    CHECK(example.radio.playbackVolume == -1 && example.headset.captureVolume == -1);
    auto m = fdve::parseConfig(q(R"(
        [audio.headset]
        playback_volume = 70
        capture_mixer = "Mic"
        [menu]
        type = "gpio"
        line_a = 5
        line_b = 6
        line_button = 13
        steps_per_detent = 2
        reverse = true
    )"));
    CHECK(m.headset.playbackVolume == 70 && m.headset.captureMixer == "Mic");
    CHECK(m.menu.type == "gpio" && m.menu.lineA == 5 && m.menu.lineB == 6 && m.menu.lineButton == 13);
    CHECK(m.menu.stepsPerDetent == 2 && m.menu.reverse && m.menu.activeLow);
    CHECK(fdve::parseConfig(q("[menu]\ntype = \"rackui\"\n")).menu.type == "rackui");
    CHECK(example.menu.txLedLine == 22 && example.menu.rxLedLine == 23 && !example.menu.stateLedsActiveLow);
    auto lamps = fdve::parseConfig(q("[menu]\ntype = \"rackui\"\ntx_led_line = -1\nrx_led_line = 17\nleds = \"follow\"\n"));
    CHECK(lamps.menu.txLedLine == -1 && lamps.menu.rxLedLine == 17 && lamps.menu.leds == "follow");
    CHECK(rejects(q("[menu]\nleds = \"blink\"\n").c_str(), "menu.leds"));
    CHECK(example.menu.shutdownCommand.empty());
    CHECK(fdve::parseConfig(q("[menu]\nshutdown_command = \"sudo -n poweroff\"\n")).menu.shutdownCommand == "sudo -n poweroff");
    CHECK(rejects(q("[menu]\ntype = \"gpio\"\nline_a = 5\n").c_str(), "are required"));
    CHECK(rejects(q("[menu]\ntype = \"knob\"\n").c_str(), "menu.type"));
    CHECK(rejects(q("[menu]\nsteps_per_detent = 3\n").c_str(), "1, 2 or 4"));
    CHECK(rejects(q("[audio.radio]\nplayback_volume = 120\n").c_str(), "between"));

    // Radio control.
    CHECK(example.rig.type == "none" && example.rig.ptt == "cat" && example.rig.pollMs == 1000);
    auto r = fdve::parseConfig(q(R"(
        [rig]
        type = "hamlib"
        model = 3073
        device = "/dev/ttyUSB0"
        baud = 19200
        civ_address = 0x94
        [ptt.output]
        type = "rig"
        tx_delay_ms = 50
    )"));
    CHECK(r.rig.type == "hamlib" && r.rig.model == 3073 && r.rig.device == "/dev/ttyUSB0" && r.rig.baud == 19200);
    CHECK(r.rig.civAddress == 0x94 && r.pttOutput.type == "rig" && r.txDelayMs == 50);
    CHECK(rejects(q("[rig]\ntype = \"hamlib\"\n").c_str(), "'rig.model' is required"));
    CHECK(rejects(q("[rig]\ntype = \"flrig\"\n").c_str(), "rig.type"));
    CHECK(rejects(q("[rig]\nptt = \"vox\"\n").c_str(), "rig.ptt"));
    CHECK(rejects(q("[ptt.output]\ntype = \"rig\"\n").c_str(), "no radio is set up in [rig]"));

    // FreeDV Reporter.
    CHECK(!example.reporting.enabled && example.reporting.frequencyFromRig && !example.reporting.pskReporter);
    const char* withCall = "[ptt.input]\ntype = \"none\"\n[modem]\ncallsign = \"ON6RF\"\n";
    auto rq = [&](const char* extra) { return std::string(withCall) + extra; };
    auto rp = fdve::parseConfig(rq("[reporting]\nenabled = true\ngrid_square = \"JO20sv\"\nfrequency = 14236000\n"
                                   "message = \"Pi 4 + IC-705\"\npsk_reporter = true\n"));
    CHECK(rp.reporting.enabled && rp.reporting.gridSquare == "JO20sv" && !rp.reporting.frequencyFromRig);
    CHECK(rp.reporting.frequencyHz == 14236000 && rp.reporting.message == "Pi 4 + IC-705" && rp.reporting.pskReporter);
    auto rr = fdve::parseConfig(rq("[rig]\ntype = \"hamlib\"\nmodel = 3085\n"
                                   "[reporting]\nenabled = true\ngrid_square = \"JO20\"\nfrequency = \"rig\"\n"));
    CHECK(rr.reporting.frequencyFromRig);
    CHECK(rejects(rq("[reporting]\nenabled = true\nfrequency = 14236000\n").c_str(), "'reporting.grid_square' is empty"));
    CHECK(rejects(q("[reporting]\nenabled = true\ngrid_square = \"JO20\"\nfrequency = 14236000\n").c_str(),
                  "'modem.callsign' is empty"));
    CHECK(rejects(rq("[reporting]\nenabled = true\ngrid_square = \"JO20\"\n").c_str(), "no radio is set up"));
    CHECK(rejects(rq("[reporting]\ngrid_square = \"Brussels\"\n").c_str(), "Maidenhead"));
    CHECK(rejects(rq("[reporting]\nfrequency = \"vfo\"\n").c_str(), "reporting.frequency"));
    CHECK(rejects(rq("[reporting]\nfrequency = 14\n").c_str(), "frequency in Hz"));
    CHECK(fdve::isGridSquare("JO20") && fdve::isGridSquare("jo20SV") && !fdve::isGridSquare("JO2") &&
          !fdve::isGridSquare("ZZ20") && !fdve::isGridSquare("JO20ZZ"));

    // RADE V2 is the only mode. An old file saying RADEV1 still starts, as V2.
    auto old = fdve::parseConfig(q("[modem]\nmode = \"RADEV1\"\n"));
    CHECK(old.mode == "RADEV2" && old.modeMigrated);
    CHECK(rejects(q("[modem]\nmode = \"700D\"\n").c_str(), "modem.mode"));
    // Callsigns: up to 32 characters, with prefixes and suffixes.
    CHECK(fdve::parseConfig(q("[modem]\ncallsign = \"ON/G4ABC/P\"\n")).callsign == "ON/G4ABC/P");
    CHECK(fdve::parseConfig(q("[modem]\ncallsign = \"ABCDEFGHIJKLMNOPQRSTUVWXYZ012345\"\n")).callsign.size() == 32);
    CHECK(rejects(q("[modem]\ncallsign = \"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456\"\n").c_str(), "up to 32"));
    CHECK(rejects(q("[modem]\ncallsign = \"ON6-RF\"\n").c_str(), "up to 32"));
    CHECK(fdve::isCallsign("on6rf") && !fdve::isCallsign("") && !fdve::isCallsign("ON 6RF"));

    // Mistakes are errors, not silent defaults.
    CHECK(rejects("[modem]\nmod = \"RADEV1\"\n", "unknown key 'modem.mod'"));
    CHECK(rejects("[modme]\n", "unknown section 'modme'"));
    CHECK(rejects("[audio.radio]\nsample_rate = \"48000\"\n", "wrong type"));
    CHECK(rejects("[audio.radio]\nsample_rate = 10\n", "between"));
    CHECK(rejects("[ptt.input]\ntype = \"gpio\"\n", "'ptt.input.line' is required"));
    CHECK(rejects("[ptt.input]\ntype = \"none\"\n[ptt.output]\ntype = \"hamlib\"\n", "ptt.output.type"));
    CHECK(rejects("[ptt.input]\ntype = \"none\"\n[display]\ntype = \"oled\"\n", "display.type"));
    CHECK(rejects("[modem\n", "line 1"));

    std::printf(failures == 0 ? "PASS\n" : "FAILED\n");
    return failures == 0 ? 0 : 1;
}
