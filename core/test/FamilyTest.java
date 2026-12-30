package local.k706.guard;

import android.content.SharedPreferences;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/**
 * Host-JVM: v2.15 Familien Apex/Maxim/Nitro (Astra Rev. 3, Abschnitt 1 und 7 "Auswahl und Migration").
 * Alle 25 alten Tag/Nacht-Paare x drei Helligkeitsmodi, Neuinstallation, defekte Werte, eigener Akzent gegen
 * Standardwert, Wiederholung der Migration, unberuehrte Warn-/Logo-/Flow-/Garage-Schluessel, Paletten und Tankmasken.
 */
public final class FamilyTest {
    private static int n;
    private static void t(boolean ok, String what) { ++n; if (!ok) throw new AssertionError(what); }

    /** Speicher wie Android: falscher Typ -> ClassCastException; commit schreibt atomar (oder gar nicht). */
    static final class Mem implements SharedPreferences {
        final Map<String, Object> m = new HashMap<>();
        int commits; boolean failCommit;
        @Override public Map<String, ?> getAll() { return new HashMap<>(m); }
        private Object get(String k) { return m.get(k); }
        @Override public String getString(String k, String d) { Object v = get(k); return v == null ? d : (String) v; }
        @SuppressWarnings("unchecked")
        @Override public Set<String> getStringSet(String k, Set<String> d) { Object v = get(k); return v == null ? d : (Set<String>) v; }
        @Override public int getInt(String k, int d) { Object v = get(k); return v == null ? d : (Integer) v; }
        @Override public long getLong(String k, long d) { Object v = get(k); return v == null ? d : (Long) v; }
        @Override public float getFloat(String k, float d) { Object v = get(k); return v == null ? d : (Float) v; }
        @Override public boolean getBoolean(String k, boolean d) { Object v = get(k); return v == null ? d : (Boolean) v; }
        @Override public boolean contains(String k) { return m.containsKey(k); }
        @Override public void registerOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener l) {}
        @Override public void unregisterOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener l) {}
        @Override public Editor edit() {
            return new Editor() {
                final Map<String, Object> put = new HashMap<>(); final Set<String> del = new HashSet<>(); boolean clear;
                public Editor putString(String k, String v) { put.put(k, v); return this; }
                public Editor putStringSet(String k, Set<String> v) { put.put(k, v); return this; }
                public Editor putInt(String k, int v) { put.put(k, v); return this; }
                public Editor putLong(String k, long v) { put.put(k, v); return this; }
                public Editor putFloat(String k, float v) { put.put(k, v); return this; }
                public Editor putBoolean(String k, boolean v) { put.put(k, v); return this; }
                public Editor remove(String k) { del.add(k); return this; }
                public Editor clear() { clear = true; return this; }
                public boolean commit() {
                    if (failCommit) return false;
                    if (clear) m.clear();
                    for (String k : del) m.remove(k);
                    m.putAll(put); commits++;
                    return true;
                }
                public void apply() { commit(); }
            };
        }
    }

    /** Schluessel, die eine Designaktion nie veraendern darf (Abschnitt 1, Migration 4). */
    static final String[] KEEP = {"limit_sign", "over_style", "over_tol", "over_color", "oem_logo", "flow", "flow_calm", "garage", "garage_seen"};

    private static Mem legacy(int day, int night, Integer theme) {
        Mem p = new Mem();
        p.m.put("cockpit_day", day); p.m.put("cockpit_night", night);
        if (theme != null) p.m.put("theme", theme);
        p.m.put("limit_sign", 1); p.m.put("over_style", 1); p.m.put("over_tol", 3); p.m.put("over_color", 2);
        p.m.put("oem_logo", false); p.m.put("flow", 2); p.m.put("flow_calm", 1); p.m.put("garage", 0x1F); p.m.put("garage_seen", 3);
        return p;
    }

    private static int expected(int d, int nt) {
        if (d == 4 || nt == 4) return Family.MAXIM;
        if (d == 1 || d == 2 || nt == 1 || nt == 2) return Family.NITRO;
        return Family.APEX;
    }

    public static void main(String[] a) {
        // ---- Namen, Schluessel, Parser
        t(Family.id(Family.APEX).equals("apex") && Family.id(Family.MAXIM).equals("maxim") && Family.id(Family.NITRO).equals("nitro"), "ids");
        t(Family.name(0).equals("Apex") && Family.name(1).equals("Maxim") && Family.name(2).equals("Nitro"), "namen");
        t(Family.colorKey(Family.NITRO).equals("fam_color_nitro") && Family.colorOnKey(Family.APEX).equals("fam_color_on_apex"), "farbschluessel");
        t(Family.name(0).equals("Violett-Neon") && Family.name(1).equals("Vektor") && Family.name(2).equals("Flutlicht"), "P3.2 slot migration");
        t(Family.parse("vektor")==1 && Family.parse("peilstation")==1 && Family.parse("violett")==0 && Family.parse("flutlicht")==2, "P3.2 aliases");
        t(Family.parse("apex") == 0 && Family.parse("maxim") == 1 && Family.parse("nitro") == 2, "parse");
        t(Family.parse(null) == -1 && Family.parse("") == -1 && Family.parse("Apex") == -1 && Family.parse("eigen") == -1 && Family.parse("4") == -1 && Family.parse(" nitro") == -1, "parse ungueltig");
        t(Family.KEY.equals("cockpit_family_v1") && Family.MIGRATED.equals("cockpit_family_migrated_v1") && Family.BACKUP.equals("cockpit_legacy_backup_v1"), "keys");

        // ---- Regel fuer alle 25 Paare + ungueltige IDs (wie Altparser -> 0 Eigen)
        for (int d = 0; d <= 4; d++) for (int nt = 0; nt <= 4; nt++)
            t(Family.fromLegacy(d, nt) == expected(d, nt), "fromLegacy " + d + "/" + nt);
        t(Family.fromLegacy(4, 2) == Family.MAXIM && Family.fromLegacy(2, 4) == Family.MAXIM, "Maxim hat Vorrang");
        t(Family.fromLegacy(3, 1) == Family.NITRO && Family.fromLegacy(0, 2) == Family.NITRO, "Clubsport/Amethyst -> Nitro");
        t(Family.fromLegacy(3, 0) == Family.APEX && Family.fromLegacy(0, 3) == Family.APEX, "Eigen/Porzellan -> Apex");
        t(Family.fromLegacy(-1, 5) == Family.APEX && Family.fromLegacy(99, 99) == Family.APEX && Family.fromLegacy(5, 4) == Family.MAXIM && Family.fromLegacy(Integer.MIN_VALUE, 1) == Family.NITRO, "ungueltig -> 0");

        // ---- 25 Paare x drei Helligkeitsmodi (und Systemnacht an/aus): Familie unabhaengig vom Modus, theme unberuehrt
        for (int d = 0; d <= 4; d++) for (int nt = 0; nt <= 4; nt++) for (int th = 0; th <= 2; th++) {
            Mem p = legacy(d, nt, th);
            Map<String, Object> before = new HashMap<>(p.m);
            int f = Family.get(p);
            String w = d + "/" + nt + " theme " + th;
            t(f == expected(d, nt), "migration " + w);
            t(p.getString(Family.KEY, null).equals(Family.id(f)) && p.getBoolean(Family.MIGRATED, false), "marker+wahl " + w);
            t(p.commits == 1, "ein einziger commit " + w);
            for (Map.Entry<String, Object> e : before.entrySet()) t(e.getValue().equals(p.m.get(e.getKey())), "altschluessel unveraendert " + e.getKey() + " " + w);
            t(p.getInt("theme", -1) == th, "theme bleibt " + w);
            for (boolean sys : new boolean[]{false, true}) {
                boolean night = Family.night(p, sys);
                t(night == (th == 2 || (th == 0 && sys)), "helligkeit " + w + " sys " + sys);
                t(Family.palette(p, f, night)[Family.R_BG] == Family.palette(f, night)[Family.R_BG], "palette " + w);
            }
            // Hell/Dunkel-Wechsel: keine Rueckuebersetzung, gleiche Familie, keine Schreibvorgaenge
            for (int th2 = 0; th2 <= 2; th2++) { p.m.put("theme", th2); t(Family.get(p) == f, "modus " + th2 + " aendert Familie nicht " + w); }
            t(p.commits == 1, "lesen schreibt nie " + w);
            // zweite Migration (Marker und Wahl entfernt) ergibt dasselbe
            String bk = p.getString(Family.BACKUP, null);
            p.m.remove(Family.MIGRATED); p.m.remove(Family.KEY);
            t(Family.get(p) == f && p.getString(Family.BACKUP, null).equals(bk), "zweite migration gleich " + w);
        }

        // ---- Neuinstallation: Apex, theme fehlt (Auto), flow fehlt (Dezent), keine Farbe
        {
            Mem p = new Mem();
            t(Family.get(p) == Family.APEX, "neu: Apex");
            t(!p.contains("theme") && !p.contains("flow") && !p.contains(Family.colorKey(Family.APEX)) && !p.contains(Family.colorOnKey(Family.APEX)), "neu: theme/flow/Farbe fehlen");
            t(p.getBoolean(Family.MIGRATED, false) && "apex".equals(p.getString(Family.KEY, null)) && "v1".equals(p.getString(Family.BACKUP, null)), "neu: Marker, leere Sicherung");
            t(Family.night(p, true) && !Family.night(p, false), "neu: Auto folgt systemNight");
            t(Family.get(p) == Family.APEX && p.commits == 1, "neu: idempotent");
        }

        // ---- defekte Werte
        {
            int[][] bad = {{-1, -1}, {5, 5}, {99, 0}, {0, 99}, {-1, 5}};
            for (int[] b : bad) {
                Mem p = legacy(b[0], b[1], null);
                t(Family.get(p) == Family.APEX, "defekt " + b[0] + "/" + b[1] + " -> Apex");
                t(p.getInt("cockpit_day", 0) == b[0] && p.getInt("cockpit_night", 0) == b[1], "defekte Altwerte unveraendert");
            }
            Mem p = legacy(0, 0, null);
            p.m.put("cockpit_day", "4"); p.m.put("cockpit_night", 4.0f);                  // falscher Typ
            t(Family.get(p) == Family.APEX && "4".equals(p.m.get("cockpit_day")), "falscher Typ -> Eigen -> Apex, unveraendert");
            p = legacy(0, 0, null);
            p.m.put("cockpit_day", true); p.m.put("cockpit_night", 4);
            t(Family.get(p) == Family.MAXIM, "falscher Typ in einem Slot, Maxim im anderen");
            // defekte neue Auswahl nach dem Marker -> Apex, ohne zu schreiben
            p = new Mem(); p.m.put(Family.MIGRATED, true); p.m.put(Family.KEY, "porzellan");
            t(Family.get(p) == Family.APEX && p.commits == 0 && "porzellan".equals(p.m.get(Family.KEY)), "defekte Auswahl -> Apex");
            p = new Mem(); p.m.put(Family.MIGRATED, true); p.m.put(Family.KEY, 2);
            t(Family.get(p) == Family.APEX && p.commits == 0, "Auswahl falscher Typ -> Apex");
            // falscher Typ des Markers: Migration wird ausgefuehrt
            p = legacy(2, 2, 1); p.m.put(Family.MIGRATED, "ja");
            t(Family.get(p) == Family.NITRO && p.getBoolean(Family.MIGRATED, false), "Marker falscher Typ");
            // ausdrueckliche Wahl ohne Marker bleibt erhalten
            p = legacy(4, 4, 2); p.m.put(Family.KEY, "apex");
            t(Family.get(p) == Family.APEX && p.getBoolean(Family.MIGRATED, false), "Wahl vor dem Marker bleibt");
            // ungueltige theme-Werte: Auto
            p = legacy(0, 0, 7);
            t(Family.night(p, true) && !Family.night(p, false), "theme 7 -> Auto");
            p.m.put("theme", "2");
            t(Family.night(p, true) && !Family.night(p, false), "theme falscher Typ -> Auto");
        }

        // ---- eigener Akzent: nur wirklich gesetzt (accent == 7 und accent_custom vorhanden) und nur bei Apex
        {
            Mem p = legacy(0, 3, 0); p.m.put("accent", 7); p.m.put("accent_custom", 0x00FF8800);
            t(Family.get(p) == Family.APEX, "eigen: Apex");
            t(p.getBoolean(Family.colorOnKey(Family.APEX), false) && p.getInt(Family.colorKey(Family.APEX), 0) == 0xFFFF8800, "eigen: Akzent uebernommen (deckend)");
            t(Family.colorOn(p, Family.APEX) && Family.color(p, Family.APEX) == 0xFFFF8800, "eigen: lesbar");
            t(p.getInt("accent", 0) == 7 && p.getInt("accent_custom", 0) == 0x00FF8800, "eigen: Altwerte bleiben");
            int[] pal = Family.palette(p, Family.APEX, true);
            t(pal[Family.R_A] != Family.palette(Family.APEX, true)[Family.R_A], "eigen: Palette nutzt Override");
            // zweite Migration: gleiche Farbe, keine doppelte Uebernahme
            p.m.remove(Family.MIGRATED); p.m.remove(Family.KEY);
            p.m.put(Family.colorKey(Family.APEX), 0xFF123456);               // inzwischen vom Nutzer geaendert
            t(Family.get(p) == Family.APEX && p.getInt(Family.colorKey(Family.APEX), 0) == 0xFF123456, "eigen: vorhandener Override bleibt");

            p = legacy(0, 0, 0); p.m.put("accent", 7);                       // nur Auswahl, kein Farbwert -> Standard
            t(Family.get(p) == Family.APEX && !p.contains(Family.colorKey(Family.APEX)) && !Family.colorOn(p, Family.APEX), "bloßer Standardwert ignoriert");
            p = legacy(0, 0, 0); p.m.put("accent", 2); p.m.put("accent_custom", 0xFF00FF00);
            t(Family.get(p) == Family.APEX && !p.contains(Family.colorKey(Family.APEX)), "anderer Akzent: kein Override");
            p = legacy(0, 0, 0); p.m.put("accent", 7); p.m.put("accent_custom", "rot");
            t(Family.get(p) == Family.APEX && !p.contains(Family.colorKey(Family.APEX)), "accent_custom falscher Typ: kein Override");
            p = legacy(0, 4, 0); p.m.put("accent", 7); p.m.put("accent_custom", 0xFF00FF00);
            t(Family.get(p) == Family.MAXIM && !p.contains(Family.colorKey(Family.MAXIM)) && !p.contains(Family.colorKey(Family.APEX)), "Maxim: kein Override");
            p = legacy(2, 0, 0); p.m.put("accent", 7); p.m.put("accent_custom", 0xFF00FF00);
            t(Family.get(p) == Family.NITRO && !p.contains(Family.colorKey(Family.NITRO)), "Nitro: kein Override");
            // Aktivbit ohne Farbwert bzw. Farbwert ohne Aktivbit
            p = new Mem(); p.m.put(Family.colorOnKey(Family.NITRO), true);
            t(!Family.colorOn(p, Family.NITRO), "Aktivbit ohne Farbe = aus");
            p.m.put(Family.colorOnKey(Family.NITRO), false); p.m.put(Family.colorKey(Family.NITRO), 0xFF00FF00);
            t(!Family.colorOn(p, Family.NITRO) && Family.palette(p, Family.NITRO, true)[Family.R_A] == 0xFF52F6FF, "Farbe ohne Aktivbit = Originalfarben");
        }

        // ---- Sicherung der Altschluessel
        {
            Mem p = legacy(1, 4, 2); p.m.put("accent", 7); p.m.put("accent_custom", -16711936);
            p.m.put("my_designs", "A\t1\t2\t0\t0\t0\nB\t3\t4\t0\t0\t0"); p.m.put("style_names", "\nRot");
            Family.get(p);
            String b = p.getString(Family.BACKUP, "");
            t(b.startsWith("v1\n") && b.contains("cockpit_day\ti\t1") && b.contains("cockpit_night\ti\t4") && b.contains("theme\ti\t2")
                    && b.contains("accent_custom\ti\t-16711936") && b.contains("my_designs\ts\tA\\t1\\t2\\t0\\t0\\t0\\nB") && b.contains("style_names\ts\t\\nRot"), "sicherung: " + b);
            t(!b.contains("limit_sign") && !b.contains("garage"), "sicherung nur Altschluessel");
            String b0 = b;
            p.m.remove(Family.MIGRATED); p.m.put("cockpit_day", 0);
            Family.get(p);
            t(p.getString(Family.BACKUP, "").equals(b0), "erste Sicherung bleibt");
        }

        // ---- Abbruch vor dem Speichern bleibt wiederholbar
        {
            Mem p = legacy(2, 3, 0); p.failCommit = true;
            t(Family.get(p) == Family.NITRO && !p.contains(Family.MIGRATED) && !p.contains(Family.KEY) && !p.contains(Family.BACKUP), "fehlgeschlagener commit: nichts geschrieben");
            p.failCommit = false;
            t(Family.get(p) == Family.NITRO && p.getBoolean(Family.MIGRATED, false) && p.commits == 1, "wiederholt: geschrieben");
        }

        // ---- Designaktion (Auswahl) beruehrt keine Warn-/Logo-/Flow-/Garage-Schluessel
        {
            Mem p = legacy(0, 0, 0);
            Family.get(p);
            SharedPreferences.Editor e = p.edit(); Family.put(e, Family.NITRO); e.commit();
            t(Family.get(p) == Family.NITRO, "Auswahl Nitro");
            Mem ref = legacy(0, 0, 0);
            for (String k : KEEP) t(ref.m.get(k).equals(p.m.get(k)), "unberuehrt " + k);
        }

        // ---- Paletten exakt nach Tabelle (Stichproben je Spalte) und Override
        {
            t(Family.palette(Family.APEX, true).length == Family.ROLES, "15 Rollen");
            t(Family.palette(Family.APEX, true)[Family.R_BG] == 0xFF060A0E && Family.palette(Family.APEX, false)[Family.R_TRAIL] == 0xFF176533, "Apex");
            t(Family.palette(Family.MAXIM, true)[Family.R_SKY] == 0xFF4D1821 && Family.palette(Family.MAXIM, false)[Family.R_INK] == 0xFF430E26, "Maxim");
            t(Family.palette(Family.NITRO, true)[Family.R_A] == 0xFF52F6FF && Family.palette(Family.NITRO, false)[Family.R_KEY] == 0xFF0A0C35, "Nitro");
            t(Family.palette(Family.NITRO, false)[Family.R_DANGER] == 0xFFB60936 && Family.palette(Family.MAXIM, true)[Family.R_CAUTION] == 0xFFFFB65C, "Warnrollen");
            int[] x = Family.palette(Family.APEX, true); x[0] = 0;
            t(Family.palette(Family.APEX, true)[0] == 0xFF060A0E, "Kopie, Tabelle unveraendert");
            for (int f = 0; f < 3; f++) for (boolean night : new boolean[]{true, false}) {
                int[] base = Family.palette(f, night);
                int[] o = Family.palette(f, night, true, night ? 0xFF101010 : 0xFFF0F0F0);   // kaum sichtbarer Akzent
                t(Family.ratio(o[Family.R_A], base[Family.R_BG]) >= 3.0 || o[Family.R_A] == base[Family.R_INK], "Override Kontrast " + f + night);
                for (int r = 0; r < Family.ROLES; r++) if (r != Family.R_A && r != Family.R_B) t(o[r] == base[r], "Override nur a/b " + f + " " + r);
                t(Arrays.equals(Family.palette(f, night, false, 0xFF00FF00), base), "Override aus");
            }
            int[] o = Family.palette(Family.MAXIM, true, true, 0xFFFFFFFF);
            t(o[Family.R_A] == 0xFFFFFFFF && o[Family.R_B] == Family.mix(0xFFFFFFFF, 0xFFC20A45, 0.25f), "b zu 25 % gemischt");
        }

        // ---- Tankmasken: waagerechte Oberflaeche mit Volumenerhalt (Restfehler < 0,1 Prozentpunkte)
        {
            for (int f = 0; f < 3; f++) {
                float[] m = Family.MASK[f];
                t(Family.tankLevel(f, 0) >= m[3] - 2 && Family.tankLevel(f, 1) <= 2, "Endzustaende " + f);
                for (float k : new float[]{0.10f, 0.25f, 0.5f, 0.75f, 0.90f}) {
                    float c = Family.tankLevel(f, k);
                    t(Math.abs(Family.volumeAt(f, c) - k) < 0.001f, "Volumen " + f + " " + k);
                }
            }
            t(Math.abs(Family.tankLevel(Family.APEX, 0.5f) - 79f) < 0.6f, "Apex halb = Mitte");
            t(Math.abs(Family.tankLevel(Family.MAXIM, 0.5f) - 47f) < 0.6f, "Maxim halb = Mitte (Parallelogramm)");
            float[] tb = new float[2];
            Family.column(Family.NITRO, 0, tb); t(tb[0] < 12 && tb[1] == 85, "Nitro links: Fase oben");
            Family.column(Family.NITRO, 47, tb); t(tb[0] == 0 && tb[1] < 85, "Nitro rechts: Fase unten");
            t(Family.span(Family.APEX, 79, tb) && Math.abs(tb[0]) < 0.01f && Math.abs(tb[1] - 158) < 0.01f && !Family.span(Family.APEX, -1, tb), "Apex span");
            t(Family.span(Family.MAXIM, 47, tb) && Math.abs(tb[0] - 13.5f) < 0.01f && Math.abs(tb[1] - 232.5f) < 0.01f, "Maxim span");
            t(Family.span(Family.NITRO, 80, tb) && tb[0] == 0 && tb[1] < 216 && !Family.span(Family.NITRO, 90, tb), "Nitro span");
        }
        System.out.println("FamilyTest OK: " + n + " Pruefungen");
    }

    private static final class Arrays { static boolean equals(int[] a, int[] b) { return java.util.Arrays.equals(a, b); } }
}
