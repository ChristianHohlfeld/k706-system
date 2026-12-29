package local.k706.guard;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.Collections;
import java.util.Date;
import java.util.Locale;

import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SNIHostName;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

/**
 * v2.17 Ein einzelner HTTP/1.1-GET fuer die Preisquellen (FuelPrice) – bewusst ohne den URLConnection-Stapel: dessen
 * Android-Unterbau (OkHttp, retryOnConnectionFailure) und das JDK wiederholen einen GET nach Verbindungsabbruch stillschweigend.
 * Hier: genau ein Versand, keine Weiterleitung (3xx = Antwortcode), kein Cache, kein gzip, Gesamtzeitlimit (Verbindung,
 * TLS, Lesen; cancel() von aussen schliesst den Socket), hoechstens 512 KiB. HTTPS mit Systemvertrauen, SNI und
 * Hostnamenpruefung; Klartext-HTTP nur, wenn ausdruecklich erlaubt (lokaler Testserver). Kein Logging der URL.
 */
final class FuelHttp {
    static final int MAX_BYTES = 512 * 1024;
    static final String UA = "k706-radio";

    private final String url;
    private final long totalMs;
    private final boolean allowHttp;
    private volatile Socket sock;
    private volatile boolean cancelled;

    FuelHttp(String url, long totalMs, boolean allowHttp) { this.url = url; this.totalMs = totalMs; this.allowHttp = allowHttp; }

    void cancel() {
        cancelled = true;
        Socket s = sock;
        if (s != null) try { s.close(); } catch (IOException ignored) {}
    }

    /** Antwort; code -1 = Versandabbruch, Zeitlimit oder keine gueltige Antwort. */
    FuelPlan.Resp run() {
        long end = System.nanoTime() / 1_000_000L + totalMs;
        Socket s = null;
        try {
            URI u = new URI(url);
            boolean tls = "https".equals(u.getScheme());
            if (!tls && !(allowHttp && "http".equals(u.getScheme()))) return new FuelPlan.Resp(-1, null, -1);
            String host = u.getHost();
            int port = u.getPort() > 0 ? u.getPort() : tls ? 443 : 80;
            String path = (u.getRawPath() == null || u.getRawPath().isEmpty() ? "/" : u.getRawPath()) + (u.getRawQuery() == null ? "" : "?" + u.getRawQuery());
            s = new Socket();
            sock = s;
            if (cancelled) throw new IOException("abgebrochen");
            s.connect(new InetSocketAddress(host, port), left(end));
            s.setSoTimeout(left(end));
            if (tls) {
                SSLSocket ss = (SSLSocket) ((SSLSocketFactory) SSLSocketFactory.getDefault()).createSocket(s, host, port, true);
                sock = s = ss;
                try {
                    SSLParameters p = ss.getSSLParameters();
                    p.setServerNames(Collections.singletonList(new SNIHostName(host)));
                    ss.setSSLParameters(p);
                } catch (RuntimeException ignored) {}
                ss.setSoTimeout(left(end));
                ss.startHandshake();
                if (!HttpsURLConnection.getDefaultHostnameVerifier().verify(host, ss.getSession())) throw new IOException("Zertifikat passt nicht zum Host");
            }
            OutputStream o = s.getOutputStream();
            o.write(("GET " + path + " HTTP/1.1\r\nHost: " + host + (u.getPort() > 0 ? ":" + port : "") + "\r\nUser-Agent: " + UA
                    + "\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
            o.flush();
            InputStream in = s.getInputStream();
            String status = line(in, s, end);
            String[] sp = status.split(" ", 3);
            if (sp.length < 2 || !sp[0].startsWith("HTTP/1.")) throw new IOException("keine HTTP-Antwort");
            int code = Integer.parseInt(sp[1]);
            long len = -1, ra = -1;
            boolean chunked = false;
            for (String h; !(h = line(in, s, end)).isEmpty(); ) {
                int c = h.indexOf(':');
                if (c <= 0) continue;
                String k = h.substring(0, c).trim().toLowerCase(Locale.ROOT), v = h.substring(c + 1).trim();
                if (k.equals("content-length")) len = Long.parseLong(v);
                else if (k.equals("transfer-encoding")) chunked = v.toLowerCase(Locale.ROOT).contains("chunked");
                else if (k.equals("retry-after")) ra = retryAfter(v, System.currentTimeMillis());
            }
            ByteArrayOutputStream b = new ByteArrayOutputStream();
            if (chunked) {
                while (true) {
                    String sz = line(in, s, end);
                    int semi = sz.indexOf(';');
                    long n = Long.parseLong((semi < 0 ? sz : sz.substring(0, semi)).trim(), 16);
                    if (n == 0) break;
                    copy(in, b, n, s, end);
                    line(in, s, end);
                }
            } else if (len >= 0) copy(in, b, len, s, end);
            else copy(in, b, Long.MAX_VALUE, s, end);
            return new FuelPlan.Resp(code, new String(b.toByteArray(), StandardCharsets.UTF_8), ra);
        } catch (Exception e) {
            return new FuelPlan.Resp(-1, null, -1);
        } finally {
            if (s != null) try { s.close(); } catch (IOException ignored) {}
        }
    }

    private static int left(long end) throws IOException {
        long l = end - System.nanoTime() / 1_000_000L;
        if (l <= 0) throw new IOException("Zeitlimit");
        return (int) Math.min(Integer.MAX_VALUE, l);
    }

    private static String line(InputStream in, Socket s, long end) throws IOException {
        StringBuilder b = new StringBuilder();
        while (true) {
            s.setSoTimeout(left(end));
            int c = in.read();
            if (c < 0) throw new IOException("Ende");
            if (c == '\n') break;
            if (c != '\r') b.append((char) c);
            if (b.length() > 8192) throw new IOException("Zeile zu lang");
        }
        return b.toString();
    }

    private static void copy(InputStream in, ByteArrayOutputStream o, long n, Socket s, long end) throws IOException {
        byte[] buf = new byte[8192];
        while (n > 0) {
            s.setSoTimeout(left(end));
            int k = in.read(buf, 0, (int) Math.min(buf.length, n));
            if (k < 0) { if (n != Long.MAX_VALUE) throw new IOException("Antwort gekuerzt"); break; }
            o.write(buf, 0, k);
            if (n != Long.MAX_VALUE) n -= k;
            if (o.size() > MAX_BYTES) throw new IOException("Antwort zu gross");
        }
    }

    /** Retry-After: Sekunden oder HTTP-Datum -> ms (>= 0), -1 = unlesbar. */
    static long retryAfter(String v, long nowUtc) {
        if (v == null) return -1;
        v = v.trim();
        if (v.matches("\\d{1,9}")) return Long.parseLong(v) * 1000;
        try {
            SimpleDateFormat f = new SimpleDateFormat("EEE, dd MMM yyyy HH:mm:ss zzz", Locale.US);
            Date d = f.parse(v);
            return d == null ? -1 : Math.max(0, d.getTime() - nowUtc);
        } catch (java.text.ParseException e) { return -1; }
    }
}
