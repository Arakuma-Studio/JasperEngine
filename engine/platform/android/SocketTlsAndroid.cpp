// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#if defined(__ANDROID__)

#include "HttpBackendAndroid.h"
#include "net/SocketNative.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace jasperengine::sockets {

    // One application class loader per process, including activity recreation.
    static std::atomic<jclass> tlsClass{nullptr};

    void setupAndroidTls(JNIEnv* env, jobject loader, jmethodID loadClass){
        if (tlsClass.load()) return;
        auto name = env->NewStringUTF("com.jaspergameengine.jasperengine.JasperTls");
        auto found = (jclass)env->CallObjectMethod(loader, loadClass, name);
        env->DeleteLocalRef(name);
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (!found) return;
        tlsClass.store((jclass)env->NewGlobalRef(found));
        env->DeleteLocalRef(found);
    }

    class AndroidStream final : public TlsChannel {
        NativeStream* stream = nullptr;
        JNIEnv* env = nullptr;
        jobject engine = nullptr;
        jmethodID step = nullptr;
        jfieldID retained = nullptr, consumed = nullptr, produced = nullptr;
        // Direct buffers are private to the worker. They outlive the Java engine
        // and cover a full TLS record, including provider-specific overhead.
        std::array<char, 32768> input, output, plain;
        std::array<char, 16384> source;
        int offset = 0, available = 0;
        bool needInput = false;
        int buffered = 0;

        bool failed(){
            if (!env->ExceptionCheck()) return false;
            env->ExceptionClear();
            stream->detail = "Android TLS verification or record processing failed";
            return true;
        }

        // request = -1 handshake, 0 read, >0 offered plaintext. Consume handshake
        // traffic (including post-handshake tickets) before application bytes.
        int drive(int request){
            while (!stream->link.stopped){
                int received = 0;
                if (needInput && request <= 0){
                    const int room = (int)input.size() - buffered;
                    if (room <= 0) return ioError;
                    received = request < 0 ? stream->readHandshake(input.data() + buffered, room) :
                                             stream->readRaw(input.data() + buffered, room);
                    if (received <= 0) return received == wouldBlock ? wouldBlock : ioError;
                    needInput = false;
                }
                const int result = env->CallIntMethod(engine, step, received, request);
                if (failed()) return ioError;
                buffered = env->GetIntField(engine, retained);
                if (result == -2) return request == 0 ? 0 : ioError;
                if (result == -1){
                    needInput = true;
                    if (request > 0) return wouldBlock;
                    continue;
                }
                if (result > 0 && !stream->writeAll(output.data(), result)) return ioError;
                if (request > 0){
                    const int sent = env->GetIntField(engine, consumed);
                    if (sent) return sent;
                }
                const int count = env->GetIntField(engine, produced);
                if (count > 0){
                    offset = 0;
                    available = count;
                    if (request == 0) return count;
                    if (request > 0) return wouldBlock;
                }
                if (request < 0 && !result && !count) return 1;
            }
            return ioError;
        }

    public:
        ~AndroidStream() override{
            if (engine) env->DeleteLocalRef(engine);
        }

        bool handshake(NativeStream& connection) override{
            stream = &connection;
            env = androidEnv();
            const auto cls = tlsClass.load();
            if (!env || !cls || !stream->connectSocket()) return false;

            auto init = env->GetMethodID(cls, "<init>", "(Ljava/lang/String;ILjava/nio/ByteBuffer;Ljava/nio/ByteBuffer;"
                                                       "Ljava/nio/ByteBuffer;Ljava/nio/ByteBuffer;)V");
            if (failed() || !init) return false;
            step = env->GetMethodID(cls, "step", "(II)I");
            if (failed() || !step) return false;
            retained = env->GetFieldID(cls, "retained", "I");
            if (failed() || !retained) return false;
            consumed = env->GetFieldID(cls, "consumed", "I");
            if (failed() || !consumed) return false;
            produced = env->GetFieldID(cls, "produced", "I");
            if (failed() || !produced) return false;
            const auto& opt = stream->link.options;
            if (env->PushLocalFrame(8) != JNI_OK) return false;
            auto host = androidString(env, opt.host);
            auto netIn = env->NewDirectByteBuffer(input.data(), (jlong)input.size());
            auto netOut = env->NewDirectByteBuffer(output.data(), (jlong)output.size());
            auto appIn = env->NewDirectByteBuffer(source.data(), (jlong)source.size());
            auto appOut = env->NewDirectByteBuffer(plain.data(), (jlong)plain.size());
            if (!failed() && host && netIn && netOut && appIn && appOut)
                engine = env->NewObject(cls, init, host, opt.port, netIn, netOut, appIn, appOut);
            if (failed()) engine = nullptr;
            engine = env->PopLocalFrame(engine);
            return engine && drive(-1) > 0;
        }

        int read(char* data, int length) override{
            if (!available){
                const int result = drive(0);
                if (result <= 0) return result;
            }
            const int count = std::min(length, available);
            std::memcpy(data, plain.data() + offset, (size_t)count);
            offset += count;
            available -= count;
            return count;
        }

        int write(const char* data, int length) override{
            if (available) return wouldBlock;
            const int count = std::min(length, (int)source.size());
            std::memcpy(source.data(), data, (size_t)count);
            return drive(count);
        }
    };

    bool tlsAvailable(){ return tlsClass.load() != nullptr; }
    std::unique_ptr<TlsChannel> createTls(){ return std::make_unique<AndroidStream>(); }
}

#endif
