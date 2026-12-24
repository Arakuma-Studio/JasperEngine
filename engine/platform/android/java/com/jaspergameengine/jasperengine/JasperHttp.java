package com.jaspergameengine.jasperengine;

import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.net.ConnectivityManager;
import android.net.NetworkInfo;
import android.net.wifi.WifiManager;
import android.os.Build;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.lang.ref.WeakReference;
import java.net.ConnectException;
import java.net.NoRouteToHostException;
import java.net.ProtocolException;
import java.net.UnknownHostException;
import java.security.KeyStore;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.util.Collections;
import java.util.Map;
import java.util.Set;
import java.util.WeakHashMap;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLException;
import javax.net.ssl.TrustManager;
import javax.net.ssl.TrustManagerFactory;
import javax.net.ssl.X509TrustManager;

import okhttp3.Call;
import okhttp3.Connection;
import okhttp3.ConnectionPool;
import okhttp3.Headers;
import okhttp3.OkHttp;
import okhttp3.OkHttpClient;
import okhttp3.Protocol;
import okhttp3.Request;
import okhttp3.RequestBody;
import okhttp3.Response;

/**
 * The Android backend of the engine's HTTP client (engine/platform/android/HttpBackendAndroid.cpp,
 * engine/core/net/Http.h). One request runs on one thread of a pool; the engine keeps the
 * concurrency limit, the redirect rules and the body handling (files, limits, decoding) in C++:
 * this class moves bytes. Redirects are followed one hop at a time after asking the engine
 * (nativeRedirect). OkHttp accepts custom HTTP method tokens over both HTTP and HTTPS.
 * The native methods are registered by NativeEngine::setupJNI (RegisterNatives).
 */
public final class JasperHttp {

    private JasperHttp() {}

    // ---- the engine (C++)
    private static native boolean nativeResponse(long id, int status, String finalUrl, String[] headers);
    private static native boolean nativeData(long id, byte[] data, int length);
    private static native void nativeComplete(long id, String errorCode, String message);
    // null: deliver the 3xx; {"follow", url, method, keepBody ("1"/"0"), name, value, ...}; {"fail"}
    private static native String[] nativeRedirect(long id, int status, String location, String[] headers);

    private static final ExecutorService pool = Executors.newCachedThreadPool(new ThreadFactory() {
        private final AtomicInteger count = new AtomicInteger(1);
        @Override
        public Thread newThread(Runnable r) {
            Thread thread = new Thread(r, "JasperHttp-" + count.getAndIncrement());
            thread.setDaemon(true);
            return thread;
        }
    });

    private static final class Job {
        final long id;
        volatile boolean cancelled;
        volatile Call connection;
        int responseCode;
        Job(long id) { this.id = id; }

        void abort() {
            final Call c = connection;
            if (c == null) return;
            // cancel() may touch the network: never on the caller's (main) thread
            pool.execute(new Runnable() {
                @Override
                public void run() {
                    try { c.cancel(); } catch (Throwable ignored) {}
                }
            });
        }
    }

    private static final Map<Long, Job> jobs = new ConcurrentHashMap<>();

    // OkHttp can pool a length-delimited HTTP/1.0 response without keep-alive.
    // Mark that specific connection before another worker can acquire it. Waiting
    // for close() to evict idle connections races with a concurrent upload.
    private static final Set<Connection> retired = Collections.synchronizedSet(
        Collections.newSetFromMap(new WeakHashMap<Connection, Boolean>()));

    private static final class RetiredBeforeSend extends ProtocolException {
        private static final long serialVersionUID = 1L;
    }

    private static boolean persistentHttp10(Response response) {
        boolean keepAlive = false;
        for (String value : response.headers("Connection")) {
            for (String token : value.split(",")) {
                if ("close".equalsIgnoreCase(token.trim())) return false;
                if ("keep-alive".equalsIgnoreCase(token.trim())) keepAlive = true;
            }
        }
        return keepAlive;
    }

    private static volatile Context appContext;
    private static volatile WeakReference<Activity> currentActivity = new WeakReference<>(null);
    private static final String LAN_PERMISSION = "android.permission.ACCESS_LOCAL_NETWORK";
    private static final int LAN_REQUEST = 0x4A46;
    private static volatile boolean lanPending;
    private static volatile boolean lanAsked;
    private static WifiManager.MulticastLock wifiLock;

    /** NativeEngine::setupJNI: the context that tells whether the device has a network. */
    public static void init(Context context) {
        appContext = context != null ? context.getApplicationContext() : null;
        currentActivity = new WeakReference<>(context instanceof Activity ? (Activity) context : null);
    }

    // The target SDK also matters. Android 17 retains the implicit grant for older games.
    @SuppressWarnings("deprecation")
    public static String localNetworkPermission(boolean request) {
        Activity activity = currentActivity.get();
        if (activity == null) return "unavailable";
        if (Build.VERSION.SDK_INT < 37 || activity.getApplicationInfo().targetSdkVersion < 37) return "not_required";
        if (activity.checkSelfPermission(LAN_PERMISSION) == PackageManager.PERMISSION_GRANTED) return "granted";
        if (lanPending) return "pending";
        try {
            String[] permissions = activity.getPackageManager()
                .getPackageInfo(activity.getPackageName(), PackageManager.GET_PERMISSIONS).requestedPermissions;
            if (permissions == null || !java.util.Arrays.asList(permissions).contains(LAN_PERMISSION)) return "not_declared";
        } catch (PackageManager.NameNotFoundException e) {
            return "unavailable";
        }
        if (!request) return lanAsked ? "denied" : "not_requested";
        lanPending = true;
        activity.runOnUiThread(new Runnable() {
            @Override public void run() {
                try {
                    activity.requestPermissions(new String[] { LAN_PERMISSION }, LAN_REQUEST);
                } catch (RuntimeException e) {
                    onRequestPermissionsResult(LAN_REQUEST);
                }
            }
        });
        return "pending";
    }

    static void onRequestPermissionsResult(int code) {
        if (code != LAN_REQUEST) return;
        lanAsked = true;
        lanPending = false;
    }

    // Android filters incoming multicast on Wi-Fi. Each joining socket holds one
    // reference, released on close, failure or Play stop. Ethernet needs no lock.
    public static synchronized boolean multicastLock(boolean acquire) {
        try {
            if (!acquire) {
                if (wifiLock == null || !wifiLock.isHeld()) return false;
                wifiLock.release();
                return true;
            }
            Context context = appContext;
            if (context == null || context.checkSelfPermission("android.permission.CHANGE_WIFI_MULTICAST_STATE")
                    != PackageManager.PERMISSION_GRANTED) return false;
            if (wifiLock == null) {
                WifiManager wifi = (WifiManager) context.getSystemService(Context.WIFI_SERVICE);
                if (wifi == null) return false;
                wifiLock = wifi.createMulticastLock("JasperEngine:Udp");
                wifiLock.setReferenceCounted(true);
            }
            wifiLock.acquire();
            return true;
        } catch (RuntimeException e) {
            return false;
        }
    }

    // false only when the OS says there is no connection (unknown: true)
    @SuppressWarnings("deprecation") // getActiveNetworkInfo: API 21+ has nothing simpler
    private static boolean hasNetwork() {
        Context context = appContext;
        if (context == null) return true;
        try {
            ConnectivityManager manager = (ConnectivityManager) context.getSystemService(Context.CONNECTIVITY_SERVICE);
            if (manager == null) return true;
            NetworkInfo info = manager.getActiveNetworkInfo();
            return info != null && info.isConnected();
        } catch (SecurityException e) {
            // no ACCESS_NETWORK_STATE permission: it cannot tell
            return true;
        }
    }

    /** The game thread: starts request `id` (headers are name, value pairs). */
    public static void start(final long id, final String method, final String url, final String[] headers, final byte[] body,
                             final int connectTimeoutMs, final int timeoutMs, final boolean verifyTls) {
        final Job job = new Job(id);
        jobs.put(id, job);
        pool.execute(new Runnable() {
            @Override
            public void run() {
                String[] result;
                try {
                    result = transfer(job, method, url, headers, body, connectTimeoutMs, timeoutMs, verifyTls);
                } catch (Throwable t) {
                    result = new String[] {"network", String.valueOf(t)};
                }
                jobs.remove(id);
                nativeComplete(id, result[0], result[1]);
            }
        });
    }

    /** The game thread: ends request `id` soon (its completion reports "cancelled"). */
    public static void cancel(long id) {
        Job job = jobs.get(id);
        if (job == null) return;
        job.cancelled = true;
        job.abort();
    }

    // {errorCode, message}: {"", ""} when the response was read whole
    private static String[] transfer(final Job job, String method, String url, String[] headers, byte[] body,
                                     int connectTimeoutMs, int timeoutMs, boolean verifyTls) {
        final long deadline = timeoutMs > 0 ? System.nanoTime() + timeoutMs * 1000000L : Long.MAX_VALUE;
        OkHttpClient client = client(verifyTls).newBuilder()
            // Recover a stale pooled connection only for a safe read. OkHttp also
            // resends on 408 and 503 (Retry-After: 0), even for a POST. Preserve
            // those responses for the engine's retry policy, including their headers.
            .retryOnConnectionFailure("GET".equals(method) || "HEAD".equals(method))
            .addNetworkInterceptor(chain -> {
                Connection connection = chain.connection();
                if (retired.contains(connection)) throw new RetiredBeforeSend();
                Response received = chain.proceed(chain.request());
                if (received.protocol() == Protocol.HTTP_1_0 && !persistentHttp10(received)) retired.add(connection);
                job.responseCode = received.code();
                return job.responseCode == 408 || job.responseCode == 503
                    ? received.newBuilder().code(500).build() : received;
            })
            .connectTimeout(Math.max(0, connectTimeoutMs), TimeUnit.MILLISECONDS)
            .readTimeout(0, TimeUnit.MILLISECONDS)
            .writeTimeout(0, TimeUnit.MILLISECONDS)
            .build();
        while (true) {
            if (job.cancelled) return new String[] {"cancelled", ""};
            try {
                Headers.Builder fields = new Headers.Builder();
                for (int i = 0; i + 1 < headers.length; i += 2) {
                    fields.addUnsafeNonAscii(headers[i], headers[i + 1]);
                }
                boolean needsBody = "POST".equals(method) || "PUT".equals(method) || "PATCH".equals(method)
                    || "PROPPATCH".equals(method) || "REPORT".equals(method);
                RequestBody payload = "GET".equals(method) || "HEAD".equals(method) ? null
                    : body != null && body.length > 0 ? RequestBody.create(body)
                    : needsBody ? RequestBody.create(new byte[0]) : null;
                Request request = new Request.Builder().url(url).headers(fields.build()).method(method, payload).build();
                Call call = client.newCall(request);
                job.connection = call;
                if (job.cancelled) return new String[] {"cancelled", ""};
                if (timeoutMs > 0) {
                    // A redirect shares the original deadline, including DNS, connect and body transfer.
                    long left = deadline - System.nanoTime();
                    if (left <= 0) return new String[] {"timeout", ""};
                    call.timeout().timeout(left, TimeUnit.NANOSECONDS);
                }
                try (Response response = call.execute()) {
                    int status = job.responseCode;
                    String[] received = responseHeaders(response.headers());
                    String location = response.header("Location");
                    if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && location != null) {
                        String[] next = nativeRedirect(job.id, status, location, received);
                        if (next != null && next.length > 0 && "fail".equals(next[0])) return new String[] {"", ""};
                        if (next != null && next.length >= 4 && "follow".equals(next[0])) {
                            url = next[1];
                            method = next[2];
                            if (!"1".equals(next[3])) body = null;
                            headers = java.util.Arrays.copyOfRange(next, 4, next.length);
                            continue;
                        }
                    }
                    if (!nativeResponse(job.id, status, response.request().url().toString(), received)
                            || "HEAD".equals(method)) return new String[] {"", ""};
                    InputStream in = response.body().byteStream();
                    final byte[] buffer = new byte[64 * 1024];
                    int n;
                    while ((n = in.read(buffer)) != -1) {
                        if (job.cancelled) return new String[] {"cancelled", ""};
                        if (n > 0 && !nativeData(job.id, buffer, n)) return new String[] {"", ""};
                    }
                    return new String[] {"", ""};
                }
            } catch (RetiredBeforeSend e) {
                // The interceptor rejected the socket before writing any request bytes.
                // A fresh pool cannot inherit it. The original deadline still applies.
                client = client.newBuilder().connectionPool(new ConnectionPool(0, 1, TimeUnit.SECONDS)).build();
            } catch (IllegalArgumentException e) {
                return failure(job, "invalid_url", e);
            } catch (java.io.InterruptedIOException e) {
                return failure(job, "timeout", e);
            } catch (UnknownHostException e) {
                return failure(job, hasNetwork() ? "dns" : "offline", e);
            } catch (ConnectException | NoRouteToHostException e) {
                return failure(job, hasNetwork() ? "connect" : "offline", e);
            } catch (SSLException e) {
                return failure(job, "tls", e);
            } catch (IOException e) {
                return failure(job, timeoutMs > 0 && System.nanoTime() >= deadline ? "timeout" : "network", e);
            } finally {
                job.connection = null;
            }
        }
    }

    private static String[] failure(Job job, String code, Exception e) {
        if (job.cancelled) return new String[] {"cancelled", ""};
        return new String[] {code, String.valueOf(e.getMessage())};
    }

    private static String[] responseHeaders(Headers headers) {
        String[] result = new String[headers.size() * 2];
        for (int i = 0; i < headers.size(); ++i) {
            result[i * 2] = headers.name(i);
            result[i * 2 + 1] = headers.value(i);
        }
        return result;
    }

    // One connection pool per trust policy. The prebuilt player's manifest does not run
    // AndroidX Startup, so initialise on demand in both export paths.
    private static OkHttpClient verified;
    private static OkHttpClient unverified;

    private static synchronized OkHttpClient client(boolean verifyTls) {
        OkHttpClient cached = verifyTls ? verified : unverified;
        if (cached != null) return cached;
        if (verified == null && unverified == null && appContext != null) OkHttp.INSTANCE.initialize(appContext);
        OkHttpClient.Builder builder = new OkHttpClient.Builder()
            .followRedirects(false)
            .followSslRedirects(false);
        configureTls(builder, verifyTls);
        OkHttpClient client = builder.build();
        if (verifyTls) verified = client;
        else unverified = client;
        return client;
    }

    private static void configureTls(OkHttpClient.Builder builder, boolean verifyTls) {
        if (!verifyTls) {
            try {
                X509TrustManager trust = new X509TrustManager() {
                    @Override public void checkClientTrusted(X509Certificate[] chain, String authType) {}
                    @Override public void checkServerTrusted(X509Certificate[] chain, String authType) {}
                    @Override public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
                };
                SSLContext context = SSLContext.getInstance("TLS");
                context.init(null, new TrustManager[] {trust}, null);
                builder.sslSocketFactory(context.getSocketFactory(), trust);
                builder.hostnameVerifier((hostname, session) -> true);
            } catch (Exception e) {
                throw new IllegalStateException("Unable to configure the TLS client", e);
            }
            return;
        }
        LegacyTls legacy = legacyTls();
        if (legacy != null) builder.sslSocketFactory(legacy.context.getSocketFactory(), legacy.trust);
    }

    static SSLContext socketContext() throws java.security.NoSuchAlgorithmException {
        LegacyTls legacy = legacyTls();
        return legacy != null ? legacy.context : SSLContext.getDefault();
    }

    // Only the first verified connection on Android 7.0 needs to copy the trust store.
    // The opt-out HTTP client never supplies a context to a socket.
    private static LegacyTls legacyTls() {
        return Build.VERSION.SDK_INT < 25 ? LegacyTls.INSTANCE : null;
    }

    private static final class LegacyTls {
        static final LegacyTls INSTANCE = createLegacyTls();
        final SSLContext context;
        final X509TrustManager trust;

        LegacyTls(SSLContext context, X509TrustManager trust) {
            this.context = context;
            this.trust = trust;
        }
    }

    private static LegacyTls createLegacyTls() {
        try {
            KeyStore store = KeyStore.getInstance(KeyStore.getDefaultType());
            store.load(null, null);
            KeyStore system = KeyStore.getInstance("AndroidCAStore");
            system.load(null, null);
            java.util.Enumeration<String> aliases = system.aliases();
            while (aliases.hasMoreElements()) {
                String alias = aliases.nextElement();
                Certificate certificate = system.getCertificate(alias);
                if (certificate != null) store.setCertificateEntry(alias, certificate);
            }
            CertificateFactory factory = CertificateFactory.getInstance("X.509");
            store.setCertificateEntry("jasper-isrg-root-x1", factory.generateCertificate(new ByteArrayInputStream(ISRG_ROOT_X1.getBytes("US-ASCII"))));
            store.setCertificateEntry("jasper-isrg-root-x2", factory.generateCertificate(new ByteArrayInputStream(ISRG_ROOT_X2.getBytes("US-ASCII"))));
            TrustManagerFactory trust = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
            trust.init(store);
            SSLContext context = SSLContext.getInstance("TLS");
            TrustManager[] managers = trust.getTrustManagers();
            context.init(null, managers, null);
            return new LegacyTls(context, (X509TrustManager) managers[0]);
        } catch (Exception e) {
            // Keep the system trust store when additional roots cannot be installed.
            return null;
        }
    }

    // Let's Encrypt's roots (https://letsencrypt.org/certificates/), valid until 2035 / 2040
    private static final String ISRG_ROOT_X1 =
        "-----BEGIN CERTIFICATE-----\n" +
        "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\n" +
        "-----END CERTIFICATE-----\n";
    private static final String ISRG_ROOT_X2 =
        "-----BEGIN CERTIFICATE-----\n" +
        "MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQsw\n" +
        "CQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJuZXQgU2VjdXJpdHkgUmVzZWFyY2gg\n" +
        "R3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBYMjAeFw0yMDA5MDQwMDAwMDBaFw00\n" +
        "MDA5MTcxNjAwMDBaME8xCzAJBgNVBAYTAlVTMSkwJwYDVQQKEyBJbnRlcm5ldCBT\n" +
        "ZWN1cml0eSBSZXNlYXJjaCBHcm91cDEVMBMGA1UEAxMMSVNSRyBSb290IFgyMHYw\n" +
        "EAYHKoZIzj0CAQYFK4EEACIDYgAEzZvVn4CDCuwJSvMWSj5cz3es3mcFDR0HttwW\n" +
        "+1qLFNvicWDEukWVEYmO6gbf9yoWHKS5xcUy4APgHoIYOIvXRdgKam7mAHf7AlF9\n" +
        "ItgKbppbd9/w+kHsOdx1ymgHDB/qo0IwQDAOBgNVHQ8BAf8EBAMCAQYwDwYDVR0T\n" +
        "AQH/BAUwAwEB/zAdBgNVHQ4EFgQUfEKWrt5LSDv6kviejM9ti6lyN5UwCgYIKoZI\n" +
        "zj0EAwMDaAAwZQIwe3lORlCEwkSHRhtFcP9Ymd70/aTSVaYgLXTWNLxBo1BfASdW\n" +
        "tL4ndQavEi51mI38AjEAi/V3bNTIZargCyzuFJ0nN6T5U6VR5CmD1/iQMVtCnwr1\n" +
        "/q4AaOeMSQ+2b1tbFfLn\n" +
        "-----END CERTIFICATE-----\n";
}
