#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include "../cpp/auth_cache.hpp"
#include "../cpp/device_profile.hpp"
#include "../cpp/prop_cow.hpp"
#include "../cpp/target_match.hpp"

using namespace wxpad;

static void write_text_file(const char *path, const char *content) {
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    assert(fd >= 0);
    size_t len = strlen(content);
    ssize_t n = write(fd, content, len);
    assert(n == static_cast<ssize_t>(len));
    close(fd);
}

static bool file_exists(const char *path) {
    struct stat st{};
    return stat(path, &st) == 0;
}

static void test_fingerprint_builder() {
    char fp[96] = {};
    build_coherent_fingerprint("15", "AP3A.240905.015.A2", fp, sizeof(fp));
    assert(strcmp(fp, "samsung/q6qzcx/q6q:15/AP3A.240905.015.A2/F9560ZCU1AXFE:user/release-keys") == 0);
    assert(strlen(fp) < 92);

    // Empty fallback
    build_coherent_fingerprint("", nullptr, fp, sizeof(fp));
    assert(strcmp(fp, kDefaultFingerprint) == 0);
    assert(strlen(fp) < 92);

    // Overly long build_id fallback (must never >= 92 bytes)
    build_coherent_fingerprint(
        "16",
        "VERY_LONG_CUSTOM_ROM_BUILD_IDENTIFIER_STRING_EXCEEDING_NINETY_TWO_BYTES_LIMIT_1234567890",
        fp, sizeof(fp));
    assert(strcmp(fp, kDefaultFingerprint) == 0);
    assert(strlen(fp) < 92);
    printf("[PASS] test_fingerprint_builder\n");
}

static void test_config_and_target_matching() {
    ModuleConfig cfg{};
    // Default config
    assert(cfg.enabled);
    assert(cfg.all_users);
    assert(should_spoof_process(10236, "com.tencent.mm", "/data/user/0/com.tencent.mm", cfg));
    assert(should_spoof_process(10236, "com.tencent.mm:push", "/data/user/0/com.tencent.mm", cfg));
    assert(should_spoof_process(10236, "com.tencent.mm:tools", "/data/user/0/com.tencent.mm", cfg));
    // Dual-app User 999
    assert(should_spoof_process(99910236, "com.tencent.mm", "/data/user/999/com.tencent.mm", cfg));
    // Non-WeChat app rejected
    assert(!should_spoof_process(10237, "com.tencent.mobileqq", "/data/user/0/com.tencent.mobileqq", cfg));
    // Isolated sandbox process rejected
    assert(!should_spoof_process(99005, "com.tencent.mm:sandboxed_process0", "/data/user/0/com.tencent.mm", cfg));
    assert(!should_spoof_process(99999005, "com.tencent.mm:sandboxed_process0", "/data/user/999/com.tencent.mm", cfg));
    // System UID rejected
    assert(!should_spoof_process(1000, "system", "/data/system", cfg));

    // User-scoped config (only User 999 dual-app clone)
    const char *cfg_u999 = "# comment\nenabled = 1\nusers = 999, 10 # inline comment\n";
    parse_config_text(cfg_u999, strlen(cfg_u999), &cfg);
    assert(cfg.enabled);
    assert(!cfg.all_users);
    assert(!should_spoof_process(10236, "com.tencent.mm", "/data/user/0/com.tencent.mm", cfg));
    assert(should_spoof_process(99910236, "com.tencent.mm", "/data/user/999/com.tencent.mm", cfg));
    assert(should_spoof_process(1010236, "com.tencent.mm:push", "/data/user/10/com.tencent.mm", cfg));

    // Disabled config
    const char *cfg_off = "enabled=0\nusers=all\n";
    parse_config_text(cfg_off, strlen(cfg_off), &cfg);
    assert(!cfg.enabled);
    assert(!should_spoof_process(10236, "com.tencent.mm", "/data/user/0/com.tencent.mm", cfg));
    printf("[PASS] test_config_and_target_matching\n");
}

static void test_maps_parser_and_bionic_cow(const char *tmp_dir) {
    const char *fake_maps =
        "7f8a100000-7f8a120000 r--s 00000000 00:13 1042 /dev/__properties__/u:object_r:build_prop:s0\n"
        "7f8a120000-7f8a140000 r--s 00000000 00:13 1043 /dev/__properties__/u:object_r:old_prop:s0 (deleted)\n"
        "7f8a140000-7f8a160000 r-xp 00000000 fd:00 2048 /system/lib64/libc.so\n";

    PropVmaEntry vma{};
    assert(find_prop_vma_in_maps(fake_maps, strlen(fake_maps), 0x7f8a100100ULL, &vma));
    assert(vma.start == 0x7f8a100000ULL);
    assert(vma.end == 0x7f8a120000ULL);
    assert(vma.is_shared);
    assert(strcmp(vma.path, "/dev/__properties__/u:object_r:build_prop:s0") == 0);
    // Deleted VMA must be rejected
    assert(!find_prop_vma_in_maps(fake_maps, strlen(fake_maps), 0x7f8a120100ULL, &vma));

    // Real Bionic prop_info + Linux kernel MAP_SHARED -> MAP_PRIVATE Copy-On-Write verification!
    char prop_file[512];
    snprintf(prop_file, sizeof(prop_file), "%s/mock_bionic_prop_area", tmp_dir);
    int fd = open(prop_file, O_CREAT | O_TRUNC | O_RDWR, 0600);
    assert(fd >= 0);

    const size_t area_size = 16384;
    assert(ftruncate(fd, static_cast<off_t>(area_size)) == 0);

    // Populate initial shared area with:
    // Slot 1 (offset 128): short property ro.product.model = "23127PN0CC"
    // Slot 2 (offset 512): LONG property (kBionicPropLongFlag set!) ro.build.fingerprint (> 92 bytes)
    auto *init_map = static_cast<uint8_t *>(
        mmap(nullptr, area_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    assert(init_map != MAP_FAILED);
    memset(init_map, 0, area_size);

    auto *slot1 = reinterpret_cast<BionicPropInfo *>(init_map + 128);
    const char *orig_model = "23127PN0CC";
    slot1->serial = (static_cast<uint32_t>(strlen(orig_model)) << 24) | 2u;
    strcpy(slot1->value, orig_model);
    strcpy(reinterpret_cast<char *>(init_map + 128 + sizeof(BionicPropInfo)), "ro.product.model");

    auto *slot2 = reinterpret_cast<BionicPropInfo *>(init_map + 512);
    const char *long_fp =
        "Xiaomi/shennong/shennong:15/AP3A.240905.015.A2/OS2.0.102.0.VNBCNXM:user/release-keys-extra-long-tail";
    assert(strlen(long_fp) >= 92);
    slot2->serial = kBionicPropLongFlag | 4u;
    strcpy(slot2->value, "Must use __system_property_read_callback() to read");
    // Place long string at slot2 + 256
    *reinterpret_cast<uint32_t *>(slot2->value + 56) = 256u;
    strcpy(reinterpret_cast<char *>(init_map + 512 + sizeof(BionicPropInfo)), "ro.build.fingerprint");
    strcpy(reinterpret_cast<char *>(init_map + 512 + 256), long_fp);

    munmap(init_map, area_size);
    close(fd);

    // Map View A ("Other App / System" - MAP_SHARED, PROT_READ)
    int fd_ro = open(prop_file, O_RDONLY);
    assert(fd_ro >= 0);
    auto *system_view = static_cast<uint8_t *>(
        mmap(nullptr, area_size, PROT_READ, MAP_SHARED, fd_ro, 0));
    assert(system_view != MAP_FAILED);

    // Map View B ("WeChat child process" - starts as MAP_SHARED, PROT_READ, just like Zygote fork!)
    auto *wechat_view = static_cast<uint8_t *>(
        mmap(nullptr, area_size, PROT_READ, MAP_SHARED, fd_ro, 0));
    assert(wechat_view != MAP_FAILED);
    close(fd_ro);

    // Verify Bionic reads original long fingerprint via __system_property_read_callback before COW
    auto read_via_bionic = [](const void *pi_ptr, char *out_val) {
        out_val[0] = '\0';
        __system_property_read_callback(
            reinterpret_cast<const prop_info *>(pi_ptr),
            [](void *cookie, const char *, const char *value, uint32_t) {
                strcpy(static_cast<char *>(cookie), value);
            },
            out_val);
    };

    char val_buf[256] = {};
    read_via_bionic(wechat_view + 128, val_buf);
    assert(strcmp(val_buf, orig_model) == 0);
    read_via_bionic(wechat_view + 512, val_buf);
    assert(strcmp(val_buf, long_fp) == 0);

    // Now perform our exact PropVmaEntry COW remap on wechat_view!
    PropVmaEntry live_vma{};
    live_vma.start = reinterpret_cast<uintptr_t>(wechat_view);
    live_vma.end = live_vma.start + area_size;
    live_vma.offset = 0;
    live_vma.is_shared = true;
    snprintf(live_vma.path, sizeof(live_vma.path), "%s", prop_file);

    assert(make_vma_private_writable(live_vma));
    assert(update_prop_info_slot(reinterpret_cast<BionicPropInfo *>(wechat_view + 128), kFakeModel) == 1);
    assert(update_prop_info_slot(reinterpret_cast<BionicPropInfo *>(wechat_view + 512), kDefaultFingerprint) == 1);
    // Idempotent second call returns 0 (already equal)
    assert(update_prop_info_slot(reinterpret_cast<BionicPropInfo *>(wechat_view + 128), kFakeModel) == 0);
    assert(mprotect(wechat_view, area_size, PROT_READ) == 0);

    // 1. WeChat view MUST return SM-F9560 and Samsung fingerprint via REAL Bionic APIs
    // (both modern __system_property_read_callback and legacy __system_property_read)!
    read_via_bionic(wechat_view + 128, val_buf);
    assert(strcmp(val_buf, kFakeModel) == 0);
    read_via_bionic(wechat_view + 512, val_buf);
    assert(strcmp(val_buf, kDefaultFingerprint) == 0);

    char legacy_name[128] = {}, legacy_val[PROP_VALUE_MAX] = {};
    __system_property_read(reinterpret_cast<const prop_info *>(wechat_view + 128), legacy_name, legacy_val);
    assert(strcmp(legacy_name, "ro.product.model") == 0);
    assert(strcmp(legacy_val, kFakeModel) == 0);
    __system_property_read(reinterpret_cast<const prop_info *>(wechat_view + 512), legacy_name, legacy_val);
    assert(strcmp(legacy_name, "ro.build.fingerprint") == 0);
    assert(strcmp(legacy_val, kDefaultFingerprint) == 0);

    // 2. System / Other Apps view MUST still see original Xiaomi values (0 global side effects)!
    read_via_bionic(system_view + 128, val_buf);
    assert(strcmp(val_buf, orig_model) == 0);
    read_via_bionic(system_view + 512, val_buf);
    assert(strcmp(val_buf, long_fp) == 0);

    munmap(wechat_view, area_size);
    munmap(system_view, area_size);
    unlink(prop_file);
    printf("[PASS] test_maps_parser_and_bionic_cow\n");
}

static void test_surgical_auth_cache_cleaner(const char *tmp_dir) {
    char app_dir[512];
    snprintf(app_dir, sizeof(app_dir), "%s/com.tencent.mm", tmp_dir);

    char auth_cache[512], model_dir[512], hw_dir[512], devid_dir[512], mmguid_dir[512], micromsg_dir[512];
    snprintf(auth_cache, sizeof(auth_cache), "%s/.auth_cache", app_dir);
    snprintf(model_dir, sizeof(model_dir), "%s/%s", auth_cache, kAuthCacheModelUuid);
    snprintf(hw_dir, sizeof(hw_dir), "%s/%s", auth_cache, kAuthCacheHwUuid);
    snprintf(devid_dir, sizeof(devid_dir), "%s/42549c8d-36c2-3294-83ed-0097d2629dcd", auth_cache);
    snprintf(mmguid_dir, sizeof(mmguid_dir), "%s/2510c390-11c5-3e70-8182-423e3a695e91", auth_cache);
    snprintf(micromsg_dir, sizeof(micromsg_dir), "%s/MicroMsg", app_dir);

    mkdir(app_dir, 0700);
    mkdir(auth_cache, 0700);
    mkdir(model_dir, 0700);
    mkdir(hw_dir, 0700);
    mkdir(devid_dir, 0700);
    mkdir(mmguid_dir, 0700);
    mkdir(micromsg_dir, 0700);

    char path_buf[600];
    // Write stale phone model cache ("23127PN0CC,99887766")
    for (int i = 0; i < 5; ++i) {
        snprintf(path_buf, sizeof(path_buf), "%s/%d", model_dir, i);
        write_text_file(path_buf, "23127PN0CC,99887766");
        snprintf(path_buf, sizeof(path_buf), "%s/%d", hw_dir, i);
        write_text_file(path_buf, "Xiaomi23127PN0CC: fp asimd: Qualcomm,11223344");
    }

    // Write critical login identity files that MUST NOT be deleted during keep-data downgrade!
    char devid_file[600], mmguid_file[600], autoauth_file[600];
    snprintf(devid_file, sizeof(devid_file), "%s/0", devid_dir);
    snprintf(mmguid_file, sizeof(mmguid_file), "%s/0", mmguid_dir);
    snprintf(autoauth_file, sizeof(autoauth_file), "%s/autoauth.cfg", micromsg_dir);
    write_text_file(devid_file, "A1234567890abcde,556677");
    write_text_file(mmguid_file, "A9876543210fedcb,889900");
    write_text_file(autoauth_file, "ACTIVE_PAD_SESSION_TOKEN_PAYLOAD");

    // 1. First run: must surgically clean ONLY model_dir and hw_dir!
    CacheCleanResult r1 = clean_stale_wechat_model_cache(app_dir);
    assert(r1 == CacheCleanResult::CleanedStale);
    assert(!file_exists(model_dir));
    assert(!file_exists(hw_dir));
    assert(file_exists(devid_file));
    assert(file_exists(mmguid_file));
    assert(file_exists(autoauth_file));

    // 2. Second run when model_dir & hw_dir are absent: NoCache
    CacheCleanResult r2 = clean_stale_wechat_model_cache(app_dir);
    assert(r2 == CacheCleanResult::NoCache);

    // 3. Populate valid SM-F9560 cache: must return AlreadyMatched and NOT delete them!
    mkdir(model_dir, 0700);
    mkdir(hw_dir, 0700);
    for (int i = 0; i < 5; ++i) {
        snprintf(path_buf, sizeof(path_buf), "%s/%d", model_dir, i);
        write_text_file(path_buf, "SM-F9560,2638690449");
        snprintf(path_buf, sizeof(path_buf), "%s/%d", hw_dir, i);
        write_text_file(path_buf, "samsungSM-F9560: fp asimd: Qualcomm,33445566");
    }
    CacheCleanResult r3 = clean_stale_wechat_model_cache(app_dir);
    assert(r3 == CacheCleanResult::AlreadyMatched);
    snprintf(path_buf, sizeof(path_buf), "%s/0", model_dir);
    assert(file_exists(path_buf));
    assert(file_exists(autoauth_file));

    // Cleanup test fixtures
    remove_dir_recursive_bounded(app_dir);
    printf("[PASS] test_surgical_auth_cache_cleaner\n");
}

int main(int argc, char **argv) {
    const char *tmp_dir = (argc > 1) ? argv[1] : "/config/workspace/wechat/work/tmp";
    test_fingerprint_builder();
    test_config_and_target_matching();
    test_maps_parser_and_bionic_cow(tmp_dir);
    test_surgical_auth_cache_cleaner(tmp_dir);
    printf("ALL UNIT & INTEGRATION TESTS PASSED!\n");
    return 0;
}
