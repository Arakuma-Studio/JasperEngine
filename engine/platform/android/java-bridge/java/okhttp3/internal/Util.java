package okhttp3.internal;

import java.io.Closeable;

/**
 * SDKs compiled against OkHttp 4 call this internal class, which OkHttp 5 (app/build.gradle) removed: without it
 * the call throws NoClassDefFoundError. It holds only what a shipping SDK calls, with OkHttp 4's behaviour. R8 drops
 * it from a game that has no such SDK.
 */
public final class Util {
    private Util() {}

    public static void closeQuietly(Closeable closeable) {
        try {
            closeable.close();
        } catch (RuntimeException e) {
            throw e;
        } catch (Exception ignored) {
            // Exception, not IOException: Kotlin code throws checked exceptions it does not declare
        }
    }
}
