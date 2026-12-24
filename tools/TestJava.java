import java.io.ByteArrayInputStream;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.security.MessageDigest;
import java.time.LocalDate;
import java.util.Locale;
import java.util.logging.Logger;
import java.util.stream.Collectors;
import java.util.stream.IntStream;
import javax.net.ssl.SSLContext;
import javax.xml.parsers.DocumentBuilderFactory;

/** Runs on the brick in test_update.py, it finds out what is missing in the Java runtime. */
public class TestJava {
    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws Exception {
        check(IntStream.range(0, 5).mapToObj(x -> "" + x * 2).collect(Collectors.joining(",")).equals("0,2,4,6,8"), "lambda");
        check(String.format(Locale.US, "%.3f", Math.PI).equals("3.142") && Math.abs(Math.sin(1) - 0.8414709848) < 1e-9, "numbers");
        check(LocalDate.of(2026, 12, 24).getDayOfWeek().getValue() == 4, "time");
        try (ServerSocket server = new ServerSocket(0); Socket a = new Socket("127.0.0.1", server.getLocalPort()); Socket b = server.accept()) {
            a.getOutputStream().write(42);
            check(b.getInputStream().read() == 42, "network");
        }
        check(MessageDigest.getInstance("SHA-256").digest(new byte[1]).length == 32, "hash");
        check(SSLContext.getDefault().getSupportedSSLParameters().getCipherSuites().length > 10, "TLS");
        check(DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(new ByteArrayInputStream("<a/>".getBytes())).getDocumentElement().getTagName().equals("a"), "XML");
        Logger.getLogger("test").info("logging");
        Thread thread = new Thread(() -> { });
        thread.start();
        thread.join();
        System.out.println(System.getProperty("java.version") + " " + System.getProperty("java.vm.info"));
        System.out.println(Files.readAllLines(Paths.get("/proc/meminfo")).get(0));
        System.out.println("everything works");
    }
}
