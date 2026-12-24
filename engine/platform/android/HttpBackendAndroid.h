// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef HTTPBACKENDANDROID_H
#define HTTPBACKENDANDROID_H

#include <jni.h>
#include <string>

namespace jasperengine {

    // NativeEngine::setupJNI: finds com.jaspergameengine.jasperengine.JasperHttp through the
    // activity's class loader (FindClass on a native thread only sees the system classes),
    // keeps it as a global reference and registers its native callbacks. Until it ran, Http
    // requests fail with "unsupported".
    void httpAndroidSetup(JNIEnv* env, jobject activity);

    namespace sockets {
        void setupAndroidTls(JNIEnv* env, jobject loader, jmethodID loadClass);
        JNIEnv* androidEnv();
        jstring androidString(JNIEnv* env, const std::string& value);
    }

}

#endif // HTTPBACKENDANDROID_H
