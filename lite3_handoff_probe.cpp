// Ownership request probe; no explicit joint command, reset, or Dreamer policy.
// Disassembly of the installed SDK shows ROBOT mode internally sends one
// damping command (Kd=5), sleeps for 2 s, then requests ROBOT ownership.
// Run on the robot only with an independently maintained, manufacturer-supported
// driver inhibit which remains active across BOTH ownership mode requests.
#include <chrono>
#include <csignal>
#include <exception>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>
#include "sender.h"

namespace {
volatile std::sig_atomic_t interrupted = 0;
void signal_handler(int) { interrupted = 1; }

void log(const char* message) {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    std::cout << ms << " " << message << std::endl;
}
}

int main(int argc, char** argv) {
    const std::string option = argc == 2 ? argv[1] : "";
    const bool stop_window = option == "--stop-window";
    if (option == "--dry-run") {
        log("DRY RUN: would request SDK ownership, then request ROBOT ownership.");
        log("Installed ROBOT interface internally sends damping and sleeps 2 s.");
        log("No SDK object constructed and no messages sent.");
        return 0;
    }
    if ((option != "--drives-inhibited" && !stop_window) || !isatty(STDIN_FILENO)) {
        std::cerr << "Usage: lite3_handoff_probe --dry-run | --drives-inhibited | --stop-window\n";
        return 2;
    }
    std::cout << "Proceed only if manufacturer-supported drive inhibit is independently maintained\n"
                 "and neither SDK nor ROBOT mode requests can enable the motors.\n"
                 "A normal handheld soft stop alone is not proof of this condition.\n"
                 "ROBOT request internally sends damping; keep inhibit active after exit.\n";
    if (stop_window)
        std::cout << "A separate operator must be ready on the connected handheld STOP;\n"
                     "press STOP once when the prompt appears. No position/velocity targets sent explicitly.\n";
    std::cout << "Type INHIBITED to confirm: " << std::flush;
    std::string answer;
    if (!std::getline(std::cin, answer) || answer != "INHIBITED") return 2;
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
    Sender* sender = nullptr;
    int result = 0;
    try {
        if (interrupted) return 1;
        // Endpoint from the user's Lite3 hardware configuration.
        sender = new Sender("192.168.2.1", 43893);
        if (interrupted) return 1;
        log("Requesting SDK ownership (no explicit reset or joint command)");
        sender->ControlGet(SDK);
        log("SDK request returned; firmware ownership not acknowledged");
        // One fixed observation window only, no repeated requests or
        // keepalive joint commands. The firmware may time out sooner.
        if (stop_window) log("HANDHELD OPERATOR: PRESS STOP NOW");
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(stop_window ? 750 : 20);
        while (!interrupted && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } catch (const std::exception& e) {
        std::cerr << "Request error: " << e.what() << std::endl;
        result = 1;
    } catch (...) {
        std::cerr << "Unknown request error" << std::endl;
        result = 1;
    }
    if (sender) {
        try {
            log("Requesting ROBOT ownership (known internal damping and 2 s wait)");
            sender->ControlGet(ROBOT);
            log("ROBOT request returned; firmware ownership not acknowledged");
        } catch (...) {
            log("Return request failed; keep the independent drive inhibit active.");
            result = 1;
        }
    }
    // SDK object lifetime ends with this short process, avoiding undocumented
    // destructor/thread side effects. Never re-enable drives from this program.
    log("Finished probe; keep drives inhibited. NOT ownership/stop clearance.");
    return interrupted ? 1 : result;
}
