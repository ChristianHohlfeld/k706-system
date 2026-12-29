package local.k706.guard;

import java.util.*;

/**
 * v2.18 Was ist neu: die App liefert genau das geprüfte Protokoll an den Renderer (setLines 8) – erste Zeile = installierte
 * Version aus BuildInfo, oberster Eintrag = diese Version mit Punkten, nur Kopf-/Punktzeilen, keine Escapes.
 * Die Freigabe-Regeln selbst prüft ops/changelog-check.py (build-check + release).
 *   bash core/test/run.sh
 */
public class ChangelogTest {
    static int fails, checks;

    static void ok(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    public static void main(String[] a) {
        String[] l = Changelog.lines();
        ok(l.length == Changelog.TEXT.length + 1, "lines = Kopf + TEXT");
        ok(l[0].equals("# " + BuildInfo.VERSION + " | " + BuildInfo.CODE), "erste Zeile = installierte Version (" + l[0] + ")");
        ok(l.length > 2 && l[1].startsWith("@ " + BuildInfo.VERSION + " | " + BuildInfo.CODE + " | "), "oberster Eintrag = BuildInfo (" + (l.length > 1 ? l[1] : "") + ")");
        ok(l.length > 2 && l[2].startsWith("- ") && l[2].trim().length() > 12, "oberster Eintrag hat einen Punkt");
        Set<String> names = new HashSet<>();
        int heads = 0, prevCode = Integer.MAX_VALUE;
        boolean needItem = false;
        for (int i = 1; i < l.length; i++) {
            String s = l[i];
            ok(s.indexOf('\\') < 0 && s.indexOf('\n') < 0 && s.indexOf('\t') < 0, "keine Escapes/Steuerzeichen: " + s);
            if (s.startsWith("@ ")) {
                ok(!needItem, "Version ohne Punkt vor: " + s);
                String[] f = s.substring(2).split(" \\| ", -1);
                ok(f.length == 4 && f[2].matches("\\d{4}-\\d{2}-\\d{2}") && !f[3].trim().isEmpty(), "Kopf mit 4 Feldern: " + s);
                int code = f.length > 1 && f[1].matches("\\d+") ? Integer.parseInt(f[1]) : -1;
                ok(code > 0 && code < prevCode, "versionCode streng fallend: " + s);
                ok(names.add(f[0]), "Version eindeutig: " + f[0]);
                prevCode = code; heads++; needItem = true;
            } else {
                ok(s.startsWith("- ") && heads > 0, "Punktzeile nach einem Kopf: " + s);
                needItem = false;
            }
        }
        ok(!needItem, "letzte Version hat einen Punkt");
        ok(heads >= 2, "mehrere Versionen (" + heads + ")");
        if (fails > 0) { System.out.println("ChangelogTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("ChangelogTest OK — " + checks + " checks, " + heads + " Versionen");
    }
}
