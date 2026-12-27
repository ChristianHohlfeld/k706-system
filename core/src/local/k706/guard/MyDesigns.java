package local.k706.guard;

import java.util.ArrayList;
import java.util.List;

/**
 * v2.9 "Meine Designs": eigene Designs speichern, umbenennen, loeschen; Vorlagen umbenennen.
 * Ein eigenes Design ist das Tag/Nacht-Paar samt Farben der Eigen-Palette (Akzent, Flaeche, eigene Farbe).
 * Ablage in den Prefs "k706" (Geraeteschutz-Speicher wie alle Einstellungen), nie im Repository:
 *   my_designs  = Datensaetze je Zeile, Felder durch TAB getrennt: Name, Tag, Nacht, Akzent, Flaeche, Eigene Farbe
 *   style_names = fuenf Zeilen, leer = Originalname der Vorlage
 * Reine Logik (Kodierung, Namen), ohne Android testbar; Prefs und Dialoge in {@link MyDesignsUi}.
 */
final class MyDesigns {
    static final String KEY = "my_designs", NAMES_KEY = "style_names";
    static final int MAX = 6, NAME_MAX = 24;
    static final int SAVE = 1, RENAME = 2, DELETE = 3, RENAME_PRESET = 4;   // wie native DESIGN_* (CMD_DESIGN arg = Aktion * 1000 + Index)
    /** Originalnamen der Vorlagen (Cockpit.NAMES verweist hierher). */
    static final String[] ORIGINAL = {"Eigen", "Amethyst", "Clubsport", "Porzellan", "Maxim"};
    private MyDesigns() {}

    static final class Entry {
        String name; int day, night, accent, surface, custom;
        Entry(String name, int day, int night, int accent, int surface, int custom) {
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

    static List<Entry> parse(String s) {
        List<Entry> l = new ArrayList<>();
        if (s == null || s.isEmpty()) return l;
        for (String line : s.split("\n")) {
            String[] f = line.split("\t", -1);
            if (f.length < 6 || l.size() >= MAX) continue;
            try {
                String n = clean(f[0]);
                if (n.isEmpty()) continue;
                l.add(new Entry(n, sanitize(Integer.parseInt(f[1])), sanitize(Integer.parseInt(f[2])),
                        clampAccent(Integer.parseInt(f[3])), clampSurface(Integer.parseInt(f[4])), (int) Long.parseLong(f[5])));
            } catch (NumberFormatException ignored) {}
        }
        return l;
    }

    static String encode(List<Entry> l) {
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < l.size() && i < MAX; i++) {
            Entry e = l.get(i);
            if (b.length() > 0) b.append('\n');
            b.append(clean(e.name)).append('\t').append(e.day).append('\t').append(e.night).append('\t')
             .append(e.accent).append('\t').append(e.surface).append('\t').append(e.custom);
        }
        return b.toString();
    }

    /** Zeilen fuer den nativen Renderer (setLines 2): Felder durch U+001F getrennt. */
    static String[] lines(List<Entry> l) {
        String[] o = new String[l.size()];
        for (int i = 0; i < o.length; i++) {
            Entry e = l.get(i);
            o[i] = clean(e.name) + '\u001f' + e.day + '\u001f' + e.night + '\u001f' + e.accent + '\u001f' + e.surface + '\u001f' + e.custom;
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

    /** Speichern erst nach positiver Namensbestaetigung: haengt e mit Namen an, wenn Platz ist und der Name nicht leer ist. */
    static boolean addNamed(List<Entry> l, Entry e, String name) {
        String n = clean(name);
        if (n.isEmpty() || l.size() >= MAX) return false;
        l.add(new Entry(n, e.day, e.night, e.accent, e.surface, e.custom));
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
