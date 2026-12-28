package local.k706.guard;

import java.util.ArrayList;
import java.util.List;

/**
 * "Meine Designs" (v2.9, ab v2.15 Astra Rev. 3 Abschnitt 1, Migration 3): bis zu sechs benannte Varianten einer Familie.
 * Ablage in den Prefs "k706" (Geraeteschutz-Speicher wie alle Einstellungen), nie im Repository:
 *   my_designs_v3 = je Zeile ein Eintrag, Felder durch TAB: "v3", Name, Familie (apex|maxim|nitro), Farbe aktiv (0|1),
 *                   Farbe (int ARGB), Flaeche (int, derzeit 0), Revision (int)
 *   my_designs    = Altformat bis v2.14 (Name, Tag, Nacht, Akzent, Flaeche, Eigene Farbe) – bleibt unveraendert liegen.
 *                   Fehlt my_designs_v3, werden die Altpaare beim Lesen nach Family.fromLegacy aufgeloest (Apex mit dem
 *                   eigenen Akzent nur bei Akzent 7 "Eigene"); gespeichert wird erst beim naechsten Schreiben, im neuen Schluessel.
 *   style_names   = fuenf umbenannte Altvorlagen (nur noch fuer den alten nativen Pfad).
 * Anwenden schreibt der native Renderer selbst (Familie und Farbe, nie die Helligkeit). Reine Logik, ohne Android testbar;
 * Prefs und Dialoge in {@link MyDesignsUi}.
 */
final class MyDesigns {
    static final String KEY = "my_designs_v3", LEGACY_KEY = "my_designs", NAMES_KEY = "style_names";
    static final String VERSION = "v3";
    static final int MAX = 6, NAME_MAX = 24;
    static final int SAVE = 1, RENAME = 2, DELETE = 3, RENAME_PRESET = 4;   // wie native DESIGN_* (CMD_DESIGN arg = Aktion * 1000 + Index)
    /** Originalnamen der alten Vorlagen (style_names). */
    static final String[] ORIGINAL = {"Eigen", "Amethyst", "Clubsport", "Porzellan", "Maxim"};
    private MyDesigns() {}

    /** Eintrag im neuen Format: Familie 0..2, aktiver Farboverride, Flaeche, Revision (zaehlt jede Aenderung). */
    static final class Entry {
        String name; int fam; boolean colorOn; int color, surface, rev;
        Entry(String name, int fam, boolean colorOn, int color, int surface, int rev) {
            this.name = name; this.fam = fam; this.colorOn = colorOn; this.color = color; this.surface = surface; this.rev = rev;
        }
    }

    /** Alteintrag bis v2.14 (Tag/Nacht-Paar mit Eigen-Farben). */
    static final class Legacy {
        final String name; final int day, night, accent, surface, custom;
        Legacy(String name, int day, int night, int accent, int surface, int custom) {
            this.name = name; this.day = day; this.night = night; this.accent = accent; this.surface = surface; this.custom = custom;
        }
    }

    /** Name bereinigen: Steuerzeichen (auch TAB/Zeilenumbruch) raus, Leerraum zusammenziehen, hoechstens 24 Zeichen. */
    static String clean(String s) {
        if (s == null) return "";
        StringBuilder b = new StringBuilder();
        boolean space = false;
        for (int i = 0; i < s.length(); ) {
            int cp = s.codePointAt(i);
            i += Character.charCount(cp);
            if (Character.isWhitespace(cp) || Character.isSpaceChar(cp)) { space = b.length() > 0; continue; }   // TAB, Umbruch, Leerzeichen
            if (Character.isISOControl(cp) || Character.getType(cp) == Character.FORMAT) continue;              // unsichtbar: weg
            if (space) { b.append(' '); space = false; }
            if (b.codePointCount(0, b.length()) >= NAME_MAX) break;
            b.appendCodePoint(cp);
        }
        return b.toString();
    }

    // ------------------------------------------------------------------ neues Format (v3)
    /** Strenger Leser: nur Zeilen mit "v3", gueltigem Namen, Familie und Aktivbit; hoechstens sechs. */
    static List<Entry> parse(String s) {
        List<Entry> l = new ArrayList<>();
        if (s == null || s.isEmpty()) return l;
        for (String line : s.split("\n")) {
            if (l.size() >= MAX) break;
            String[] f = line.split("\t", -1);
            if (f.length < 7 || !VERSION.equals(f[0])) continue;
            String n = clean(f[1]);
            int fam = Family.parse(f[2]);
            if (n.isEmpty() || fam < 0 || !("0".equals(f[3]) || "1".equals(f[3]))) continue;
            try {
                int color = (int) Long.parseLong(f[4]);
                int surface = Math.max(0, Integer.parseInt(f[5]));
                int rev = Math.max(0, Integer.parseInt(f[6]));
                l.add(new Entry(n, fam, "1".equals(f[3]), color, surface, rev));
            } catch (NumberFormatException ignored) {}
        }
        return l;
    }

    static String encode(List<Entry> l) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < l.size() && i < MAX; i++) {
            Entry e = l.get(i);
            if (b.length() > 0) b.append('\n');
            b.append(VERSION).append('\t').append(clean(e.name)).append('\t').append(Family.id(e.fam)).append('\t')
             .append(e.colorOn ? '1' : '0').append('\t').append(e.color).append('\t').append(e.surface).append('\t').append(e.rev);
        }
        return b.toString();
    }

    // ------------------------------------------------------------------ Altformat (bis v2.14)
    /** Altparser wie bis v2.14: IDs ausserhalb 0..4 -> 0, Akzent 0..7, Flaeche 0..3, kaputte Zeilen ignoriert. */
    static List<Legacy> parseLegacy(String s) {
        List<Legacy> l = new ArrayList<>();
        if (s == null || s.isEmpty()) return l;
        for (String line : s.split("\n")) {
            String[] f = line.split("\t", -1);
            if (f.length < 6 || l.size() >= MAX) continue;
            try {
                String n = clean(f[0]);
                if (n.isEmpty()) continue;
                l.add(new Legacy(n, sanitize(Integer.parseInt(f[1])), sanitize(Integer.parseInt(f[2])),
                        clampAccent(Integer.parseInt(f[3])), clampSurface(Integer.parseInt(f[4])), (int) Long.parseLong(f[5])));
            } catch (NumberFormatException ignored) {}
        }
        return l;
    }

    /** Altpaar -> Familie (Family.fromLegacy); Apex uebernimmt die eigene Farbe nur bei Akzent 7 "Eigene". */
    static Entry convert(Legacy o) {
        int fam = Family.fromLegacy(o.day, o.night);
        boolean on = fam == Family.APEX && o.accent == Family.LEGACY_ACCENT_CUSTOM;
        return new Entry(o.name, fam, on, on ? o.custom | 0xFF000000 : 0, 0, 1);
    }

    /** v3 vorhanden (auch leer) -> neues Format; sonst die Alteintraege umgerechnet (Altschluessel bleibt unberuehrt). */
    static List<Entry> load(String v3, String legacy) {
        if (v3 != null) return parse(v3);
        List<Entry> l = new ArrayList<>();
        for (Legacy o : parseLegacy(legacy)) l.add(convert(o));
        return l;
    }

    // ------------------------------------------------------------------ Renderer
    /** Zeilen fuer den nativen Renderer (setLines 2): Name U+001F Familie (0..2) U+001F Farbe aktiv (0|1) U+001F Farbe (int ARGB). */
    static String[] lines(List<Entry> l) {
        String[] o = new String[l.size()];
        for (int i = 0; i < o.length; i++) {
            Entry e = l.get(i);
            o[i] = clean(e.name) + '\u001f' + (Family.valid(e.fam) ? e.fam : Family.APEX) + '\u001f' + (e.colorOn ? 1 : 0) + '\u001f' + e.color;
        }
        return o;
    }

    /**
     * v2.11 (Gegencheck 10): Listenrevision = die an den Renderer gesendeten Zeilen, mit '\n' verbunden. Der Renderer
     * schickt sie bei Loeschen/Umbenennen unveraendert zurueck; stimmt sie nicht mehr (Eintrag schon entfernt, Liste
     * umsortiert oder umbenannt), wird der Befehl ignoriert. So kann ein doppelter Befehl nie den naechsten Eintrag treffen.
     */
    static String rev(List<Entry> l) { return String.join("\n", lines(l)); }

    /** Loescht Zeile idx nur, wenn die Liste noch genau der Revision rev entspricht. @return true = geloescht. */
    static boolean delete(List<Entry> l, int idx, String rev) {
        if (idx < 0 || idx >= l.size() || rev == null || !rev.equals(rev(l))) return false;
        l.remove(idx);
        return true;
    }

    /** Benennt Zeile idx um, wenn sie noch den Namen old traegt; Revision des Eintrags +1. @return true = geaendert. */
    static boolean rename(List<Entry> l, int idx, String old, String name) {
        String n = clean(name);
        if (n.isEmpty() || idx < 0 || idx >= l.size() || !l.get(idx).name.equals(old)) return false;
        Entry e = l.get(idx);
        e.name = n; e.rev++;
        return true;
    }

    /** Speichern erst nach positiver Namensbestaetigung: haengt e mit Namen an, wenn Platz ist und der Name nicht leer ist. */
    static boolean addNamed(List<Entry> l, Entry e, String name) {
        String n = clean(name);
        if (n.isEmpty() || l.size() >= MAX) return false;
        l.add(new Entry(n, Family.valid(e.fam) ? e.fam : Family.APEX, e.colorOn, e.color, e.surface, Math.max(1, e.rev)));
        return true;
    }

    /** Erster freier Vorschlag "Design N". */
    static String nextName(List<Entry> l) {
        for (int n = l.size() + 1; ; n++) {
            String c = "Design " + n;
            boolean used = false;
            for (Entry e : l) if (e.name.equalsIgnoreCase(c)) { used = true; break; }
            if (!used) return c;
        }
    }

    // ------------------------------------------------------------------ umbenannte Altvorlagen (style_names)
    static String[] parseNames(String s) {
        String[] o = new String[5];
        String[] f = s == null ? new String[0] : s.split("\n", -1);
        for (int i = 0; i < 5; i++) o[i] = i < f.length ? clean(f[i]) : "";
        return o;
    }
    static String encodeNames(String[] n) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < 5; i++) { if (i > 0) b.append('\n'); b.append(i < n.length ? clean(n[i]) : ""); }
        return b.toString();
    }
    static String styleName(String[] names, int i) {
        i = Math.max(0, Math.min(4, i));
        return names != null && i < names.length && names[i] != null && !names[i].isEmpty() ? names[i] : ORIGINAL[i];
    }

    static int sanitize(int v) { return v >= 1 && v <= 4 ? v : 0; }   // wie CockpitStyle.sanitize
    static int clampAccent(int v) { return v < 0 || v > 7 ? 0 : v; }
    static int clampSurface(int v) { return v < 0 || v > 3 ? 0 : v; }
}
