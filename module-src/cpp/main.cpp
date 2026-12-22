#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include "auth_cache.hpp"
#include "build_spoof.hpp"
#include "device_profile.hpp"
#include "prop_cow.hpp"
#include "target_match.hpp"
#include "zygisk.hpp"

#define LOG_TAG "WxPadZygisk"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace wxpad {

namespace {

void copy_jstring_utf8(JNIEnv *env, jstring jstr, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!env || !jstr) return;
    const char *utf = env->GetStringUTFChars(jstr, nullptr);
    if (env->ExceptionCheck() || !utf) {
        env->ExceptionClear();
        return;
    }
    snprintf(out, out_size, "%s", utf);
    env->ReleaseStringUTFChars(jstr, utf);
}

void load_module_config(int module_dir_fd, ModuleConfig *cfg) {
    if (!cfg) return;
    *cfg = ModuleConfig{};
    if (module_dir_fd < 0) return;

    int fd = openat(module_dir_fd, "config.prop", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;

    char buf[1024];
    ssize_t n = 0;
    do {
        n = read(fd, buf, sizeof(buf) - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);

    if (n > 0) {
        buf[n] = '\0';
        parse_config_text(buf, static_cast<size_t>(n), cfg);
    }
}

class WxPadZygiskModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api *api, JNIEnv *env) override {
        api_ = api;
        env_ = env;
        is_target_ = false;
        prop_updated_ = 0;
        build_updated_ = 0;
        app_data_dir_[0] = '\0';
        coherent_fp_[0] = '\0';
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs *args) override {
        // Zero-Hook architecture: ALWAYS unload our .so from process memory after specialize!
        api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);

        if (!args || !env_) return;

        ModuleConfig cfg{};
        int dir_fd = api_->getModuleDir();
        if (dir_fd >= 0) {
            load_module_config(dir_fd, &cfg);
            close(dir_fd);
        }

        char nice_name[256] = {};
        copy_jstring_utf8(env_, args->nice_name, nice_name, sizeof(nice_name));
        copy_jstring_utf8(env_, args->app_data_dir, app_data_dir_, sizeof(app_data_dir_));

        if (!should_spoof_process(args->uid, nice_name, app_data_dir_, cfg)) {
            is_target_ = false;
            return;
        }

        is_target_ = true;

        // Read host OS's real Android release & build ID before COW so fingerprint stays coherent
        char real_release[PROP_VALUE_MAX] = {};
        char real_build_id[PROP_VALUE_MAX] = {};
        __system_property_get("ro.build.version.release", real_release);
        __system_property_get("ro.build.id", real_build_id);
        build_coherent_fingerprint(real_release, real_build_id,
                                   coherent_fp_, sizeof(coherent_fp_));

        // 1. Per-process Copy-On-Write override of /dev/__properties__
        prop_updated_ = apply_samsung_fold_prop_cow(coherent_fp_);

        // 2. Direct JNI field write on android.os.Build (0 hooks)
        build_updated_ = apply_android_build_spoof(env_, coherent_fp_);
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs *args) override {
        if (!is_target_) return;

        // Guard against Android 14+ mount_sysprop_overrides remounting /dev/__properties__
        // during SpecializeCommon: verify and re-apply COW if needed.
        char cur_model[PROP_VALUE_MAX] = {};
        __system_property_get("ro.product.model", cur_model);
        if (strcmp(cur_model, kFakeModel) != 0) {
            prop_updated_ += apply_samsung_fold_prop_cow(coherent_fp_);
            build_updated_ = apply_android_build_spoof(env_, coherent_fp_);
        }

        // Refresh app_data_dir if needed and run surgical .auth_cache model cleanup
        // with WeChat's own UID & SELinux domain before Application loads.
        if (app_data_dir_[0] == '\0' && args && env_) {
            copy_jstring_utf8(env_, args->app_data_dir, app_data_dir_, sizeof(app_data_dir_));
        }
        CacheCleanResult cache_res = clean_stale_wechat_model_cache(app_data_dir_);
        if (cache_res == CacheCleanResult::CleanedStale) {
            LOGI("Cleaned stale model cache in %s (props=%d, build=%d); unloading module.",
                 app_data_dir_, prop_updated_, build_updated_);
        }
        // Immediately after postAppSpecialize returns, Zygisk executes dlclose() on this .so.
    }

    void preServerSpecialize([[maybe_unused]] zygisk::ServerSpecializeArgs *args) override {
        api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
    }

private:
    zygisk::Api *api_ = nullptr;
    JNIEnv *env_ = nullptr;
    bool is_target_ = false;
    int prop_updated_ = 0;
    int build_updated_ = 0;
    char app_data_dir_[256] = {};
    char coherent_fp_[96] = {};
};

} // namespace
} // namespace wxpad

REGISTER_ZYGISK_MODULE(wxpad::WxPadZygiskModule)
