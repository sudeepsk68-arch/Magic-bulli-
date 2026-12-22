#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <csignal>
#include <cstring>
#include <cstdint>
#include <unistd.h>
#include <dirent.h>
#include <sched.h>
#include <sys/resource.h>
#include <thread>
#include <chrono>

static volatile sig_atomic_t g_running = 1;
static const char* PID_FILE = "/data/local/tmp/.sudeep_engine.pid";

void handle_signal(int) {
    g_running = 0;
}

// Replaces start_coco.sh killall logic
void enforce_single_instance() {
    std::ifstream in(PID_FILE);
    pid_t old_pid = 0;
    if (in >> old_pid && old_pid > 1 && old_pid != getpid()) {
        if (kill(old_pid, 0) == 0) {
            std::cout << "[*] Stopping old instance (PID " << old_pid << ")...\n";
            kill(old_pid, SIGKILL);
            usleep(200000);
        }
    }
    std::ofstream out(PID_FILE, std::ios::trunc);
    out << getpid() << "\n";
}

// Replaces "nice -n 19 taskset 03"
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
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    std::cout << "========================================\n";
    std::cout << "      SUDEEP NATIVE ARM64 ENGINE        \n";
    std::cout << "          Credit: @SUDEEPSK44           \n";
    std::cout << "========================================\n";

    enforce_single_instance();
    optimize_process();
    std::cout << "[+] Self-optimized (nice 19, cores 0-1, PID " << getpid() << ")\n";

    pid_t pid = find_pid("com.pubg.imobile");
    if (pid <= 0) {
        std::cout << "[-] BGMI not running. Open BGMI first.\n";
        unlink(PID_FILE);
        return 1;
    }

    uintptr_t ue4_base = find_module_base(pid, "libUE4.so");
    std::cout << "[+] BGMI PID      : " << pid << "\n";
    std::cout << "[+] libUE4.so Base: 0x" << std::hex << ue4_base << std::dec << "\n";

    // Main capped loop (~60Hz, <2% CPU) — Driver & UE4 logic plugs in here next
    while (g_running) {
        if (kill(pid, 0) != 0) {
            std::cout << "[*] BGMI closed. Exiting cleanly.\n";
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    unlink(PID_FILE);
    std::cout << "[+] Exited cleanly.\n";
    return 0;
}
