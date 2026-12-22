#pragma once

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "device_profile.hpp"

namespace wxpad {

enum class CacheCleanResult {
    NoCache = 0,
    AlreadyMatched = 1,
    CleanedStale = 2,
};

inline bool path_exists_dir(const char *dir_path) {
    struct stat st{};
    return dir_path && stat(dir_path, &st) == 0 && S_ISDIR(st.st_mode);
}

inline bool read_small_file_prefix(const char *path, char *buf, size_t buf_size, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!path || !buf || buf_size < 2) return false;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;

    ssize_t n = 0;
    do {
        n = read(fd, buf, buf_size - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    if (out_len) *out_len = static_cast<size_t>(n);
    return true;
}

// Check if all existing slot files ("0".."4") inside `uuid_dir` start with `expected_prefix`.
// Sets `*had_any_slot = true` if at least one slot file exists.
inline bool check_uuid_dir_slots_prefix(const char *uuid_dir,
                                        const char *expected_prefix,
                                        bool require_comma_crc,
                                        bool *had_any_slot) {
    if (had_any_slot) *had_any_slot = false;
    if (!path_exists_dir(uuid_dir)) return true;

    const size_t prefix_len = strlen(expected_prefix);
    bool any = false;

    for (int i = 0; i < 5; ++i) {
        char slot_path[512];
        int n = snprintf(slot_path, sizeof(slot_path), "%s/%d", uuid_dir, i);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(slot_path)) return false;

        struct stat st{};
        if (lstat(slot_path, &st) != 0) {
            continue;
        }
        if (!S_ISREG(st.st_mode)) {
            return false;
        }
        any = true;
        char buf[160];
        size_t read_len = 0;
        if (!read_small_file_prefix(slot_path, buf, sizeof(buf), &read_len)) {
            return false;
        }
        if (read_len < prefix_len || strncmp(buf, expected_prefix, prefix_len) != 0) {
            return false;
        }
        if (require_comma_crc) {
            if (buf[prefix_len] != ',' || !isdigit(static_cast<unsigned char>(buf[prefix_len + 1]))) {
                return false;
            }
        }
    }

    if (had_any_slot) *had_any_slot = any;
    return true;
}

// Remove all entries inside a single flat/nested UUID cache directory and rmdir it.
inline bool remove_dir_recursive_bounded(const char *dir_path, int depth = 0) {
    if (!dir_path || depth > 3) return false;
    DIR *dir = opendir(dir_path);
    if (!dir) {
        return errno == ENOENT;
    }

    bool ok = true;
    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char child[512];
        int n = snprintf(child, sizeof(child), "%s/%s", dir_path, ent->d_name);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(child)) {
            ok = false;
            continue;
        }
        struct stat st{};
        if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            if (!remove_dir_recursive_bounded(child, depth + 1)) ok = false;
        } else {
            if (unlink(child) != 0 && errno != ENOENT) ok = false;
        }
    }
    closedir(dir);
    if (rmdir(dir_path) != 0 && errno != ENOENT) {
        ok = false;
    }
    return ok;
}

// Surgically inspect and clean ONLY WeChat's cached MODEL (7a03bac2-...) and
// MANUFACTURER+MODEL hardware summary 'f' (8fa14cdd-...) inside `<app_data_dir>/.auth_cache`,
// preserving DEVICE_ID, mmguid ('h'), 'j', MicroMsg/autoauth.cfg, and all user databases.
inline CacheCleanResult clean_stale_wechat_model_cache(const char *app_data_dir) {
    if (!app_data_dir || app_data_dir[0] == '\0') {
        return CacheCleanResult::NoCache;
    }

    char auth_cache_dir[512];
    int n = snprintf(auth_cache_dir, sizeof(auth_cache_dir), "%s/.auth_cache", app_data_dir);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(auth_cache_dir)) {
        return CacheCleanResult::NoCache;
    }
    if (!path_exists_dir(auth_cache_dir)) {
        return CacheCleanResult::NoCache;
    }

    char model_dir[512];
    char hw_dir[512];
    snprintf(model_dir, sizeof(model_dir), "%s/%s", auth_cache_dir, kAuthCacheModelUuid);
    snprintf(hw_dir, sizeof(hw_dir), "%s/%s", auth_cache_dir, kAuthCacheHwUuid);

    const bool model_dir_exists = path_exists_dir(model_dir);
    const bool hw_dir_exists = path_exists_dir(hw_dir);
    if (!model_dir_exists && !hw_dir_exists) {
        return CacheCleanResult::NoCache;
    }

    bool had_model_slot = false;
    bool model_ok = !model_dir_exists ||
                    (check_uuid_dir_slots_prefix(model_dir, kFakeModel, true, &had_model_slot) &&
                     had_model_slot);

    char expected_hw_prefix[64];
    snprintf(expected_hw_prefix, sizeof(expected_hw_prefix), "%s%s", kFakeManufacturer, kFakeModel);
    bool had_hw_slot = false;
    bool hw_ok = !hw_dir_exists ||
                 (check_uuid_dir_slots_prefix(hw_dir, expected_hw_prefix, false, &had_hw_slot) &&
                  had_hw_slot);

    if (model_ok && hw_ok) {
        return CacheCleanResult::AlreadyMatched;
    }

    if (model_dir_exists) {
        remove_dir_recursive_bounded(model_dir);
    }
    if (hw_dir_exists) {
        remove_dir_recursive_bounded(hw_dir);
    }
    return CacheCleanResult::CleanedStale;
}

} // namespace wxpad
