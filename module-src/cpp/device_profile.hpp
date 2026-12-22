#pragma once

#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace wxpad {

// Coherent Samsung Galaxy Z Fold6 (China official SM-F9560) profile.
// Verified against WeChat 8.0.61 bytecode:
// - Triggers com.tencent.mm.ui.aj.Z() -> aj.Q() (isFoldableDevice = true)
// - Forces aj.B() / aj.A() (isTablet = false), keeping 100% phone UI & ChatFooter voice UI
// - Passes /cgi-bin/micromsg-bin/checkloginaspad with brand="samsung", model="SM-F9560<abi>"
// - Synchronizes normsg <k34> (fingerprint), <k37> (BRAND), <k38> (DEVICE),
//   <k40> (PRODUCT), and <k42> (ro.product.manufacturer) across Java & Native.
inline constexpr const char *kFakeManufacturer = "samsung";
inline constexpr const char *kFakeBrand        = "samsung";
inline constexpr const char *kFakeModel        = "SM-F9560";
inline constexpr const char *kFakeDevice       = "q6q";
inline constexpr const char *kFakeProduct      = "q6qzcx";
inline constexpr const char *kFallbackRelease  = "14";
inline constexpr const char *kFallbackBuildId  = "UP1A.231005.007";
inline constexpr const char *kFakeIncremental  = "F9560ZCU1AXFE";
inline constexpr const char *kDefaultFingerprint =
    "samsung/q6qzcx/q6q:14/UP1A.231005.007/F9560ZCU1AXFE:user/release-keys";

// WeChat .auth_cache UUIDv3 (MD5) directory names:
// UUID.nameUUIDFromBytes("MODEL".getBytes("UTF-8"))
inline constexpr const char *kAuthCacheModelUuid = "7a03bac2-692f-3d17-a2cd-a1b0721ffd0e";
// UUID.nameUUIDFromBytes("f".getBytes("UTF-8")) -> caches MANUFACTURER + MODEL + cpuinfo
inline constexpr const char *kAuthCacheHwUuid    = "8fa14cdd-754f-31cc-a554-c9e71929cce7";

inline constexpr const char *kWeChatPackage = "com.tencent.mm";

// Build a coherent fingerprint matching the host OS's real VERSION.RELEASE and BUILD.ID
// if it fits strictly under Bionic's inline PROP_VALUE_MAX (92 bytes); otherwise fall back
// to kDefaultFingerprint (69 bytes).
inline void build_coherent_fingerprint(const char *real_release,
                                       const char *real_build_id,
                                       char *out_buf,
                                       size_t out_size) {
    const char *rel = (real_release && real_release[0] != '\0') ? real_release : kFallbackRelease;
    const char *bid = (real_build_id && real_build_id[0] != '\0') ? real_build_id : kFallbackBuildId;

    int n = snprintf(out_buf, out_size, "%s/%s/%s:%s/%s/%s:user/release-keys",
                     kFakeBrand, kFakeProduct, kFakeDevice, rel, bid, kFakeIncremental);
    if (n <= 0 || static_cast<size_t>(n) >= 92 || static_cast<size_t>(n) >= out_size) {
        snprintf(out_buf, out_size, "%s", kDefaultFingerprint);
    }
}

struct PropOverrideSpec {
    const char *name;
    const char *value;
};

} // namespace wxpad
