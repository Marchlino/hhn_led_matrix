/*
 * Shows an ffmpeg video stream on the panels. Pass ffmpeg arguments as you
 * would to ffmpeg, without an output. The program adds the scale and fps
 * filters and writes rgb24 rawvideo to its own stdout.
 *
 *   sudo ./ffmpeg_show [--fit letterbox|stretch|crop] [--size WxH] [--fps N] [ffmpeg args]
 *   sudo ./ffmpeg_show -loglevel error -f v4l2 -video_size 640x480 -i /dev/video0
 *   cat clip.mp4 | sudo ./ffmpeg_show
 *   ffmpeg -loglevel error -i clip.mp4 -f mpegts - | sudo ./ffmpeg_show --fps 30
 *
 * Without -i in the ffmpeg args, input is read from stdin. Output options after
 * the last -i are kept, except -f, -pix_fmt, -vf, -filter:v and a bare "-", which
 * this program sets itself (a -vf given there is kept, ahead of the program's filters).
 *
 * Build on the Pi:
 *   g++ -std=c++17 -O2 -Wall -Wextra -Ithird_party/crow panel_driver.cpp panel_driver_hw.cpp ffmpeg_show.cpp -lpigpio -lpthread -lrt -o ffmpeg_show
 */

#include <pthread.h>
#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "panel_driver.h"

namespace {

volatile std::sig_atomic_t g_stop = 0;

void onSignal(int) {
    g_stop = 1;
}

struct Options {
    std::string fit = "letterbox";
    int width = 179;   // About 3.5 px/cm across the 51.2 cm display.
    int height = 157;  // About 3.5 px/cm across the 44.8 cm display.
    int fps = 30;
    std::vector<std::string> ffmpegArgs;
};

[[noreturn]] void usage(const char* prog) {
    std::fprintf(stderr,
                 "Usage: sudo %s [--fit letterbox|stretch|crop] [--size WxH] [--fps N] [ffmpeg args]\n"
                 "  Without -i in the ffmpeg args, input is read from stdin.\n",
                 prog);
    std::exit(2);
}

Options parseOptions(int argc, char** argv) {
    Options o;
    int i = 1;
    for (; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--fit" && i + 1 < argc) {
            o.fit = argv[++i];
        } else if (arg == "--size" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%dx%d", &o.width, &o.height) != 2 || o.width <= 0 || o.height <= 0) {
                usage(argv[0]);
            }
        } else if (arg == "--fps" && i + 1 < argc) {
            o.fps = std::atoi(argv[++i]);
        } else if (arg == "-h" || arg == "--help") {
            usage(argv[0]);
        } else {
            break;
        }
    }
    if ((o.fit != "letterbox" && o.fit != "stretch" && o.fit != "crop") || o.fps <= 0) {
        usage(argv[0]);
    }
    o.ffmpegArgs.assign(argv + i, argv + argc);
    return o;
}

std::string fitFilter(const Options& o) {
    const std::string size = std::to_string(o.width) + ":" + std::to_string(o.height);
    if (o.fit == "stretch") return "scale=" + size;
    if (o.fit == "crop") return "scale=" + size + ":force_original_aspect_ratio=increase,crop=" + size;
    return "scale=" + size + ":force_original_aspect_ratio=decrease,pad=" + size + ":(ow-iw)/2:(oh-ih)/2:black";
}

std::vector<std::string> buildCommand(const Options& o) {
    const std::vector<std::string>& args = o.ffmpegArgs;
    std::vector<std::string> input;
    std::vector<std::string> output;
    std::vector<std::string> userFilters;

    int lastInput = -1;
    for (int i = 0; i + 1 < static_cast<int>(args.size()); ++i) {
        if (args[i] == "-i") lastInput = i;
    }

    if (lastInput < 0) {
        input = args;
        input.push_back("-i");
        input.push_back("pipe:0");
    } else {
        input.assign(args.begin(), args.begin() + lastInput + 2);
        for (std::size_t i = lastInput + 2; i < args.size(); ++i) {
            const std::string& tok = args[i];
            if (tok == "-") continue;
            if (tok == "-f" || tok == "-pix_fmt") {
                ++i;
                continue;
            }
            if (tok == "-vf" || tok == "-filter:v") {
                if (i + 1 < args.size()) userFilters.push_back(args[++i]);
                continue;
            }
            output.push_back(tok);
        }
    }

    std::string chain;
    for (const std::string& f : userFilters) chain += f + ",";
    chain += "fps=" + std::to_string(o.fps) + "," + fitFilter(o);

    std::vector<std::string> cmd = {"ffmpeg"};
    cmd.insert(cmd.end(), input.begin(), input.end());
    cmd.insert(cmd.end(), output.begin(), output.end());
    cmd.insert(cmd.end(), {"-vf", chain, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"});
    return cmd;
}

// Starts the command with its stdout piped back to readFd. Returns the child pid, or -1.
pid_t spawn(const std::vector<std::string>& cmd, int& readFd) {
    int fds[2];
    if (pipe(fds) != 0) return -1;

    std::vector<char*> argv;
    for (const std::string& s : cmd) argv.push_back(const_cast<char*>(s.c_str()));
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]);
        close(fds[1]);
        execvp(argv[0], argv.data());
        std::perror("exec ffmpeg");
        _exit(127);
    }
    close(fds[1]);
    if (pid < 0) {
        close(fds[0]);
        return -1;
    }
    readFd = fds[0];
    return pid;
}

bool readFully(int fd, std::uint8_t* buf, std::size_t n) {
    std::size_t got = 0;
    while (got < n) {
        const ssize_t r = read(fd, buf + got, n - got);
        if (r < 0 && errno == EINTR) {
            if (g_stop) return false;
            continue;
        }
        if (r <= 0) return false;
        got += static_cast<std::size_t>(r);
    }
    return true;
}

// Samples the frame at each LED centre. The frame's top row is the top of the display (v = 1).
void drawFrame(const std::uint8_t* px, int fw, int fh) {
    const double width = panel_driver::width_cm();
    const double height = panel_driver::height_cm();
    for (const panel_driver::Panel& p : panel_driver::panels()) {
        for (int row = 0; row < p.pixel_h; ++row) {
            for (int col = 0; col < p.pixel_w; ++col) {
                const double x = p.x_cm + (col + 0.5) * p.w_cm / p.pixel_w;
                const double y = p.y_cm + (p.pixel_h - row - 0.5) * p.h_cm / p.pixel_h;
                const double u = x / width;
                const double v = y / height;
                int fx = static_cast<int>(u * fw);
                int fy = static_cast<int>((1.0 - v) * fh);
                fx = fx < 0 ? 0 : (fx >= fw ? fw - 1 : fx);
                fy = fy < 0 ? 0 : (fy >= fh ? fh - 1 : fy);
                const std::uint8_t* c = px + (static_cast<std::size_t>(fy) * fw + fx) * 3;
                panel_driver::draw(u, v, c[0], c[1], c[2]);
            }
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    const Options o = parseOptions(argc, argv);
    const std::vector<std::string> cmd = buildCommand(o);

    std::string error;
    if (!panel_driver::load("panels.json", &error)) {
        std::fprintf(stderr, "load failed: %s\n", error.c_str());
        return 1;
    }
    if (!panel_driver::start(&error)) {
        std::fprintf(stderr, "start failed: %s\n", error.c_str());
        return 1;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    int fd = -1;
    const pid_t pid = spawn(cmd, fd);
    if (pid < 0) {
        std::fprintf(stderr, "could not start ffmpeg\n");
        panel_driver::stop();
        return 1;
    }

    const std::size_t frameBytes = static_cast<std::size_t>(o.width) * o.height * 3;
    std::vector<std::uint8_t> frame(frameBytes);
    auto windowStart = std::chrono::steady_clock::now();
    int shown = 0;

    // The panels must be scanned continuously, not once per video frame, or they flicker.
    std::mutex panelMutex;
    std::atomic<bool> scanning{true};
    std::thread refresh([&]() {
#ifdef __linux__
        // Keeps ffmpeg off this core so it can't interrupt the scan.
        constexpr int kScanCpu = 3;
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(kScanCpu, &set);
        pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
#endif
        const auto runStart = std::chrono::steady_clock::now();
        auto scanWindowStart = runStart;
        int scans = 0;
        while (scanning) {
            {
                std::lock_guard<std::mutex> lock(panelMutex);
                panel_driver::latchFrame();
            }
            panel_driver::scanFrame();
            ++scans;

            const auto now = std::chrono::steady_clock::now();
            const double elapsed = std::chrono::duration<double>(now - scanWindowStart).count();
            if (elapsed >= 1.0) {
                const double sinceStart = std::chrono::duration<double>(now - runStart).count();
                std::fprintf(stderr, "scan t=%.0fs %.1f/s\n", sinceStart, scans / elapsed);
                scans = 0;
                scanWindowStart = now;
            }
        }
    });

    while (!g_stop && readFully(fd, frame.data(), frameBytes)) {
        {
            std::lock_guard<std::mutex> lock(panelMutex);
            drawFrame(frame.data(), o.width, o.height);
        }
        ++shown;

        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - windowStart).count();
        if (elapsed >= 2.0) {
            std::fprintf(stderr, "%.1f fps\n", shown / elapsed);
            shown = 0;
            windowStart = now;
        }
    }

    scanning = false;
    refresh.join();

    close(fd);
    kill(pid, SIGTERM);
    waitpid(pid, nullptr, 0);
    panel_driver::stop();
    return 0;
}
