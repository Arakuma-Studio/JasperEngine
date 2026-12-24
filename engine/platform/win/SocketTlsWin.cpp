// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Schannel over the same nonblocking Winsock connection as plain TCP. Automatic
// validation uses the system trust store and the original server name.
#if defined(_WIN32)

#ifndef SECURITY_WIN32
    #define SECURITY_WIN32
#endif
#ifndef NOMINMAX
    #define NOMINMAX
#endif
#include <windows.h>
#include <security.h>
#include <schannel.h>
#include <wincrypt.h>

#include "net/SocketNative.h"
#include "util/StringUtils.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace jasperengine::sockets {

    class SchannelStream final : public TlsChannel {
        NativeStream* stream = nullptr;
        CredHandle credentials{};
        CtxtHandle context{};
        bool haveCredentials = false, haveContext = false;
        SecPkgContext_StreamSizes sizes{};
        std::wstring name;
        std::vector<char> wire, encoded;
        std::string plaintext;
        bool eof = false;

        bool acquire(){
            const DWORD flags = SCH_CRED_AUTO_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
            TimeStamp expiry;
            auto obtain = [&](void* params) {
                return AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W), SECPKG_CRED_OUTBOUND,
                                                 nullptr, params, nullptr, nullptr, &credentials, &expiry) == SEC_E_OK;
            };
#if defined(SCH_CREDENTIALS_VERSION) && defined(SCH_CRED_MAX_SUPPORTED_PARAMETERS)
            SCH_CREDENTIALS modern{};
            modern.dwVersion = SCH_CREDENTIALS_VERSION;
            modern.dwFlags = flags;
            if (obtain(&modern)) return true;
#endif
            SCHANNEL_CRED legacy{};
            legacy.dwVersion = SCHANNEL_CRED_VERSION;
            legacy.dwFlags = flags;
            return obtain(&legacy);
        }

        int receive(bool handshake){
            std::array<char, 16384> bytes;
            const int count = handshake ? stream->readHandshake(bytes.data(), (int)bytes.size()) :
                                          stream->readRaw(bytes.data(), (int)bytes.size());
            if (count > 0) wire.insert(wire.end(), bytes.data(), bytes.data() + count);
            return count;
        }

        bool retainExtra(const SecBuffer* buffers, size_t count){
            size_t extra = 0;
            for (size_t i = 0; i < count; ++i){
                if (buffers[i].BufferType == SECBUFFER_EXTRA) extra = buffers[i].cbBuffer;
            }
            if (extra > wire.size()) return false;
            wire.erase(wire.begin(), wire.end() - (ptrdiff_t)extra);
            return true;
        }

        // Also check the SSL policy explicitly. Some Schannel implementations accept
        // SCH_CRED_AUTO_CRED_VALIDATION without validating the remote certificate.
        bool trusted(){
            PCCERT_CONTEXT peer = nullptr;
            if (QueryContextAttributesW(&context, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &peer) != SEC_E_OK || !peer) return false;
            CERT_CHAIN_PARA params{};
            params.cbSize = sizeof(params);
            LPSTR usage = const_cast<LPSTR>(szOID_PKIX_KP_SERVER_AUTH);
            params.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
            params.RequestedUsage.Usage.cUsageIdentifier = 1;
            params.RequestedUsage.Usage.rgpszUsageIdentifier = &usage;
            PCCERT_CHAIN_CONTEXT chain = nullptr;
            bool valid = false;
            if (CertGetCertificateChain(nullptr, peer, nullptr, peer->hCertStore, &params, 0, nullptr, &chain)){
                HTTPSPolicyCallbackData data{};
                data.cbStruct = sizeof(data);
                data.dwAuthType = AUTHTYPE_SERVER;
                data.pwszServerName = name.data();
                CERT_CHAIN_POLICY_PARA policy{};
                policy.cbSize = sizeof(policy);
                policy.pvExtraPolicyPara = &data;
                CERT_CHAIN_POLICY_STATUS result{};
                result.cbSize = sizeof(result);
                // A TLS provider can report policy success even for an incomplete chain.
                valid = chain->TrustStatus.dwErrorStatus == CERT_TRUST_NO_ERROR &&
                        CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &policy, &result) && result.dwError == 0;
                CertFreeCertificateChain(chain);
            }
            CertFreeCertificateContext(peer);
            if (!valid) stream->detail = "TLS server certificate or name was not accepted";
            return valid;
        }

        bool negotiate(){
            constexpr ULONG flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                                    ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_EXTENDED_ERROR;
            bool needInput = haveContext && wire.empty();
            while (!stream->expired()){
                if (needInput && receive(true) <= 0) return false;
                if (wire.size() > (1u << 20)) return false;
                SecBuffer inputs[] = {{(ULONG)wire.size(), SECBUFFER_TOKEN, wire.data()}, {0, SECBUFFER_EMPTY, nullptr}};
                SecBufferDesc input{SECBUFFER_VERSION, 2, inputs};
                SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
                SecBufferDesc output{SECBUFFER_VERSION, 1, &out};
                ULONG returned = 0;
                TimeStamp expiry;
                const auto status = InitializeSecurityContextW(
                    &credentials, haveContext ? &context : nullptr, name.data(), flags, 0, SECURITY_NATIVE_DREP,
                    haveContext ? &input : nullptr, 0, &context, &output, &returned, &expiry);
                if (status == SEC_E_OK || status == SEC_I_CONTINUE_NEEDED) haveContext = true;
                const bool sent = !out.cbBuffer || (out.pvBuffer && stream->writeAll((const char*)out.pvBuffer, (int)out.cbBuffer));
                if (out.pvBuffer) FreeContextBuffer(out.pvBuffer);
                if (!sent) return false;
                if (status == SEC_E_INCOMPLETE_MESSAGE){
                    needInput = true;
                    continue;
                }
                if (!retainExtra(inputs, 2)) return false;
                if (status == SEC_E_OK){
                    return trusted() && QueryContextAttributesW(&context, SECPKG_ATTR_STREAM_SIZES, &sizes) == SEC_E_OK &&
                           sizes.cbMaximumMessage > 0;
                }
                if (status != SEC_I_CONTINUE_NEEDED){
                    stream->detail = "Schannel handshake failed (" + std::to_string((unsigned long)status) + ")";
                    return false;
                }
                needInput = wire.empty();
            }
            return false;
        }

    public:
        ~SchannelStream() override{
            if (haveContext) DeleteSecurityContext(&context);
            if (haveCredentials) FreeCredentialsHandle(&credentials);
        }

        bool handshake(NativeStream& connection) override{
            stream = &connection;
            bool invalid = false;
            name = StringUtils::utf8ToWString(stream->link.options.host, invalid);
            if (invalid || name.empty() || !stream->connectSocket()) return false;
            haveCredentials = acquire();
            return haveCredentials && negotiate();
        }

        int read(char* data, int length) override{
            while (plaintext.empty()){
                if (eof) return 0;
                if (wire.empty()){
                    const int n = receive(false);
                    if (n <= 0) return n == wouldBlock ? wouldBlock : ioError;
                }
                if (wire.size() > (1u << 20)) return ioError;
                SecBuffer buffers[4] = {{(ULONG)wire.size(), SECBUFFER_DATA, wire.data()}};
                SecBufferDesc message{SECBUFFER_VERSION, 4, buffers};
                const auto status = DecryptMessage(&context, &message, 0, nullptr);
                if (status == SEC_E_INCOMPLETE_MESSAGE){
                    const int n = receive(false);
                    if (n <= 0) return n == wouldBlock ? wouldBlock : ioError;
                    continue;
                }
                if (status == SEC_I_CONTEXT_EXPIRED){ eof = true; return 0; }
                if (status != SEC_E_OK && status != SEC_I_RENEGOTIATE) return ioError;
                for (const auto& buf : buffers){
                    if (buf.BufferType == SECBUFFER_DATA && buf.cbBuffer)
                        plaintext.append((const char*)buf.pvBuffer, buf.cbBuffer);
                }
                if (!retainExtra(buffers, 4)) return ioError;
                if (status == SEC_I_RENEGOTIATE){
                    stream->started = Clock::now();
                    if (!negotiate()) return ioError;
                }
            }
            const auto count = std::min<size_t>((size_t)length, plaintext.size());
            std::memcpy(data, plaintext.data(), count);
            plaintext.erase(0, count);
            return (int)count;
        }

        int write(const char* data, int length) override{
            const ULONG count = std::min<ULONG>((ULONG)length, sizes.cbMaximumMessage);
            encoded.resize(sizes.cbHeader + count + sizes.cbTrailer);
            char* bytes = encoded.data();
            std::memcpy(bytes + sizes.cbHeader, data, count);
            SecBuffer buffers[4] = {
                {sizes.cbHeader, SECBUFFER_STREAM_HEADER, bytes},
                {count, SECBUFFER_DATA, bytes + sizes.cbHeader},
                {sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, bytes + sizes.cbHeader + count},
                {0, SECBUFFER_EMPTY, nullptr}
            };
            SecBufferDesc message{SECBUFFER_VERSION, 4, buffers};
            if (EncryptMessage(&context, 0, &message, 0) != SEC_E_OK) return ioError;
            const int size = (int)(buffers[0].cbBuffer + buffers[1].cbBuffer + buffers[2].cbBuffer);
            return stream->writeAll(bytes, size) ? (int)count : ioError;
        }
    };

    bool tlsAvailable(){ return true; }
    std::unique_ptr<TlsChannel> createTls(){ return std::make_unique<SchannelStream>(); }
}

#endif
