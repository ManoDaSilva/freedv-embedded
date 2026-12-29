#pragma once

#include <string>
#include <string_view>

#include "audio/AudioFactory.h"
#include "display/IDisplay.h"
#include "ptt/PttFactory.h"
#include "rig/IRig.h"
#include "ui/MenuInput.h"
#include "util/Log.h"

namespace fdve {

struct SoundCardConfig
{
    std::string type = "alsa";
    std::string captureDevice = "default";
    std::string playbackDevice = "default";
    int sampleRate = 48000;

    // Mixer levels in percent, applied at start-up and set from the menu.
    // -1 leaves the sound card as it is.
    int playbackVolume = -1;
    int captureVolume = -1;
    // Names of the mixer controls to use, as shown by alsamixer. Empty picks one.
    std::string playbackMixer;
    std::string captureMixer;
};

struct ReportingConfig
{
    bool enabled = false;
    std::string gridSquare;
    std::string message;
    bool frequencyFromRig = true; // false: frequencyHz is a fixed value
    long long frequencyHz = 0;
    bool pskReporter = false;
};

// A callsign the RADE V2 text channel can carry: 1 to 32 characters, letters,
// digits and "/" (for prefixes and suffixes such as ON/G4ABC/P).
bool isCallsign(const std::string& text);
constexpr int kMaxCallsignLength = 32;

// "JO20" or "JO20sv", in either case.
bool isGridSquare(const std::string& text);

struct Config
{
    LogLevel logLevel = LogLevel::Info;

    std::string mode = "RADEV2";
    // Set when the file still says "RADEV1", which FreeDV 3.0 removed. The
    // program then runs RADE V2 and warns; saving from the menu fixes the file.
    bool modeMigrated = false;
    std::string callsign;
    bool startAnalog = false; // mode at start-up
    ModeSwitchConfig modeSwitch;

    SoundCardConfig radio;
    SoundCardConfig headset;
    int periodMs = 20;
    int prebufferMs = 160;

    RigConfig rig;

    PttInputConfig pttInput;
    PttOutputConfig pttOutput;
    int txDelayMs = 0;  // PTT out asserted -> modem signal starts
    int txTailMs = 150; // last modem sample queued -> PTT out released

    DisplayConfig display;
    MenuInputConfig menu;
    ReportingConfig reporting;
};

// Both throw std::runtime_error with a readable message on any problem,
// including unknown keys (so a typo does not silently fall back to a default).
Config parseConfig(std::string_view toml);
Config loadConfig(const std::string& path);

} // namespace fdve
