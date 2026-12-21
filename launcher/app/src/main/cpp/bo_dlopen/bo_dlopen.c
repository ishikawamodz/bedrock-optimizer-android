/*
 * Copyright 2026 ishikawamodz
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#define _POSIX_C_SOURCE 200809L

#include <dlfcn.h>
#include <jni.h>
#include <stddef.h>

JNIEXPORT jstring JNICALL
Java_org_levimc_launcher_util_NativeBridgeHelper_nativeDlopenGlobal(
    JNIEnv* env,
    jclass clazz,
    jstring jpath) {
    (void)clazz;
    if (jpath == NULL) {
        return (*env)->NewStringUTF(env, "null path");
    }

    const char* path = (*env)->GetStringUTFChars(env, jpath, NULL);
    if (path == NULL) {
        return (*env)->NewStringUTF(env, "GetStringUTFChars failed");
    }

    dlerror();
    void* handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);

    jstring result = NULL;
    if (!handle) {
        const char* err = dlerror();
        result = (*env)->NewStringUTF(env, err ? err : "dlopen failed (unknown error)");
    }

    (*env)->ReleaseStringUTFChars(env, jpath, path);
    return result;
}
