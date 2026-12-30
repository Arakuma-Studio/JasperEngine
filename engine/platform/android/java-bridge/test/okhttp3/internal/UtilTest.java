package okhttp3.internal;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;

import org.junit.Test;

import java.io.Closeable;
import java.io.IOException;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;

// What an SDK compiled against OkHttp 4 links to, on the plain JVM (./gradlew :jasperbridge:testDebugUnitTest)
public class UtilTest {

    @SuppressWarnings("unchecked")
    private static <T extends Throwable> void sneakyThrow(Throwable t) throws T { throw (T) t; }

    // found by name and descriptor, as the SDK's compiled call finds it: static, public, (Closeable)void
    private static void closeQuietly(Closeable closeable) throws Throwable {
        MethodHandles.publicLookup().findStatic(Class.forName("okhttp3.internal.Util"), "closeQuietly",
            MethodType.methodType(void.class, Closeable.class)).invoke(closeable);
    }

    @Test
    public void closesOnceAndSwallowsCheckedExceptions() throws Throwable {
        int[] closed = {0};
        closeQuietly(() -> ++closed[0]);
        closeQuietly(() -> { ++closed[0]; throw new IOException("reset"); });
        closeQuietly(() -> { ++closed[0]; UtilTest.<RuntimeException>sneakyThrow(new Exception("undeclared")); });
        assertEquals(3, closed[0]);
    }

    @Test
    public void rethrowsRuntimeExceptionsAndErrors() {
        RuntimeException bug = new IllegalStateException("bug");
        assertSame(bug, assertThrows(RuntimeException.class, () -> closeQuietly(() -> { throw bug; })));
        Error fatal = new AssertionError("fatal");
        assertSame(fatal, assertThrows(Error.class, () -> closeQuietly(() -> { throw fatal; })));
        assertThrows(NullPointerException.class, () -> closeQuietly(null));
    }
}
