// Fuzz hyprsunset's IPC command interface: each input is one message written to the daemon's real
// Unix socket ($XDG_RUNTIME_DIR/hypr/.hyprsunset.sock). CIPCSocket's listener thread reads it (up
// to 1024 bytes, as upstream does), runs CHyprsunset::tick() -> CIPCSocket::mainThreadParseRequest()
// (gamma / temperature / identity / reset / profile parsing) and, for an accepted command, reload()
// -> calculateMatrix(); the harness then reads the reply.
//
// State kept across inputs on purpose: the daemon objects and the listener thread (as in the real
// daemon), and a fixed one-profile config parsed once in LLVMFuzzerInitialize so `reset`/`profile`
// reach the profile code. Everything an input can change (KELVIN, GAMMA, MAX_GAMMA, identity,
// ONSWITCH, runOnSwitch) is restored before each input by loadCurrentProfile(), the same call
// main() makes at startup; with exactly one profile it does not depend on the wall clock.
//
// Environment mocking (no upstream code replaced): reload() ends with wl_display_flush(), and
// CHyprsunset::init() (which needs a compositor) never runs, so the harness gives the daemon a real
// libwayland client display over a socketpair with no compositor on the other end, and the stop
// eventfd init() would create so the listener thread can be joined at exit.
#include "src/ConfigManager.hpp"
// src/Hyprsunset.hpp has no include guard; ConfigManager.hpp includes it (as in upstream main.cpp).
#include "src/IPCSocket.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-client.h>

static std::string g_sockPath;
static int         connectDaemon();

static const char kConfig[] = "max-gamma = 150\n"
                              "profile {\n"
                              "    time = 07:30\n"
                              "    temperature = 5000\n"
                              "    gamma = 0.8\n"
                              "    identity = 0\n"
                              "}\n";

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    const char* tmp = getenv("TMPDIR");
    std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/hsipcXXXXXX";
    if (!mkdtemp(tmpl.data())) {
        perror("mkdtemp");
        abort();
    }
    const std::string dir = tmpl;
    setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);
    unsetenv("HYPRLAND_INSTANCE_SIGNATURE");

    const std::string cfg = dir + "/hyprsunset.conf";
    FILE*             f   = fopen(cfg.c_str(), "w");
    if (!f || fwrite(kConfig, 1, sizeof(kConfig) - 1, f) != sizeof(kConfig) - 1 || fclose(f) != 0) {
        perror("config");
        abort();
    }

    // The daemon logs every request to stdout; keep the fuzzer's output readable.
    if (!getenv("HYPRSUNSET_FUZZ_VERBOSE")) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0)
            dup2(devnull, STDOUT_FILENO);
    }

    g_pHyprsunset    = std::make_unique<CHyprsunset>();
    g_pConfigManager = makeUnique<CConfigManager>(cfg);
    g_pConfigManager->init();
    g_pHyprsunset->loadCurrentProfile();

    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) != 0) {
        perror("socketpair");
        abort();
    }
    g_pHyprsunset->state.wlDisplay = wl_display_connect_to_fd(fds[0]);
    if (!g_pHyprsunset->state.wlDisplay)
        abort();
    g_pHyprsunset->m_stopFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);

    g_pIPCSocket = std::make_unique<CIPCSocket>();
    g_ipcSocketAlive.store(true, std::memory_order_release);
    g_pIPCSocket->initialize();
    g_sockPath = dir + "/hypr/.hyprsunset.sock";

    // The listener thread binds the socket asynchronously; wait until it accepts connections.
    int fd;
    while ((fd = connectDaemon()) < 0)
        usleep(1000);
    close(fd);
    return 0;
}

static int connectDaemon() {
    sockaddr_un addr = {.sun_family = AF_UNIX};
    strncpy(addr.sun_path, g_sockPath.c_str(), sizeof(addr.sun_path) - 1);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (sockaddr*)&addr, SUN_LEN(&addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    // The daemon reads one message with a single read() of at most 1024 bytes; a longer write would
    // be split into several messages, so one input is one message of at most that size.
    if (size == 0 || size > 1024)
        return -1;

    {
        std::lock_guard<std::mutex> lg(g_pHyprsunset->m_sEventLoopInternals.loopRequestMutex);
        g_pHyprsunset->kelvinSet                         = false;
        g_pHyprsunset->m_sEventLoopInternals.runOnSwitch = false;
        g_pHyprsunset->loadCurrentProfile();
    }

    int fd = connectDaemon();
    if (fd < 0) {
        perror("connect to the hyprsunset socket");
        abort();
    }
    size_t off = 0;
    while (off < size) {
        ssize_t n = write(fd, data + off, size - off);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            abort();
        off += n;
    }

    // Every handled request gets exactly one reply, written with one write().
    char    reply[4096];
    ssize_t n;
    do {
        n = read(fd, reply, sizeof(reply));
    } while (n < 0 && errno == EINTR);
    close(fd);
    return 0;
}
