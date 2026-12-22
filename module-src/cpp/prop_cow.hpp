#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include "device_profile.hpp"

namespace wxpad {

inline constexpr size_t kBionicPropValueMax = 92;
inline constexpr uint32_t kBionicPropLongFlag = (1u << 16);

struct BionicPropInfo {
    uint32_t serial;
    char value[kBionicPropValueMax];
};
static_assert(sizeof(BionicPropInfo) == 96, "Bionic prop_info header must be 96 bytes");

struct PropVmaEntry {
    uintptr_t start;
    uintptr_t end;
    uint64_t offset;
    bool is_shared;
    char path[256];
};

inline bool parse_hex_u64(const char *s, const char *end, uint64_t *out) {
    if (!s || s >= end || !out) return false;
    uint64_t val = 0;
    for (const char *p = s; p < end; ++p) {
        char c = *p;
        uint64_t digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<uint64_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<uint64_t>(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<uint64_t>(10 + (c - 'A'));
        } else {
            return false;
        }
        val = (val << 4) | digit;
    }
    *out = val;
    return true;
}

// Parse a single /proc/self/maps line for readable /dev/__properties__/* VMAs.
inline bool parse_prop_vma_line(const char *line, size_t len, PropVmaEntry *out) {
    if (!line || len == 0 || !out) return false;
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
        --len;
    }
    if (len == 0) return false;

    const char *end = line + len;
    const char *p = line;

    // 1. range: start-end
    const char *dash = static_cast<const char *>(memchr(p, '-', static_cast<size_t>(end - p)));
    if (!dash) return false;
    const char *sp1 = static_cast<const char *>(memchr(dash + 1, ' ', static_cast<size_t>(end - (dash + 1))));
    if (!sp1) return false;

    uint64_t start64 = 0, end64 = 0;
    if (!parse_hex_u64(p, dash, &start64) || !parse_hex_u64(dash + 1, sp1, &end64)) return false;
    if (start64 >= end64) return false;

    // 2. perms (4 chars: rwx[sp])
    p = sp1 + 1;
    if (end - p < 5 || p[4] != ' ') return false;
    if (p[0] != 'r') return false;
    bool is_shared = false;
    if (p[3] == 's') {
        is_shared = true;
    } else if (p[3] == 'p') {
        is_shared = false;
    } else {
        return false;
    }

    // 3. offset
    p += 5;
    const char *sp3 = static_cast<const char *>(memchr(p, ' ', static_cast<size_t>(end - p)));
    if (!sp3) return false;
    uint64_t offset = 0;
    if (!parse_hex_u64(p, sp3, &offset)) return false;

    // 4. dev
    p = sp3 + 1;
    const char *sp4 = static_cast<const char *>(memchr(p, ' ', static_cast<size_t>(end - p)));
    if (!sp4) return false;

    // 5. inode
    p = sp4 + 1;
    const char *sp5 = static_cast<const char *>(memchr(p, ' ', static_cast<size_t>(end - p)));
    if (!sp5) return false;

    // 6. pathname (skip spaces)
    p = sp5 + 1;
    while (p < end && *p == ' ') ++p;
    size_t path_len = static_cast<size_t>(end - p);
    const char *prefix = "/dev/__properties__/";
    const size_t prefix_len = strlen(prefix);
    if (path_len < prefix_len || path_len >= sizeof(out->path)) return false;
    if (strncmp(p, prefix, prefix_len) != 0) return false;

    // Ignore deleted mappings
    const char *deleted_suffix = " (deleted)";
    const size_t del_len = strlen(deleted_suffix);
    if (path_len >= del_len && strncmp(p + path_len - del_len, deleted_suffix, del_len) == 0) {
        return false;
    }

    out->start = static_cast<uintptr_t>(start64);
    out->end = static_cast<uintptr_t>(end64);
    out->offset = offset;
    out->is_shared = is_shared;
    memcpy(out->path, p, path_len);
    out->path[path_len] = '\0';
    return true;
}

inline bool find_prop_vma_in_maps(const char *maps_buf,
                                  size_t maps_len,
                                  uintptr_t target_addr,
                                  PropVmaEntry *out) {
    if (!maps_buf || maps_len == 0 || !out) return false;
    size_t pos = 0;
    while (pos < maps_len) {
        const char *nl = static_cast<const char *>(memchr(maps_buf + pos, '\n', maps_len - pos));
        size_t line_len = nl ? static_cast<size_t>((nl - (maps_buf + pos))) : (maps_len - pos);
        PropVmaEntry entry{};
        if (parse_prop_vma_line(maps_buf + pos, line_len, &entry)) {
            if (target_addr >= entry.start && target_addr + sizeof(BionicPropInfo) <= entry.end) {
                *out = entry;
                return true;
            }
        }
        pos += line_len + (nl ? 1 : 0);
    }
    return false;
}

// Compute next Bionic prop_info serial word for an inline (< 92 byte) property write.
// Clears kBionicPropLongFlag (bit 16) and dirty bit (bit 0), increments even counter.
inline bool compute_next_prop_serial(uint32_t old_serial, size_t new_len, uint32_t *out_serial) {
    if (!out_serial || new_len >= kBionicPropValueMax) return false;
    if ((old_serial & 1u) != 0) return false; // Concurrent write in progress
    uint32_t next_counter = (old_serial + 2u) & 0x0000FFFEu;
    *out_serial = (static_cast<uint32_t>(new_len) << 24) | next_counter;
    return true;
}

// Update a writable BionicPropInfo slot in-place.
// Returns: 1 = updated, 0 = already equal, -1 = invalid/dirty.
inline int update_prop_info_slot(BionicPropInfo *pi, const char *new_val) {
    if (!pi || !new_val) return -1;
    size_t new_len = strlen(new_val);
    if (new_len >= kBionicPropValueMax) return -1;

    uint32_t old_serial = __atomic_load_n(&pi->serial, __ATOMIC_ACQUIRE);
    if ((old_serial & 1u) != 0) return -1;

    if ((old_serial & kBionicPropLongFlag) == 0) {
        size_t old_len = static_cast<size_t>(old_serial >> 24);
        if (old_len == new_len && memcmp(pi->value, new_val, new_len) == 0 && pi->value[new_len] == '\0') {
            return 0;
        }
    }

    uint32_t next_serial = 0;
    if (!compute_next_prop_serial(old_serial, new_len, &next_serial)) return -1;

    memset(pi->value, 0, kBionicPropValueMax);
    memcpy(pi->value, new_val, new_len);
    __atomic_store_n(&pi->serial, next_serial, __ATOMIC_RELEASE);
    return 1;
}

inline char *read_proc_self_maps(size_t *out_len) {
    if (out_len) *out_len = 0;
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;

    size_t cap = 65536;
    size_t len = 0;
    char *buf = static_cast<char *>(malloc(cap));
    if (!buf) {
        close(fd);
        return nullptr;
    }

    for (;;) {
        if (len + 4096 >= cap) {
            size_t new_cap = cap * 2;
            char *nb = static_cast<char *>(realloc(buf, new_cap));
            if (!nb) {
                free(buf);
                close(fd);
                return nullptr;
            }
            buf = nb;
            cap = new_cap;
        }
        ssize_t n = read(fd, buf + len, cap - len - 1);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            free(buf);
            close(fd);
            return nullptr;
        }
        len += static_cast<size_t>(n);
    }
    close(fd);
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

inline bool make_vma_private_writable(const PropVmaEntry &vma) {
    const size_t len = static_cast<size_t>(vma.end - vma.start);
    void *base = reinterpret_cast<void *>(vma.start);

    if (!vma.is_shared) {
        return mprotect(base, len, PROT_READ | PROT_WRITE) == 0;
    }

    // Strategy 1: File-backed MAP_PRIVATE | MAP_FIXED remap (preserves /proc/self/maps path & inode).
    int fd = open(vma.path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        void *mapped = mmap(base, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED,
                            fd, static_cast<off_t>(vma.offset));
        close(fd);
        if (mapped != MAP_FAILED) {
            return true;
        }
    }

    // Strategy 2: Anonymous private remap fallback if SELinux restricted re-opening the prop file.
    void *snapshot = malloc(len);
    if (!snapshot) return false;
    memcpy(snapshot, base, len);
    void *mapped = mmap(base, len, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (mapped == MAP_FAILED) {
        free(snapshot);
        return false;
    }
    memcpy(base, snapshot, len);
    free(snapshot);
    return true;
}

// Apply a batch of Copy-On-Write property overrides inside the calling process only.
// Returns count of updated properties.
inline int apply_prop_cow_batch(const PropOverrideSpec *specs, size_t spec_count) {
    if (!specs || spec_count == 0) return 0;

    size_t maps_len = 0;
    char *maps_buf = read_proc_self_maps(&maps_len);
    if (!maps_buf) return 0;

    PropVmaEntry writable_vmas[32] = {};
    size_t writable_count = 0;
    int updated_count = 0;

    for (size_t i = 0; i < spec_count; ++i) {
        if (!specs[i].name || !specs[i].value) continue;
        const prop_info *raw_pi = __system_property_find(specs[i].name);
        if (!raw_pi) continue;

        uintptr_t pi_addr = reinterpret_cast<uintptr_t>(raw_pi);

        // Check if VMA is already writable in this batch
        bool vma_ready = false;
        for (size_t j = 0; j < writable_count; ++j) {
            if (pi_addr >= writable_vmas[j].start &&
                pi_addr + sizeof(BionicPropInfo) <= writable_vmas[j].end) {
                vma_ready = true;
                break;
            }
        }

        if (!vma_ready) {
            PropVmaEntry vma{};
            if (!find_prop_vma_in_maps(maps_buf, maps_len, pi_addr, &vma)) {
                continue;
            }
            if (writable_count >= 32) {
                continue;
            }
            if (!make_vma_private_writable(vma)) {
                continue;
            }
            vma.is_shared = false;
            writable_vmas[writable_count++] = vma;
        }

        auto *mutable_pi = reinterpret_cast<BionicPropInfo *>(pi_addr);
        if (update_prop_info_slot(mutable_pi, specs[i].value) == 1) {
            ++updated_count;
        }
    }

    // Restore strict read-only protection on all touched VMAs
    for (size_t j = 0; j < writable_count; ++j) {
        mprotect(reinterpret_cast<void *>(writable_vmas[j].start),
                 static_cast<size_t>(writable_vmas[j].end - writable_vmas[j].start),
                 PROT_READ);
    }

    free(maps_buf);
    return updated_count;
}

inline int apply_samsung_fold_prop_cow(const char *coherent_fingerprint) {
    const char *fp = (coherent_fingerprint && coherent_fingerprint[0] != '\0')
                         ? coherent_fingerprint
                         : kDefaultFingerprint;

    const PropOverrideSpec specs[] = {
        // Model
        {"ro.product.model", kFakeModel},
        {"ro.product.system.model", kFakeModel},
        {"ro.product.vendor.model", kFakeModel},
        {"ro.product.product.model", kFakeModel},
        {"ro.product.odm.model", kFakeModel},
        {"ro.product.system_ext.model", kFakeModel},
        // Manufacturer (normsg <k42> reads ro.product.manufacturer)
        {"ro.product.manufacturer", kFakeManufacturer},
        {"ro.product.system.manufacturer", kFakeManufacturer},
        {"ro.product.vendor.manufacturer", kFakeManufacturer},
        {"ro.product.product.manufacturer", kFakeManufacturer},
        {"ro.product.odm.manufacturer", kFakeManufacturer},
        {"ro.product.system_ext.manufacturer", kFakeManufacturer},
        // Brand
        {"ro.product.brand", kFakeBrand},
        {"ro.product.system.brand", kFakeBrand},
        {"ro.product.vendor.brand", kFakeBrand},
        {"ro.product.product.brand", kFakeBrand},
        {"ro.product.odm.brand", kFakeBrand},
        {"ro.product.system_ext.brand", kFakeBrand},
        // Device
        {"ro.product.device", kFakeDevice},
        {"ro.product.system.device", kFakeDevice},
        {"ro.product.vendor.device", kFakeDevice},
        {"ro.product.product.device", kFakeDevice},
        {"ro.product.odm.device", kFakeDevice},
        {"ro.product.system_ext.device", kFakeDevice},
        {"ro.build.product", kFakeDevice},
        // Product Name
        {"ro.product.name", kFakeProduct},
        {"ro.product.system.name", kFakeProduct},
        {"ro.product.vendor.name", kFakeProduct},
        {"ro.product.product.name", kFakeProduct},
        {"ro.product.odm.name", kFakeProduct},
        {"ro.product.system_ext.name", kFakeProduct},
        // Fingerprint (normsg <k34> reads ro.build.fingerprint)
        {"ro.build.fingerprint", fp},
        {"ro.system.build.fingerprint", fp},
        {"ro.vendor.build.fingerprint", fp},
        {"ro.product.build.fingerprint", fp},
        {"ro.odm.build.fingerprint", fp},
        {"ro.bootimage.build.fingerprint", fp},
    };

    return apply_prop_cow_batch(specs, sizeof(specs) / sizeof(specs[0]));
}

} // namespace wxpad
