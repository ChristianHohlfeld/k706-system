package local.k706.guard;

/** v2.11: release.json muss verbindlich zu SHA256SUMS und APK passen (Astra-Gegencheck 11, gemischter Release-Stand). */
public class UpdateMetaTest {
    static int fails, checks;
    static void check(boolean ok, String what) { checks++; if (!ok) { fails++; System.out.println("  FAIL " + what); } }

    public static void main(String[] a) {
        String x = repeat('a'), y = repeat('b');
        check(UpdateMeta.mismatch(x, 52, x, null, -1) == null, "stimmig vor dem Laden");
        check(UpdateMeta.mismatch(x, 52, x, x, 52) == null, "stimmig nach dem Laden");
        check(UpdateMeta.mismatch(x.toUpperCase(), 52, x, x, 52) == null, "Gross-/Kleinschreibung egal");
        check(UpdateMeta.mismatch("", 52, x, null, -1) != null, "release.json ohne sha256");
        check(UpdateMeta.mismatch(null, 52, x, null, -1) != null, "release.json fehlt");
        check(UpdateMeta.mismatch(x, -1, x, null, -1) != null, "release.json ohne versionCode");
        check(UpdateMeta.mismatch(y, 52, x, null, -1) != null, "neue release.json, alte SHA256SUMS");
        check(UpdateMeta.mismatch(x, 52, x, y, 52) != null, "neue SHA256SUMS/release.json, alte APK");
        check(UpdateMeta.mismatch(x, 52, x, x, 51) != null, "versionCode der APK weicht ab");
        check(UpdateMeta.mismatch("zz", 52, "zz", "zz", 52) != null, "kein SHA-256");
        if (fails > 0) { System.out.println("UpdateMetaTest FEHLER: " + fails + " von " + checks); System.exit(1); }
        System.out.println("UpdateMetaTest OK — " + checks + " checks");
    }

    static String repeat(char c) { StringBuilder b = new StringBuilder(); for (int i = 0; i < 64; i++) b.append(c); return b.toString(); }
}
