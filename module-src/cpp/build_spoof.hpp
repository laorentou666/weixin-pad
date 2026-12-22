#pragma once

#include <jni.h>
#include <stddef.h>

#include "device_profile.hpp"

namespace wxpad {

inline bool set_static_string_field(JNIEnv *env,
                                    jclass cls,
                                    const char *field_name,
                                    const char *value) {
    if (!env || !cls || !field_name || !value) return false;
    jfieldID fid = env->GetStaticFieldID(cls, field_name, "Ljava/lang/String;");
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    if (!fid) return false;

    jstring jval = env->NewStringUTF(value);
    if (env->ExceptionCheck() || !jval) {
        env->ExceptionClear();
        return false;
    }

    env->SetStaticObjectField(cls, fid, jval);
    bool ok = !env->ExceptionCheck();
    if (!ok) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(jval);
    return ok;
}

inline int apply_android_build_spoof(JNIEnv *env, const char *coherent_fingerprint) {
    if (!env) return 0;
    jclass build_cls = env->FindClass("android/os/Build");
    if (env->ExceptionCheck() || !build_cls) {
        env->ExceptionClear();
        return 0;
    }

    const char *fp = (coherent_fingerprint && coherent_fingerprint[0] != '\0')
                         ? coherent_fingerprint
                         : kDefaultFingerprint;

    int count = 0;
    if (set_static_string_field(env, build_cls, "MANUFACTURER", kFakeManufacturer)) ++count;
    if (set_static_string_field(env, build_cls, "BRAND", kFakeBrand)) ++count;
    if (set_static_string_field(env, build_cls, "MODEL", kFakeModel)) ++count;
    if (set_static_string_field(env, build_cls, "DEVICE", kFakeDevice)) ++count;
    if (set_static_string_field(env, build_cls, "PRODUCT", kFakeProduct)) ++count;
    if (set_static_string_field(env, build_cls, "FINGERPRINT", fp)) ++count;

    env->DeleteLocalRef(build_cls);
    return count;
}

} // namespace wxpad
