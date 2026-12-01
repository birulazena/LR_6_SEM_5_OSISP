#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

struct Config {
    std::string mode;
    std::string studentId = "016";
    std::string runId = "1";
    uint32_t seed = 2552;
    int count = 20;
    int maxDepth = 10;
    std::string srcSubkey = "Source";
    std::string dstSubkey = "Restored";
    std::string filePath = "data/backup.json";
    std::string logPath = "data/app.log";
};

class Logger {
public:
    explicit Logger(const std::string& path) : file_(path, std::ios::app) {}

    void log(const std::string& op, const std::string& details, const std::string& status, DWORD errCode = 0) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char ts[32];
        std::snprintf(ts, sizeof(ts), "[%02d:%02d:%02d.%03d]",
                      st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

        std::ostringstream oss;
        oss << ts << " " << op;
        if (!details.empty()) oss << " " << details;
        oss << " status=" << status;
        if (errCode != 0) oss << " error=" << errCode;

        std::string line = oss.str();
        std::cout << line << "\n";
        if (file_.is_open()) {
            file_ << line << "\n";
            file_.flush();
        }
    }

private:
    std::ofstream file_;
};

std::string formatWinError(DWORD code) {
    LPSTR buf = nullptr;
    DWORD len = FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPSTR>(&buf), 0, nullptr);

    std::string msg = "Unknown error";
    if (len > 0 && buf != nullptr) {
        msg.assign(buf, len);
        while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n')) {
            msg.pop_back();
        }
        LocalFree(buf);
    }
    return msg;
}

void reportApiError(Logger& logger, const std::string& funcName, LSTATUS code, const std::string& operation) {
    std::string desc = formatWinError(static_cast<DWORD>(code));
    std::cerr << "[ERROR] Function: " << funcName
              << " | Code: " << code
              << " | Operation: " << operation
              << " | Description: " << desc << "\n";
    logger.log("API_ERROR", "func=" + funcName + " op=\"" + operation + "\"", "FAIL", static_cast<DWORD>(code));
}

bool isSafeRelativeSubkey(const std::string& s) {
    if (s.empty()) return false;
    if (s.find("..") != std::string::npos) return false;
    if (s.front() == '\\' || s.front() == '/') return false;
    if (s.find(':') != std::string::npos) return false;
    return true;
}

std::string buildBaseRunPath(const Config& cfg) {
    return "Software\\OSiSP\\Lab06\\Student_" + cfg.studentId + "\\Run_" + cfg.runId;
}

void printUsage() {
    std::cout << "Usage:\n"
              << "  reg_backup.exe --mode <generate|export|import|verify|clean> [options]\n"
              << "Options:\n"
              << "  --student-id <id>   Student ID (default: 016)\n"
              << "  --run-id <id>       Run ID (default: 1)\n"
              << "  --seed <num>        PRNG seed (default: 2552)\n"
              << "  --count <num>       Number of values to generate (default: 20)\n"
              << "  --max-depth <num>   Max recursion depth (default: 10)\n"
              << "  --src <subkey>      Source subkey under Run_<id> (default: Source)\n"
              << "  --dst <subkey>      Destination subkey under Run_<id> (default: Restored)\n"
              << "  --file <path>       JSON file path (default: data/backup.json)\n"
              << "  --log <path>        Log file path (default: data/app.log)\n";
}

bool parseArgs(int argc, char* argv[], Config& cfg) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto needVal = [&](const std::string& name) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << name << "\n";
                return "";
            }
            return argv[++i];
        };

        if (arg == "--mode") cfg.mode = needVal(arg);
        else if (arg == "--student-id") cfg.studentId = needVal(arg);
        else if (arg == "--run-id") cfg.runId = needVal(arg);
        else if (arg == "--seed") cfg.seed = static_cast<uint32_t>(std::stoul(needVal(arg)));
        else if (arg == "--count") cfg.count = std::stoi(needVal(arg));
        else if (arg == "--max-depth") cfg.maxDepth = std::stoi(needVal(arg));
        else if (arg == "--src") cfg.srcSubkey = needVal(arg);
        else if (arg == "--dst") cfg.dstSubkey = needVal(arg);
        else if (arg == "--file") cfg.filePath = needVal(arg);
        else if (arg == "--log") cfg.logPath = needVal(arg);
        else if (arg == "--help" || arg == "-h") {
            printUsage();
            return false;
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            return false;
        }
    }
    if (cfg.mode.empty()) {
        printUsage();
        return false;
    }
    return true;
}

int main(int argc, char* argv[]) {
    Config cfg;
    if (!parseArgs(argc, argv, cfg)) {
        return 1;
    }
    if (!isSafeRelativeSubkey(cfg.srcSubkey) || !isSafeRelativeSubkey(cfg.dstSubkey)) {
        std::cerr << "[ERROR] Unsafe subkey path. Operations are restricted to the study branch.\n";
        return 1;
    }

    Logger logger(cfg.logPath);
    std::string basePath = buildBaseRunPath(cfg);
    logger.log("APP_START", "mode=" + cfg.mode + " base=HKCU\\" + basePath, "OK");

    // Заглушка Этапа 1
    std::cout << "Mode '" << cfg.mode << "' is not implemented yet.\n";

    logger.log("APP_EXIT", "mode=" + cfg.mode, "OK");
    return 0;
}