// Fuzz hyprsunset's config file (`hyprsunset -c <file>`): replays main()'s startup sequence on the
// input — CConfigManager(path) + init() (hyprlang parse with hyprsunset's schema: max-gamma and the
// anonymous `profile {}` category), CHyprsunset::loadCurrentProfile() (getSunsetProfiles: "HH:MM"
// time parsing, any_cast of each value, profile sort, current-profile selection) and
// calculateMatrix() (temperature/gamma range checks, matrixForKelvin). It stops where main() calls
// CHyprsunset::init(), which needs a Wayland compositor. main() catches nothing here, so any
// exception escaping this sequence would terminate the daemon and is left to crash.
//
// State kept across inputs: one CHyprsunset (its destructor expects init() to have run) whose
// fields are reset to the constructor defaults before each input, and a scratch file the input is
// written to. The config manager is rebuilt per input. Note: with two or more profiles upstream
// picks the current one from the wall clock (CHyprsunset::currentProfile), so which profile's
// values reach calculateMatrix() depends on the time of day; with zero or one it does not.
// on-switch commands are never executed (that only happens in the event loop, not started here).
#include "src/ConfigManager.hpp"
// src/Hyprsunset.hpp has no include guard; ConfigManager.hpp includes it (as in upstream main.cpp).

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <unistd.h>

static std::string g_path;

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    const char* tmp  = getenv("TMPDIR");
    std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/hsconfXXXXXX";
    int         fd   = mkstemp(tmpl.data());
    if (fd < 0) {
        perror("mkstemp");
        abort();
    }
    close(fd);
    g_path = tmpl;

    if (!getenv("HYPRSUNSET_FUZZ_VERBOSE")) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0)
            dup2(devnull, STDOUT_FILENO);
    }

    g_pHyprsunset = std::make_unique<CHyprsunset>();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    FILE* f = fopen(g_path.c_str(), "wb");
    if (!f || (size && fwrite(data, 1, size, f) != size) || fclose(f) != 0)
        abort();

    CHyprsunset& hs = *g_pHyprsunset;
    hs.MAX_GAMMA    = 1.0f;
    hs.GAMMA        = 1.0f;
    hs.KELVIN       = 6000;
    hs.ONSWITCH     = "";
    hs.kelvinSet    = false;
    hs.identity     = false;
    hs.m_sEventLoopInternals.runOnSwitch = false;

    g_pConfigManager = makeUnique<CConfigManager>(g_path);
    g_pConfigManager->init();

    hs.loadCurrentProfile();
    if (hs.ONSWITCH != "")
        hs.scheduleOnSwitch();
    hs.calculateMatrix();

    g_pConfigManager.reset();
    return 0;
}
