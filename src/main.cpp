#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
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

struct RegValue {
    std::string name;
    DWORD type = REG_NONE;
    std::string data;
};

struct RegNode {
    std::string name;
    std::vector<RegValue> values;
    std::vector<RegNode> subkeys;
};

struct Stats {
    int keys = 0;
    int values = 0;
    int errors = 0;
};

class RegKeyGuard {
public:
    RegKeyGuard() = default;
    explicit RegKeyGuard(HKEY k) : key_(k) {}
    ~RegKeyGuard() { close(); }
    RegKeyGuard(const RegKeyGuard&) = delete;
    RegKeyGuard& operator=(const RegKeyGuard&) = delete;

    HKEY* put() { close(); return &key_; }
    HKEY get() const { return key_; }
    void close() {
        if (key_ != nullptr) {
            RegCloseKey(key_);
            key_ = nullptr;
        }
    }

private:
    HKEY key_ = nullptr;
};

class Timer {
public:
    Timer() {
        QueryPerformanceFrequency(&freq_);
        QueryPerformanceCounter(&start_);
    }
    double elapsedMs() const {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return static_cast<double>(now.QuadPart - start_.QuadPart) * 1000.0 / static_cast<double>(freq_.QuadPart);
    }

private:
    LARGE_INTEGER freq_{};
    LARGE_INTEGER start_{};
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

bool isSafeIdToken(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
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

std::string typeToString(DWORD type) {
    switch (type) {
        case REG_SZ: return "REG_SZ";
        case REG_DWORD: return "REG_DWORD";
        case REG_QWORD: return "REG_QWORD";
        case REG_BINARY: return "REG_BINARY";
        default: return "UNKNOWN";
    }
}

DWORD stringToType(const std::string& s) {
    if (s == "REG_SZ") return REG_SZ;
    if (s == "REG_DWORD") return REG_DWORD;
    if (s == "REG_QWORD") return REG_QWORD;
    if (s == "REG_BINARY") return REG_BINARY;
    return REG_NONE;
}

std::string bytesToHex(const std::vector<BYTE>& bytes, DWORD len) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(len * 2);
    for (DWORD i = 0; i < len; ++i) {
        out.push_back(hex[(bytes[i] >> 4) & 0x0F]);
        out.push_back(hex[bytes[i] & 0x0F]);
    }
    return out;
}

bool hexToBytes(const std::string& hex, std::vector<BYTE>& out) {
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    auto fromHex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    for (size_t i = 0; i < hex.size(); i += 2) {
        int hi = fromHex(hex[i]);
        int lo = fromHex(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<BYTE>((hi << 4) | lo));
    }
    return true;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

void writeNodeJson(const RegNode& node, std::ostream& os, int indent) {
    std::string pad(indent, ' ');
    std::string pad2(indent + 2, ' ');
    std::string pad4(indent + 4, ' ');

    os << pad << "{\n";
    os << pad2 << "\"name\": \"" << jsonEscape(node.name) << "\",\n";

    os << pad2 << "\"values\": [";
    if (!node.values.empty()) os << "\n";
    for (size_t i = 0; i < node.values.size(); ++i) {
        const auto& v = node.values[i];
        os << pad4 << "{\"name\": \"" << jsonEscape(v.name)
           << "\", \"type\": \"" << typeToString(v.type)
           << "\", \"data\": \"" << jsonEscape(v.data) << "\"}";
        if (i + 1 < node.values.size()) os << ",";
        os << "\n";
    }
    os << (node.values.empty() ? "" : pad2) << "],\n";

    os << pad2 << "\"subkeys\": [";
    if (!node.subkeys.empty()) os << "\n";
    for (size_t i = 0; i < node.subkeys.size(); ++i) {
        writeNodeJson(node.subkeys[i], os, indent + 4);
        if (i + 1 < node.subkeys.size()) os << ",";
        os << "\n";
    }
    os << (node.subkeys.empty() ? "" : pad2) << "]\n";
    os << pad << "}";
}

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : s_(src) {}

    bool parseNode(RegNode& node) {
        skipWs();
        if (!consume('{')) return false;
        while (true) {
            skipWs();
            if (peek() == '}') { ++pos_; return true; }
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (!consume(':')) return false;
            skipWs();

            if (key == "name") {
                if (!parseString(node.name)) return false;
            } else if (key == "values") {
                if (!parseValuesArray(node.values)) return false;
            } else if (key == "subkeys") {
                if (!parseSubkeysArray(node.subkeys)) return false;
            } else {
                return false;
            }

            skipWs();
            if (peek() == ',') { ++pos_; continue; }
            if (peek() == '}') { ++pos_; return true; }
            return false;
        }
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    char peek() const { return pos_ < s_.size() ? s_[pos_] : '\0'; }

    void skipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool consume(char c) {
        if (peek() == c) { ++pos_; return true; }
        return false;
    }

    bool parseString(std::string& out) {
        out.clear();
        if (!consume('"')) return false;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) return false;
                        unsigned int code = std::stoul(s_.substr(pos_, 4), nullptr, 16);
                        pos_ += 4;
                        out.push_back(static_cast<char>(code & 0xFF));
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseValueObj(RegValue& v) {
        skipWs();
        if (!consume('{')) return false;
        std::string typeStr;
        while (true) {
            skipWs();
            if (peek() == '}') {
                ++pos_;
                v.type = stringToType(typeStr);
                return v.type != REG_NONE;
            }
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (!consume(':')) return false;
            skipWs();

            std::string val;
            if (!parseString(val)) return false;
            if (key == "name") v.name = val;
            else if (key == "type") typeStr = val;
            else if (key == "data") v.data = val;
            else return false;

            skipWs();
            if (peek() == ',') { ++pos_; continue; }
            if (peek() == '}') {
                ++pos_;
                v.type = stringToType(typeStr);
                return v.type != REG_NONE;
            }
            return false;
        }
    }

    bool parseValuesArray(std::vector<RegValue>& vals) {
        if (!consume('[')) return false;
        skipWs();
        if (peek() == ']') { ++pos_; return true; }
        while (true) {
            RegValue v;
            if (!parseValueObj(v)) return false;
            vals.push_back(std::move(v));
            skipWs();
            if (peek() == ',') { ++pos_; continue; }
            if (peek() == ']') { ++pos_; return true; }
            return false;
        }
    }

    bool parseSubkeysArray(std::vector<RegNode>& subs) {
        if (!consume('[')) return false;
        skipWs();
        if (peek() == ']') { ++pos_; return true; }
        while (true) {
            RegNode child;
            if (!parseNode(child)) return false;
            subs.push_back(std::move(child));
            skipWs();
            if (peek() == ',') { ++pos_; continue; }
            if (peek() == ']') { ++pos_; return true; }
            return false;
        }
    }
};

bool setRegValue(HKEY hKey, const RegValue& v, Logger& logger, Stats& stats) {
    LSTATUS st = ERROR_SUCCESS;
    try {
        if (v.type == REG_SZ) {
            st = RegSetValueExA(hKey, v.name.c_str(), 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(v.data.c_str()),
                                static_cast<DWORD>(v.data.size() + 1));
        } else if (v.type == REG_DWORD) {
            DWORD val = static_cast<DWORD>(std::stoul(v.data));
            st = RegSetValueExA(hKey, v.name.c_str(), 0, REG_DWORD,
                                reinterpret_cast<const BYTE*>(&val), sizeof(val));
        } else if (v.type == REG_QWORD) {
            uint64_t val = std::stoull(v.data);
            st = RegSetValueExA(hKey, v.name.c_str(), 0, REG_QWORD,
                                reinterpret_cast<const BYTE*>(&val), sizeof(val));
        } else if (v.type == REG_BINARY) {
            std::vector<BYTE> bin;
            if (!hexToBytes(v.data, bin)) {
                logger.log("REG_SET", "value=" + v.name + " reason=invalid_hex", "FAIL");
                ++stats.errors;
                return false;
            }
            st = RegSetValueExA(hKey, v.name.c_str(), 0, REG_BINARY,
                                bin.empty() ? nullptr : bin.data(),
                                static_cast<DWORD>(bin.size()));
        } else {
            ++stats.errors;
            return false;
        }
    } catch (const std::exception&) {
        logger.log("REG_SET", "value=" + v.name + " reason=invalid_number", "FAIL");
        ++stats.errors;
        return false;
    }

    if (st != ERROR_SUCCESS) {
        reportApiError(logger, "RegSetValueExA", st, "set value " + v.name);
        ++stats.errors;
        return false;
    }
    ++stats.values;
    return true;
}

bool exportTreeRec(HKEY parentKey, const std::string& subPath, const std::string& nodeName,
                   int depth, int maxDepth, RegNode& outNode, Logger& logger, Stats& stats) {
    RegKeyGuard guard;
    LSTATUS st = RegOpenKeyExA(parentKey, subPath.c_str(), 0, KEY_READ, guard.put());
    if (st != ERROR_SUCCESS) {
        reportApiError(logger, "RegOpenKeyExA", st, "open " + subPath);
        ++stats.errors;
        return false;
    }
    ++stats.keys;
    outNode.name = nodeName;

    DWORD maxSubkeyLen = 0, maxValNameLen = 0, maxValDataLen = 0;
    st = RegQueryInfoKeyA(guard.get(), nullptr, nullptr, nullptr, nullptr, &maxSubkeyLen,
                          nullptr, nullptr, &maxValNameLen, &maxValDataLen, nullptr, nullptr);
    if (st != ERROR_SUCCESS) {
        reportApiError(logger, "RegQueryInfoKeyA", st, "query info " + subPath);
        ++stats.errors;
        return false;
    }

    std::vector<char> valNameBuf(maxValNameLen + 2);
    std::vector<BYTE> valDataBuf(maxValDataLen + 4);

    for (DWORD idx = 0;; ++idx) {
        DWORD nameLen = static_cast<DWORD>(valNameBuf.size());
        DWORD dataLen = static_cast<DWORD>(valDataBuf.size());
        DWORD type = 0;
        st = RegEnumValueA(guard.get(), idx, valNameBuf.data(), &nameLen,
                           nullptr, &type, valDataBuf.data(), &dataLen);
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st != ERROR_SUCCESS) {
            reportApiError(logger, "RegEnumValueA", st, "enum value in " + subPath);
            ++stats.errors;
            return false;
        }

        RegValue rv;
        rv.name.assign(valNameBuf.data(), nameLen);
        rv.type = type;

        if (type == REG_SZ) {
            std::string s(reinterpret_cast<const char*>(valDataBuf.data()), dataLen);
            while (!s.empty() && s.back() == '\0') s.pop_back();
            rv.data = s;
        } else if (type == REG_DWORD && dataLen >= sizeof(DWORD)) {
            DWORD val = 0;
            std::memcpy(&val, valDataBuf.data(), sizeof(DWORD));
            rv.data = std::to_string(val);
        } else if (type == REG_QWORD && dataLen >= sizeof(uint64_t)) {
            uint64_t val = 0;
            std::memcpy(&val, valDataBuf.data(), sizeof(uint64_t));
            rv.data = std::to_string(val);
        } else if (type == REG_BINARY) {
            rv.data = bytesToHex(valDataBuf, dataLen);
        } else {
            continue;
        }

        outNode.values.push_back(std::move(rv));
        ++stats.values;
    }

    if (depth < maxDepth) {
        std::vector<char> subNameBuf(maxSubkeyLen + 2);
        for (DWORD idx = 0;; ++idx) {
            DWORD nameLen = static_cast<DWORD>(subNameBuf.size());
            st = RegEnumKeyExA(guard.get(), idx, subNameBuf.data(), &nameLen,
                               nullptr, nullptr, nullptr, nullptr);
            if (st == ERROR_NO_MORE_ITEMS) break;
            if (st != ERROR_SUCCESS) {
                reportApiError(logger, "RegEnumKeyExA", st, "enum subkey in " + subPath);
                ++stats.errors;
                return false;
            }
            std::string childName(subNameBuf.data(), nameLen);
            RegNode childNode;
            if (!exportTreeRec(guard.get(), childName, childName, depth + 1, maxDepth, childNode, logger, stats)) {
                return false;
            }
            outNode.subkeys.push_back(std::move(childNode));
        }
    }

    return true;
}

bool importTreeRec(HKEY parentKey, const std::string& subPath, const RegNode& node,
                   Logger& logger, Stats& stats) {
    RegKeyGuard guard;
    LSTATUS st = RegCreateKeyExA(parentKey, subPath.c_str(), 0, nullptr,
                                 REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, guard.put(), nullptr);
    if (st != ERROR_SUCCESS) {
        reportApiError(logger, "RegCreateKeyExA", st, "create " + subPath);
        ++stats.errors;
        return false;
    }
    ++stats.keys;

    for (const auto& v : node.values) {
        if (!setRegValue(guard.get(), v, logger, stats)) return false;
    }
    for (const auto& child : node.subkeys) {
        if (!importTreeRec(guard.get(), child.name, child, logger, stats)) return false;
    }
    return true;
}

bool deleteSubkeyIfExists(const std::string& fullPath, Logger& logger) {
    LSTATUS st = RegDeleteTreeA(HKEY_CURRENT_USER, fullPath.c_str());
    if (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    reportApiError(logger, "RegDeleteTreeA", st, "delete " + fullPath);
    return false;
}

void sortTree(RegNode& node) {
    std::sort(node.values.begin(), node.values.end(),
              [](const RegValue& a, const RegValue& b) { return a.name < b.name; });
    std::sort(node.subkeys.begin(), node.subkeys.end(),
              [](const RegNode& a, const RegNode& b) { return a.name < b.name; });
    for (auto& child : node.subkeys) {
        sortTree(child);
    }
}

void compareNodes(const RegNode& a, const RegNode& b, const std::string& relPath, int& diffs) {
    if (a.values.size() != b.values.size()) {
        std::cerr << "[DIFF] " << relPath << ": value count mismatch ("
                  << a.values.size() << " vs " << b.values.size() << ")\n";
        ++diffs;
    } else {
        for (size_t i = 0; i < a.values.size(); ++i) {
            const auto& va = a.values[i];
            const auto& vb = b.values[i];
            if (va.name != vb.name || va.type != vb.type || va.data != vb.data) {
                std::cerr << "[DIFF] " << relPath << "\\" << va.name
                          << " mismatch (type/data/name)\n";
                ++diffs;
            }
        }
    }

    if (a.subkeys.size() != b.subkeys.size()) {
        std::cerr << "[DIFF] " << relPath << ": subkey count mismatch ("
                  << a.subkeys.size() << " vs " << b.subkeys.size() << ")\n";
        ++diffs;
        return;
    }

    for (size_t i = 0; i < a.subkeys.size(); ++i) {
        if (a.subkeys[i].name != b.subkeys[i].name) {
            std::cerr << "[DIFF] " << relPath << ": subkey name mismatch ("
                      << a.subkeys[i].name << " vs " << b.subkeys[i].name << ")\n";
            ++diffs;
            continue;
        }
        std::string childPath = relPath.empty() ? a.subkeys[i].name : (relPath + "\\" + a.subkeys[i].name);
        compareNodes(a.subkeys[i], b.subkeys[i], childPath, diffs);
    }
}

int runGenerate(const Config& cfg, Logger& logger) {
    std::string fullPath = buildBaseRunPath(cfg) + "\\" + cfg.srcSubkey;
    if (!deleteSubkeyIfExists(fullPath, logger)) return 1;

    Timer timer;
    Stats stats;
    std::mt19937 rng(cfg.seed);

    std::vector<std::string> relKeys = {
        "",
        "Settings",
        "Settings\\Network",
        "Cache",
        "Profile",
        "Profile\\Security"
    };

    std::vector<RegKeyGuard> handles(relKeys.size());
    for (size_t i = 0; i < relKeys.size(); ++i) {
        std::string p = relKeys[i].empty() ? fullPath : (fullPath + "\\" + relKeys[i]);
        LSTATUS st = RegCreateKeyExA(HKEY_CURRENT_USER, p.c_str(), 0, nullptr,
                                     REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, handles[i].put(), nullptr);
        if (st != ERROR_SUCCESS) {
            reportApiError(logger, "RegCreateKeyExA", st, "create " + p);
            return 1;
        }
        ++stats.keys;
    }

    for (int i = 0; i < cfg.count; ++i) {
        size_t keyIdx = static_cast<size_t>(i) % relKeys.size();
        RegValue v;
        v.name = "val_" + std::to_string(i);

        int kind = i % 4;
        if (kind == 0) {
            v.type = REG_SZ;
            v.data = "item_" + std::to_string(i) + "_seed_" + std::to_string(rng() % 10000);
        } else if (kind == 1) {
            v.type = REG_DWORD;
            v.data = std::to_string(static_cast<uint32_t>(rng()));
        } else if (kind == 2) {
            v.type = REG_QWORD;
            uint64_t hi = static_cast<uint64_t>(rng());
            uint64_t lo = static_cast<uint64_t>(rng());
            v.data = std::to_string((hi << 32) | lo);
        } else {
            v.type = REG_BINARY;
            size_t len = 8 + (rng() % 17);
            std::vector<BYTE> bin(len);
            for (size_t b = 0; b < len; ++b) bin[b] = static_cast<BYTE>(rng() & 0xFF);
            v.data = bytesToHex(bin, static_cast<DWORD>(len));
        }

        if (!setRegValue(handles[keyIdx].get(), v, logger, stats)) return 1;
    }

    double ms = timer.elapsedMs();
    logger.log("REG_GENERATE", "path=" + fullPath + " keys=" + std::to_string(stats.keys) +
               " values=" + std::to_string(stats.values), "OK");
    std::cout << std::fixed << std::setprecision(3)
              << "METRIC mode=generate keys=" << stats.keys
              << " values=" << stats.values
              << " time_ms=" << ms
              << " errors=" << stats.errors << "\n";
    return 0;
}

int runExport(const Config& cfg, Logger& logger) {
    std::string fullPath = buildBaseRunPath(cfg) + "\\" + cfg.srcSubkey;
    Timer timer;
    Stats stats;
    RegNode root;

    if (!exportTreeRec(HKEY_CURRENT_USER, fullPath, cfg.srcSubkey, 0, cfg.maxDepth, root, logger, stats)) {
        return 1;
    }

    std::ofstream ofs(cfg.filePath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        std::cerr << "[ERROR] Cannot open file for writing: " << cfg.filePath << "\n";
        logger.log("REG_EXPORT", "file=" + cfg.filePath, "FAIL");
        return 1;
    }
    writeNodeJson(root, ofs, 0);
    ofs << "\n";
    ofs.close();

    std::ifstream ifs(cfg.filePath, std::ios::binary | std::ios::ate);
    std::streamoff fileBytes = ifs.is_open() ? static_cast<std::streamoff>(ifs.tellg()) : std::streamoff(0);

    double ms = timer.elapsedMs();
    logger.log("REG_EXPORT", "file=" + cfg.filePath + " keys=" + std::to_string(stats.keys) +
               " values=" + std::to_string(stats.values) + " bytes=" + std::to_string(fileBytes), "OK");
    std::cout << std::fixed << std::setprecision(3)
              << "METRIC mode=export keys=" << stats.keys
              << " values=" << stats.values
              << " time_ms=" << ms
              << " file_bytes=" << fileBytes
              << " errors=" << stats.errors << "\n";
    return 0;
}

int runImport(const Config& cfg, Logger& logger) {
    std::ifstream ifs(cfg.filePath, std::ios::binary);
    if (!ifs.is_open()) {
        std::cerr << "[ERROR] Cannot open JSON file: " << cfg.filePath << "\n";
        logger.log("REG_IMPORT", "file=" + cfg.filePath, "FAIL");
        return 1;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string content = ss.str();

    RegNode root;
    JsonParser parser(content);
    if (!parser.parseNode(root)) {
        std::cerr << "[ERROR] Failed to parse JSON: " << cfg.filePath << "\n";
        logger.log("REG_IMPORT", "file=" + cfg.filePath + " reason=json_parse_error", "FAIL");
        return 1;
    }

    std::string fullPath = buildBaseRunPath(cfg) + "\\" + cfg.dstSubkey;
    if (!deleteSubkeyIfExists(fullPath, logger)) return 1;

    Timer timer;
    Stats stats;
    if (!importTreeRec(HKEY_CURRENT_USER, fullPath, root, logger, stats)) {
        return 1;
    }

    double ms = timer.elapsedMs();
    logger.log("REG_IMPORT", "path=" + fullPath + " keys=" + std::to_string(stats.keys) +
               " values=" + std::to_string(stats.values), "OK");
    std::cout << std::fixed << std::setprecision(3)
              << "METRIC mode=import keys=" << stats.keys
              << " values=" << stats.values
              << " time_ms=" << ms
              << " errors=" << stats.errors << "\n";
    return 0;
}

int runVerify(const Config& cfg, Logger& logger) {
    std::string srcPath = buildBaseRunPath(cfg) + "\\" + cfg.srcSubkey;
    std::string dstPath = buildBaseRunPath(cfg) + "\\" + cfg.dstSubkey;

    Timer timer;
    Stats srcStats, dstStats;
    RegNode srcTree, dstTree;

    if (!exportTreeRec(HKEY_CURRENT_USER, srcPath, cfg.srcSubkey, 0, cfg.maxDepth, srcTree, logger, srcStats)) {
        return 1;
    }
    if (!exportTreeRec(HKEY_CURRENT_USER, dstPath, cfg.dstSubkey, 0, cfg.maxDepth, dstTree, logger, dstStats)) {
        return 1;
    }

    sortTree(srcTree);
    sortTree(dstTree);

    int diffs = 0;
    compareNodes(srcTree, dstTree, "ROOT", diffs);
    double ms = timer.elapsedMs();

    logger.log("REG_VERIFY", "src=" + cfg.srcSubkey + " dst=" + cfg.dstSubkey +
               " diffs=" + std::to_string(diffs), diffs == 0 ? "OK" : "MISMATCH");
    std::cout << std::fixed << std::setprecision(3)
              << "METRIC mode=verify keys=" << srcStats.keys
              << " values=" << srcStats.values
              << " diffs=" << diffs
              << " time_ms=" << ms
              << " errors=" << (srcStats.errors + dstStats.errors) << "\n";
    return diffs == 0 ? 0 : 1;
}

int runClean(const Config& cfg, Logger& logger) {
    std::string basePath = buildBaseRunPath(cfg);
    Timer timer;
    if (!deleteSubkeyIfExists(basePath, logger)) return 1;
    double ms = timer.elapsedMs();
    logger.log("REG_CLEAN", "path=" + basePath, "OK");
    std::cout << std::fixed << std::setprecision(3)
              << "METRIC mode=clean time_ms=" << ms << " errors=0\n";
    return 0;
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
    try {
        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            auto needVal = [&](const std::string& name) -> std::string {
                if (i + 1 >= argc) {
                    throw std::invalid_argument("Missing value for " + name);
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
    } catch (const std::exception& e) {
        std::cerr << "[ERROR] Invalid arguments: " << e.what() << "\n";
        return false;
    }

    if (cfg.mode.empty()) {
        printUsage();
        return false;
    }
    if (cfg.count < 0 || cfg.maxDepth < 0) {
        std::cerr << "[ERROR] --count and --max-depth must be non-negative.\n";
        return false;
    }
    return true;
}

int main(int argc, char* argv[]) {
    Config cfg;
    if (!parseArgs(argc, argv, cfg)) return 1;
    if (!isSafeIdToken(cfg.studentId) || !isSafeIdToken(cfg.runId) ||
        !isSafeRelativeSubkey(cfg.srcSubkey) || !isSafeRelativeSubkey(cfg.dstSubkey)) {
        std::cerr << "[ERROR] Unsafe registry path. Operations are restricted to the study branch.\n";
        return 1;
    }

    Logger logger(cfg.logPath);
    std::string basePath = buildBaseRunPath(cfg);
    logger.log("APP_START", "mode=" + cfg.mode + " base=HKCU\\" + basePath, "OK");

    int rc = 1;
    if (cfg.mode == "generate") rc = runGenerate(cfg, logger);
    else if (cfg.mode == "export") rc = runExport(cfg, logger);
    else if (cfg.mode == "import") rc = runImport(cfg, logger);
    else if (cfg.mode == "verify") rc = runVerify(cfg, logger);
    else if (cfg.mode == "clean") rc = runClean(cfg, logger);
    else {
        std::cerr << "[ERROR] Unknown mode: " << cfg.mode << "\n";
        logger.log("APP_ERROR", "unknown_mode=" + cfg.mode, "FAIL");
    }

    logger.log("APP_EXIT", "mode=" + cfg.mode, rc == 0 ? "OK" : "FAIL");
    return rc;
}