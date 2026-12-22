#include <iostream>
#include <fstream>
#include <string>
#include <csignal>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <unistd.h>
#include <dirent.h>
#include <sched.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <thread>
#include <chrono>

static volatile sig_atomic_t g_running = 1;
static const char* PID_FILE = "/data/local/tmp/.sudeep_engine.pid";
static const char* LOG_FILE = "/data/local/tmp/sudeep_engine.log";
static const char* TARGET_PKG = "com.pubg.imobile";

void handle_signal(int) {
    g_running = 0;
}

void write_log(const std::string& msg) {
    std::ofstream log(LOG_FILE, std::ios::app);
    if (log.is_open()) {
        log << msg << "\n";
    }
}

bool is_our_process(pid_t pid) {
    if (pid <= 1 || kill(pid, 0) != 0) return false;
    std::ifstream cmd("/proc/" + std::to_string(pid) + "/cmdline");
    std::string name;
    std::getline(cmd, name, '\0');
    return name.find("sudeep_engine") != std::string::npos;
}

// Returns true if an existing instance was found and stopped (toggle OFF)
bool toggle_stop_if_running() {
    std::ifstream in(PID_FILE);
    pid_t old_pid = 0;
    if (in >> old_pid && is_our_process(old_pid)) {
        std::cout << "[*] Engine already running (PID " << old_pid << ") - Stopping...\n";
        kill(old_pid, SIGTERM);
        for (int i = 0; i < 10 && kill(old_pid, 0) == 0; ++i) {
            usleep(100000);
        }
        if (kill(old_pid, 0) == 0) {
            kill(old_pid, SIGKILL);
        }
        unlink(PID_FILE);
        write_log("[*] Stopped by user toggle.");
        std::cout << "[+] Stopped cleanly.\n";
        return true;
    }
    return false;
}

void optimize_process() {
    setpriority(PRIO_PROCESS, 0, 19);
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(0, &mask);
    CPU_SET(1, &mask);
    sched_setaffinity(0, sizeof(mask), &mask);
}

pid_t find_pid(const std::string& pkg) {
    DIR* dir = opendir("/proc");
    if (!dir) return -1;
    struct dirent* ent;
    while ((ent = readdir(dir)) != nullptr) {
        if (ent->d_type != DT_DIR) continue;
        pid_t pid = atoi(ent->d_name);
        if (pid <= 0) continue;

        std::ifstream cmd("/proc/" + std::string(ent->d_name) + "/cmdline");
        std::string name;
        std::getline(cmd, name, '\0');
        if (name == pkg) {
            closedir(dir);
            return pid;
        }
    }
    closedir(dir);
    return -1;
}

uintptr_t find_module_base(pid_t pid, const std::string& lib_name) {
    std::ifstream maps("/proc/" + std::to_string(pid) + "/maps");
    std::string line;
    while (std::getline(maps, line)) {
        if (line.find(lib_name) != std::string::npos) {
            size_t dash = line.find('-');
            if (dash != std::string::npos) {
                return std::stoull(line.substr(0, dash), nullptr, 16);
            }
        }
    }
    return 0;
}

int main() {
    std::cout << "========================================\n";
    std::cout << "      SUDEEP NATIVE ARM64 ENGINE        \n";
    std::cout << "          Credit: @SUDEEPSK44           \n";
    std::cout << "========================================\n";

    // 1-tap toggle: if already running, stop it and exit
    if (toggle_stop_if_running()) {
        return 0;
    }

    // Reset log and detach into background so MT Manager returns immediately
    std::ofstream clear_log(LOG_FILE, std::ios::trunc);
    clear_log.close();

    pid_t child = fork();
    if (child < 0) {
        std::cerr << "[-] Failed to start background process.\n";
        return 1;
    }
    if (child > 0) {
        std::cout << "[+] Started in background (PID " << child << ")\n";
        std::cout << "[+] Auto-waiting for BGMI... (tap again to stop)\n";
        std::cout << "[+] Log: " << LOG_FILE << "\n";
        return 0;
    }

    // Background daemon setup
    setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        dup2(devnull, STDOUT_FILENO);
        dup2(devnull, STDERR_FILENO);
        if (devnull > 2) close(devnull);
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    {
        std::ofstream out(PID_FILE, std::ios::trunc);
        out << getpid() << "\n";
    }

    optimize_process();
    write_log("[+] Engine started (PID " + std::to_string(getpid()) + ", nice 19, cores 0-1)");
    write_log("[*] Waiting for BGMI (com.pubg.imobile)...");

    // Auto-wait until BGMI is open and libUE4.so is loaded
    pid_t game_pid = -1;
    uintptr_t ue4_base = 0;
    while (g_running) {
        game_pid = find_pid(TARGET_PKG);
        if (game_pid > 0) {
            ue4_base = find_module_base(game_pid, "libUE4.so");
            if (ue4_base != 0) break;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    if (!g_running) {
        unlink(PID_FILE);
        write_log("[+] Exited before BGMI launched.");
        return 0;
    }

    char buf[128];
    snprintf(buf, sizeof(buf), "[+] Attached -> BGMI PID: %d | libUE4.so: 0x%lx",
             game_pid, (unsigned long)ue4_base);
    write_log(buf);

    // Main 60Hz loop (~1% CPU) — Driver & game logic plugs in here next
    while (g_running) {
        if (kill(game_pid, 0) != 0) {
            write_log("[*] BGMI closed. Exiting cleanly.");
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    unlink(PID_FILE);
    write_log("[+] Engine exited cleanly.");
    return 0;
}
