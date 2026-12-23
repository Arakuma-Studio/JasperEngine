// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

package com.jaspergameengine.jasperengine;

import java.nio.ByteBuffer;
import java.security.NoSuchAlgorithmException;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLEngine;
import javax.net.ssl.SSLEngineResult;
import javax.net.ssl.SSLException;
import javax.net.ssl.SSLParameters;

// SocketTlsAndroid drives the system SSLEngine on the socket worker. The same
// nonblocking native socket handles local binding, timeouts and cancellation.
public final class JasperTls {
    private final SSLEngine engine;
    private final ByteBuffer input, output, source, plain;

    // Read by JNI after a step. Only unconsumed TLS records survive in input.
    int retained, consumed, produced;

    public JasperTls(String host, int port, ByteBuffer input, ByteBuffer output,
                     ByteBuffer source, ByteBuffer plain) throws NoSuchAlgorithmException, SSLException {
        this.input = input;
        this.output = output;
        this.source = source;
        this.plain = plain;
        engine = SSLContext.getDefault().createSSLEngine(host, port);
        engine.setUseClientMode(true);
        SSLParameters params = engine.getSSLParameters();
        params.setEndpointIdentificationAlgorithm("HTTPS");
        engine.setSSLParameters(params);
        engine.beginHandshake();
    }

    // request = -1 handshake, 0 read, >0 bytes offered for a write. Return -1
    // for more wire input, -2 for close_notify, otherwise bytes to flush.
    public int step(int received, int request) throws SSLException {
        input.position(retained + received);
        consumed = produced = 0;
        for (;;) {
            SSLEngineResult.HandshakeStatus status = engine.getHandshakeStatus();
            if (status == SSLEngineResult.HandshakeStatus.NEED_TASK) {
                Runnable task;
                while ((task = engine.getDelegatedTask()) != null) task.run();
                continue;
            }
            boolean ready = status == SSLEngineResult.HandshakeStatus.NOT_HANDSHAKING;
            if (ready && request < 0) return 0;
            boolean writing = status == SSLEngineResult.HandshakeStatus.NEED_WRAP || (ready && request > 0);
            SSLEngineResult result;
            if (writing) {
                source.clear();
                source.limit(ready ? request : 0);
                output.clear();
                result = engine.wrap(source, output);
                consumed = result.bytesConsumed();
            } else {
                input.flip();
                plain.clear();
                result = engine.unwrap(input, plain);
                input.compact();
                retained = input.position();
                produced = result.bytesProduced();
            }
            switch (result.getStatus()) {
                case BUFFER_UNDERFLOW:
                    if (retained == input.capacity()) throw new SSLException("TLS record too large");
                    return -1;
                case BUFFER_OVERFLOW:
                    throw new SSLException("TLS record too large");
                case CLOSED:
                    return -2;
                case OK:
                    if (writing && (consumed > 0 || result.bytesProduced() > 0)) return result.bytesProduced();
                    if (produced > 0) return 0;
                    if (result.bytesConsumed() == 0 && result.getHandshakeStatus() == status)
                        throw new SSLException("TLS engine made no progress");
                    break;
            }
        }
    }
}
