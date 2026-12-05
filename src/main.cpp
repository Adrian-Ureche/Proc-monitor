#include "httplib.h"
#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

struct ProcessInfo {
    int pid = 0;
    int ppid = 0;
    std::string name;
    std::string state_code;
    std::string state_label;
    std::string cmdline;
    long long start_time_sec = 0;
    long long rss_kb = 0;
    int threads = 1;
};

// Return true when a /proc entry name is strictly digits (a PID folder).
bool is_pid_dir(const std::string& name) {
    if (name.empty()) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](unsigned char ch) {
        return std::isdigit(ch) != 0;
    });
}

// Read a pseudo-file from /proc into a string.
std::optional<std::string> read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::in | std::ios::binary);
    if (!in.is_open()) {
        return std::nullopt;
    }
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

// Map single-character /proc/[pid]/stat state codes to normalized names.
std::string state_to_label(char code) {
    switch (code) {
        case 'R': return "running";
        case 'S': return "sleeping";
        case 'D': return "disk-sleep";
        case 'T': return "stopped";
        case 't': return "tracing-stop";
        case 'Z': return "zombie";
        case 'X': return "dead";
        case 'I': return "idle";
        default:  return "unknown";
    }
}

// Convert kernel starttime ticks (since boot) into Unix epoch seconds.
long long estimate_start_unix_sec(long long starttime_ticks) {
    const long ticks_per_sec = sysconf(_SC_CLK_TCK);
    if (ticks_per_sec <= 0 || starttime_ticks < 0) {
        return 0;
    }

    auto uptime_opt = read_file("/proc/uptime");
    if (!uptime_opt) {
        return 0;
    }

    double system_uptime_sec = 0.0;
    std::istringstream iss(*uptime_opt);
    if (!(iss >> system_uptime_sec)) {
        return 0;
    }

    const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();

    const long long boot_time_sec = now_sec - static_cast<long long>(system_uptime_sec);
    return boot_time_sec + (starttime_ticks / ticks_per_sec);
}

// Read Resident Set Size (VmRSS) in KiB from /proc/[pid]/status.
// Zombies and kernel threads often do not have VmRSS, so default to 0.
long long read_rss_kb(int pid) {
    auto status_opt = read_file(fs::path("/proc") / std::to_string(pid) / "status");
    if (!status_opt) {
        return 0;
    }

    std::istringstream iss(*status_opt);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.rfind("VmRSS:", 0) == 0) {
            std::istringstream line_stream(line.substr(6));
            long long kb = 0;
            if (line_stream >> kb && kb >= 0) {
                return kb;
            }
            break;
        }
    }
    return 0;
}

// Replace null separators in /proc/[pid]/cmdline with spaces.
std::string read_cmdline(int pid) {
    auto raw = read_file(fs::path("/proc") / std::to_string(pid) / "cmdline");
    if (!raw || raw->empty()) {
        return "";
    }

    std::string formatted;
    formatted.reserve(raw->size());
    for (char ch : *raw) {
        formatted.push_back(ch == '\0' ? ' ' : ch);
    }

    while (!formatted.empty() && formatted.back() == ' ') {
        formatted.pop_back();
    }
    return formatted;
}

std::optional<ProcessInfo> read_process(int pid) {
    const fs::path proc_dir = fs::path("/proc") / std::to_string(pid);
    auto stat_content = read_file(proc_dir / "stat");
    if (!stat_content) {
        // Process may have exited right before we opened /proc/<pid>/stat.
        return std::nullopt;
    }

    // Comm is enclosed in parentheses and can contain spaces or ')'.
    const auto open_paren = stat_content->find('(');
    const auto close_paren = stat_content->rfind(')');
    if (open_paren == std::string::npos || close_paren == std::string::npos || close_paren <= open_paren) {
        return std::nullopt;
    }

    ProcessInfo info;
    info.pid = pid;
    info.name = stat_content->substr(open_paren + 1, close_paren - open_paren - 1);

    // Fields after ") " start at index 3 in proc(5):
    // 3: state, 4: ppid, 20: num_threads, 22: starttime.
    const std::string after_comm = stat_content->substr(close_paren + 1);
    std::istringstream fields(after_comm);

    std::string state_str;
    long long starttime_ticks = 0;
    long long num_threads = 1;
    std::string token;
    int field_index = 2;

    while (fields >> token) {
        ++field_index;
        if (field_index == 3) {
            state_str = token;
        } else if (field_index == 4) {
            info.ppid = std::atoi(token.c_str());
        } else if (field_index == 20) {
            num_threads = std::atoll(token.c_str());
        } else if (field_index == 22) {
            starttime_ticks = std::atoll(token.c_str());
            break;
        }
    }

    if (state_str.empty()) {
        return std::nullopt;
    }

    info.state_code = state_str.substr(0, 1);
    info.state_label = state_to_label(info.state_code[0]);
    info.threads = static_cast<int>(std::max<long long>(1, num_threads));
    info.start_time_sec = estimate_start_unix_sec(starttime_ticks);
    info.rss_kb = read_rss_kb(pid);
    info.cmdline = read_cmdline(pid);
    if (info.cmdline.empty()) {
        // Kernel threads usually leave cmdline empty, so show [name].
        info.cmdline = "[" + info.name + "]";
    }

    return info;
}

json to_summary_json(const ProcessInfo& p) {
    return {
        {"pid", p.pid},
        {"ppid", p.ppid},
        {"name", p.name},
        {"state", p.state_label},
        {"state_code", p.state_code},
        {"start_time", p.start_time_sec},
        {"rss_kb", p.rss_kb}
    };
}

json to_detail_json(const ProcessInfo& p) {
    json detail = to_summary_json(p);
    detail["threads"] = p.threads;
    detail["cmdline"] = p.cmdline;
    return detail;
}

std::optional<long long> parse_int64(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
    errno = 0;
    char* end = nullptr;
    const long long val = std::strtoll(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str() || *end != '\0') {
        return std::nullopt;
    }
    return val;
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return s;
}

bool matches_state_filter(const ProcessInfo& proc, const std::string& raw_filter) {
    if (raw_filter.empty()) {
        return true;
    }
    // Names are case-insensitive. Letter codes are too, except T vs t (distinct states).
    if (to_lower(proc.state_label) == to_lower(raw_filter)) {
        return true;
    }
    if (raw_filter.size() != 1 || proc.state_code.empty()) {
        return false;
    }
    const unsigned char filter_code = static_cast<unsigned char>(raw_filter[0]);
    const unsigned char proc_code = static_cast<unsigned char>(proc.state_code[0]);
    if (filter_code == 'T' || filter_code == 't' || proc_code == 'T' || proc_code == 't') {
        return proc_code == filter_code;
    }
    return std::tolower(proc_code) == std::tolower(filter_code);
}

void send_json_error(httplib::Response& res, int status, const std::string& message) {
    res.status = status;
    res.set_content(json{{"error", message}}.dump(2), "application/json");
}

int main() {
    httplib::Server server;

    server.Get("/v1/processes", [](const httplib::Request& req, httplib::Response& res) {
        const std::string state_filter = req.has_param("state") ? req.get_param_value("state") : "";

        std::optional<long long> started_after;
        if (req.has_param("started_after")) {
            auto parsed = parse_int64(req.get_param_value("started_after"));
            if (!parsed) {
                send_json_error(res, 400, "invalid started_after timestamp");
                return;
            }
            started_after = *parsed;
        }

        std::optional<long long> started_before;
        if (req.has_param("started_before")) {
            auto parsed = parse_int64(req.get_param_value("started_before"));
            if (!parsed) {
                send_json_error(res, 400, "invalid started_before timestamp");
                return;
            }
            started_before = *parsed;
        }

        json processes = json::array();
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator("/proc", ec)) {
            if (ec || !entry.is_directory(ec)) {
                continue;
            }
            const std::string dir_name = entry.path().filename().string();
            if (!is_pid_dir(dir_name)) {
                continue;
            }

            const int pid = std::atoi(dir_name.c_str());
            auto proc = read_process(pid);
            if (!proc) {
                continue;
            }

            if (!matches_state_filter(*proc, state_filter)) {
                continue;
            }
            if (started_after.has_value() && proc->start_time_sec < *started_after) {
                continue;
            }
            if (started_before.has_value() && proc->start_time_sec > *started_before) {
                continue;
            }

            processes.push_back(to_summary_json(*proc));
        }

        json payload = {
            {"count", processes.size()},
            {"processes", processes}
        };
        res.set_content(payload.dump(2), "application/json");
    });

    server.Get(R"(/v1/processes/([^/]+))", [](const httplib::Request& req, httplib::Response& res) {
        const std::string raw_pid = req.matches[1].str();
        auto parsed_pid = parse_int64(raw_pid);
        if (!parsed_pid || *parsed_pid < 1 || *parsed_pid > INT32_MAX) {
            send_json_error(res, 400, "invalid pid");  // OpenAPI: int32, minimum 1
            return;
        }

        const int pid = static_cast<int>(*parsed_pid);
        auto proc = read_process(pid);
        if (!proc) {
            send_json_error(res, 404, "process not found");
            return;
        }

        res.set_content(to_detail_json(*proc).dump(2), "application/json");
    });

    // Bind all interfaces; clients typically use http://localhost:8080.
    const std::string host = "0.0.0.0";
    const int port = 8080;
    std::cout << "Starting proc-monitor on http://" << host << ":" << port << std::endl;
    server.listen(host, port);
    return 0;
}