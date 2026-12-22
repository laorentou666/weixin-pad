#pragma once

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "device_profile.hpp"

namespace wxpad {

struct ModuleConfig {
    bool enabled = true;
    bool all_users = true;
    int allowed_users[16] = {};
    size_t allowed_users_count = 0;
};

inline void parse_config_text(const char *text, size_t len, ModuleConfig *cfg) {
    if (!cfg) return;
    *cfg = ModuleConfig{};
    if (!text || len == 0) return;

    size_t pos = 0;
    while (pos < len) {
        size_t line_end = pos;
        while (line_end < len && text[line_end] != '\n' && text[line_end] != '\r') {
            ++line_end;
        }
        // Trim leading whitespace
        size_t s = pos;
        while (s < line_end && (text[s] == ' ' || text[s] == '\t')) ++s;
        if (s < line_end && text[s] != '#') {
            // Find '='
            size_t eq = s;
            while (eq < line_end && text[eq] != '=') ++eq;
            if (eq < line_end) {
                size_t k_end = eq;
                while (k_end > s && (text[k_end - 1] == ' ' || text[k_end - 1] == '\t')) --k_end;
                size_t v_start = eq + 1;
                while (v_start < line_end && (text[v_start] == ' ' || text[v_start] == '\t')) ++v_start;
                size_t v_end = line_end;
                while (v_end > v_start &&
                       (text[v_end - 1] == ' ' || text[v_end - 1] == '\t' || text[v_end - 1] == '#')) {
                    if (text[v_end - 1] == '#') {
                        // Do not strip '#' in middle; break out and scan forward for comment
                        break;
                    }
                    --v_end;
                }
                // Strip inline comment
                for (size_t c = v_start; c < v_end; ++c) {
                    if (text[c] == '#') {
                        v_end = c;
                        while (v_end > v_start && (text[v_end - 1] == ' ' || text[v_end - 1] == '\t')) {
                            --v_end;
                        }
                        break;
                    }
                }

                size_t k_len = k_end - s;
                size_t v_len = v_end - v_start;
                if (k_len == 7 && strncmp(text + s, "enabled", 7) == 0) {
                    if (v_len == 1 && text[v_start] == '0') {
                        cfg->enabled = false;
                    } else if (v_len == 5 && strncasecmp(text + v_start, "false", 5) == 0) {
                        cfg->enabled = false;
                    } else {
                        cfg->enabled = true;
                    }
                } else if (k_len == 5 && strncmp(text + s, "users", 5) == 0) {
                    if (v_len == 0 || (v_len == 3 && strncasecmp(text + v_start, "all", 3) == 0) ||
                        (v_len == 1 && text[v_start] == '*')) {
                        cfg->all_users = true;
                    } else {
                        cfg->all_users = false;
                        cfg->allowed_users_count = 0;
                        size_t cur = v_start;
                        while (cur < v_end && cfg->allowed_users_count < 16) {
                            while (cur < v_end && (text[cur] == ',' || text[cur] == ' ' || text[cur] == '\t')) {
                                ++cur;
                            }
                            if (cur >= v_end) break;
                            int val = 0;
                            bool has_digit = false;
                            while (cur < v_end && isdigit(static_cast<unsigned char>(text[cur]))) {
                                has_digit = true;
                                val = val * 10 + (text[cur] - '0');
                                ++cur;
                            }
                            if (has_digit) {
                                cfg->allowed_users[cfg->allowed_users_count++] = val;
                            } else {
                                while (cur < v_end && text[cur] != ',') ++cur;
                            }
                        }
                    }
                }
            }
        }
        pos = line_end + 1;
    }
}

inline bool is_user_allowed(int user_id, const ModuleConfig &cfg) {
    if (cfg.all_users) return true;
    for (size_t i = 0; i < cfg.allowed_users_count; ++i) {
        if (cfg.allowed_users[i] == user_id) return true;
    }
    return false;
}

inline bool is_wechat_process_name(const char *nice_name) {
    if (!nice_name) return false;
    const size_t pkg_len = strlen(kWeChatPackage);
    if (strncmp(nice_name, kWeChatPackage, pkg_len) != 0) return false;
    return nice_name[pkg_len] == '\0' || nice_name[pkg_len] == ':';
}

inline bool is_wechat_data_dir(const char *app_data_dir) {
    if (!app_data_dir) return false;
    const size_t dir_len = strlen(app_data_dir);
    const size_t pkg_len = strlen(kWeChatPackage);
    if (dir_len <= pkg_len) return false;
    if (strcmp(app_data_dir + dir_len - pkg_len, kWeChatPackage) != 0) return false;
    return app_data_dir[dir_len - pkg_len - 1] == '/';
}

inline bool should_spoof_process(int uid,
                                 const char *nice_name,
                                 const char *app_data_dir,
                                 const ModuleConfig &cfg) {
    if (!cfg.enabled) return false;
    if (uid < 10000) return false;
    const int app_id = uid % 100000;
    // Exclude regular app range overflow / isolated sandbox processes (AID_ISOLATED_START = 90000/99000)
    if (app_id < 10000 || app_id >= 90000) return false;

    const int user_id = uid / 100000;
    if (!is_user_allowed(user_id, cfg)) return false;

    return is_wechat_process_name(nice_name) || is_wechat_data_dir(app_data_dir);
}

} // namespace wxpad
