package local.k706.guard;

import android.content.SharedPreferences;

/**
 * v2.15 (Astra Rev. 3, Abschnitt 1): genau drei Design-Familien Apex, Maxim und Nitro. Jede Familie kennt Hell und
 * Dunkel; die Helligkeit kommt wie bisher aus "theme" (0 Auto = systemNight, 1 Hell, 2 Dunkel) und ist kein Design.
 *
 * Persistenz: "cockpit_family_v1" = "apex" | "maxim" | "nitro", je Familie ein optionaler Farbwert
 * "fam_color_<id>" (int ARGB) mit separatem Aktivbit "fam_color_on_<id>". Die alten Slots cockpit_day/cockpit_night
 * (IDs 0 Eigen, 1 Amethyst, 2 Clubsport, 3 Porzellan, 4 Maxim) werden nie umnummeriert, nie geloescht und nie direkt
 * als Index der drei Familien benutzt – sie werden genau einmal (Marker) in eine Familie uebersetzt.
 *
 * Reine Logik oben (ohne Android, Hosttest FamilyTest); nur der klar abgetrennte Prefs-Teil unten braucht
 * SharedPreferences.
 */
final class Family {
    static final int APEX = 0, MAXIM = 1, NITRO = 2, COUNT = 3;
    static final String KEY = "cockpit_family_v1";              // String "apex" | "maxim" | "nitro"
    static final String MIGRATED = "cockpit_family_migrated_v1"; // boolean Marker
    static final String BACKUP = "cockpit_legacy_backup_v1";     // Abbild der Altschluessel vor der Migration
    static final String THEME_KEY = "theme";

    private static final String[] ID = {"apex", "maxim", "nitro"};
    private static final String[] NAME = {"Violett-Neon", "Vektor", "Flutlicht"};
    /** Einzeilige Signatur der Vorschaukarten (Abschnitt 1). */
    static final String[] SIGNATURE = {"Violett und Neon", "Grüne Linien", "Klar im Flutlicht"};

    /** Alte Eigen-Akzentauswahl "Eigene" (DashView v2.5.7, accent == 7) und ihr Farbwert. */
    static final int LEGACY_ACCENT_CUSTOM = 7;
    static final String LEGACY_ACCENT = "accent", LEGACY_CUSTOM = "accent_custom";
    /** Altschluessel, die vor der Migration unveraendert gesichert werden (Slots, Eigen-Farben, Paare, Schema). */
    static final String[] LEGACY_KEYS = {CockpitStyle.DAY_KEY, CockpitStyle.NIGHT_KEY, LEGACY_ACCENT, "surface", LEGACY_CUSTOM,
            THEME_KEY, "my_designs", "style_names"};

    private Family() {}

    static boolean valid(int fam) { return fam >= 0 && fam < COUNT; }
    private static int safe(int fam) { return valid(fam) ? fam : APEX; }

    static String colorKey(int fam) { return "fam_color_" + ID[safe(fam)]; }
    static String colorOnKey(int fam) { return "fam_color_on_" + ID[safe(fam)]; }
    static String name(int fam) { return NAME[safe(fam)]; }
    static String id(int fam) { return ID[safe(fam)]; }

    /** Strikter Leser des neuen Formats: nur exakt "apex", "maxim", "nitro"; sonst -1. */
    static int parse(String s) {
        if (s == null) return -1;
        if ("violett".equals(s)) return APEX;
        if ("vektor".equals(s) || "peilstation".equals(s)) return MAXIM;
        if ("flutlicht".equals(s)) return NITRO;
        for (int i = 0; i < COUNT; i++) if (ID[i].equals(s)) return i;
        return -1;
    }

    /**
     * Migrationsregel (Abschnitt 1, Migration 2) fuer ein altes Tag/Nacht-Paar. Ungueltige IDs gelten wie im Altparser
     * als 0 Eigen. Maxim in einem der Slots hat Vorrang, danach Clubsport oder Amethyst -> Nitro, sonst Apex.
     */
    static int fromLegacy(int day, int night) {
        day = CockpitStyle.sanitize(day);
        night = CockpitStyle.sanitize(night);
        if (day == CockpitStyle.MAXIM || night == CockpitStyle.MAXIM) return MAXIM;
        if (day == CockpitStyle.CLUBSPORT || night == CockpitStyle.CLUBSPORT || day == CockpitStyle.AMETHYST || night == CockpitStyle.AMETHYST) return NITRO;
        return APEX;
    }

    // ------------------------------------------------------------------ Paletten (Abschnitt 2, K706-Tokens.json)
    /** Rollen in der Reihenfolge der Spezifikationstabelle. */
    static final int R_BG = 0, R_PANEL = 1, R_PRESS = 2, R_EDGE = 3, R_INK = 4, R_SUB = 5, R_A = 6, R_B = 7, R_TIP = 8,
            R_RAIL = 9, R_KEY = 10, R_SKY = 11, R_CAUTION = 12, R_DANGER = 13, R_TRAIL = 14, ROLES = 15;
    /** Zeilen Violett-Neon D, H, Vektor D, H, Flutlicht D, H (2.22.3: Farben aus Astra P3.2, wie das Cockpit). */
    private static final int[][] PAL = {
            {0xFF1C1049, 0xFF3B2D84, 0xFF5143A1, 0xFF7F6FD0, 0xFFFFFFFF, 0xFFD9D1FF, 0xFF6BF9FF, 0xFF9A66FF, 0xFFFFD43A, 0xFF4A3C96, 0xFF100B33, 0xFF2A1A6B, 0xFFFFCE69, 0xFFFF9AA8, 0xFFFFD43A},
            {0xFFEDE8FF, 0xFFFCFBFF, 0xFFDED1FF, 0xFFA899DC, 0xFF211344, 0xFF51447E, 0xFF511DA7, 0xFF7A3FE0, 0xFFFFD43A, 0xFFC9BEEB, 0xFF20134A, 0xFFDED1FF, 0xFF8A4300, 0xFFB60936, 0xFF511DA7},
            {0xFF081813, 0xFF102920, 0xFF1A3B2E, 0xFF2D5444, 0xFFEFFBF3, 0xFFB6D7C6, 0xFF66FFAD, 0xFF2FB877, 0xFF66FFAD, 0xFF26634C, 0xFF051811, 0xFF0C211A, 0xFFF6B955, 0xFFFF7479, 0xFF69FFAF},
            {0xFFF4F9F5, 0xFFE2EFE7, 0xFFC9DFD2, 0xFF9EBCAE, 0xFF102D24, 0xFF254D3C, 0xFF00673B, 0xFF2E8B5E, 0xFF00673B, 0xFFB4CDBF, 0xFF051811, 0xFFFAFDFB, 0xFF8A4600, 0xFFBD153A, 0xFF006336},
            {0xFF051328, 0xFF0E263F, 0xFF18395A, 0xFF2B5270, 0xFFF9FCFF, 0xFFC4D6E8, 0xFF60EDFF, 0xFFF74151, 0xFF60EDFF, 0xFF22425F, 0xFF041128, 0xFF081A30, 0xFFFFC063, 0xFFFF7C85, 0xFFFF4659},
            {0xFFECF4FB, 0xFFD8E5F0, 0xFFBFD2E3, 0xFF94ADBF, 0xFF081D36, 0xFF3A536D, 0xFF00627B, 0xFFBA1638, 0xFF00627B, 0xFFB7C9D8, 0xFF0D2034, 0xFFF7FBFF, 0xFF8A4600, 0xFFB00F31, 0xFFDE1533}};

    /** 15 Rollen bg panel press edge ink sub a b tip rail key sky caution danger trail (Kopie). */
    static int[] palette(int fam, boolean night) { return PAL[safe(fam) * 2 + (night ? 0 : 1)].clone(); }

    /**
     * Palette mit eigenem Akzent (Abschnitt 1, Farben): der Akzent ersetzt a, b wird zu 25 % mit ihm gemischt.
     * a wird in linearem sRGB aufgehellt (Dunkel) bzw. abgedunkelt (Hell), bis er auf bg und panel mindestens 3:1
     * erreicht (grafische Hinweise); ist das nicht erreichbar, ink. Alle anderen Rollen bleiben (Grund, Flaechen,
     * goldene Flaeche bei Violett-Neon, Warnfarben).
     */
    static int[] palette(int fam, boolean night, boolean colorOn, int color) {
        int[] p = palette(fam, night);
        if (!colorOn) return p;
        int a = contrast(color | 0xFF000000, p[R_BG], p[R_PANEL], 3.0, night, p[R_INK]);
        p[R_B] = mix(a, p[R_B], 0.25f);
        p[R_A] = a;
        return p;
    }

    static int contrast(int c, int bg1, int bg2, double min, boolean towardsWhite, int fallback) {
        int target = towardsWhite ? 0xFFFFFFFF : 0xFF000000;
        for (int i = 0; i <= 20; i++) {
            int x = i == 0 ? c : mixLinear(target, c, i / 20f);
            if (ratio(x, bg1) >= min && ratio(x, bg2) >= min) return x;
        }
        return fallback;
    }

    /** WCAG-Kontrastverhaeltnis zweier Farben. */
    static double ratio(int x, int y) {
        double lx = lum(x), ly = lum(y);
        return (Math.max(lx, ly) + 0.05) / (Math.min(lx, ly) + 0.05);
    }
    static double lum(int c) {
        return 0.2126 * lin((c >> 16) & 255) + 0.7152 * lin((c >> 8) & 255) + 0.0722 * lin(c & 255);
    }
    private static double lin(int v) { double s = v / 255.0; return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4); }
    private static int enc(double l) {
        double s = l <= 0.0031308 ? l * 12.92 : 1.055 * Math.pow(l, 1 / 2.4) - 0.055;
        return (int) Math.round(Math.max(0, Math.min(1, s)) * 255);
    }
    /** Mischung in linearem sRGB, wa = Anteil von a. */
    static int mixLinear(int a, int b, float wa) {
        int r = enc(lin((a >> 16) & 255) * wa + lin((b >> 16) & 255) * (1 - wa));
        int g = enc(lin((a >> 8) & 255) * wa + lin((b >> 8) & 255) * (1 - wa));
        int bl = enc(lin(a & 255) * wa + lin(b & 255) * (1 - wa));
        return 0xFF000000 | r << 16 | g << 8 | bl;
    }
    /** Mischung in sRGB (gleichmaessige Verlaeufe wie die Vorlage), wa = Anteil von a. */
    static int mix(int a, int b, float wa) {
        int r = Math.round(((a >> 16) & 255) * wa + ((b >> 16) & 255) * (1 - wa));
        int g = Math.round(((a >> 8) & 255) * wa + ((b >> 8) & 255) * (1 - wa));
        int bl = Math.round((a & 255) * wa + (b & 255) * (1 - wa));
        return 0xFF000000 | r << 16 | g << 8 | bl;
    }

    // ------------------------------------------------------------------ Tankmasken (Abschnitt 4b)
    /** Ursprung und Groesse je Familie: x, y, W, H (logische Pixel). */
    static final float[][] MASK = {{1025, 217, 158, 158}, {828, 594, 246, 94}, {989, 405, 216, 85}};
    /** Lokale Polygone (Maxim, Nitro); Apex ist der Kreis (79,79) r79. */
    static final float[] MAXIM_MASK = {27, 0, 246, 0, 219, 94, 0, 94};
    static final float[] NITRO_MASK = {19, 0, 216, 0, 216, 68, 189, 85, 0, 85, 0, 12};
    static final int COLUMNS = 48;

    /** Oberer und unterer Rand der Maske in Spalte j (Spaltenmitte), lokal. out = {yTop, yBottom}. */
    static void column(int fam, int j, float[] out) {
        float[] m = MASK[safe(fam)];
        float x = (j + 0.5f) * m[2] / COLUMNS;
        if (safe(fam) == APEX) {
            float dx = x - 79f, dy = (float) Math.sqrt(Math.max(0f, 79f * 79f - dx * dx));
            out[0] = 79f - dy; out[1] = 79f + dy;
            return;
        }
        float[] p = safe(fam) == MAXIM ? MAXIM_MASK : NITRO_MASK;
        float lo = Float.MAX_VALUE, hi = -Float.MAX_VALUE;
        int n = p.length / 2;
        for (int i = 0; i < n; i++) {
            float x0 = p[2 * i], y0 = p[2 * i + 1], x1 = p[2 * ((i + 1) % n)], y1 = p[2 * ((i + 1) % n) + 1];
            if (x0 == x1) { if (x == x0) { lo = Math.min(lo, Math.min(y0, y1)); hi = Math.max(hi, Math.max(y0, y1)); } continue; }
            if (x < Math.min(x0, x1) || x > Math.max(x0, x1)) continue;
            float y = y0 + (y1 - y0) * (x - x0) / (x1 - x0);
            lo = Math.min(lo, y); hi = Math.max(hi, y);
        }
        if (lo > hi) { lo = 0; hi = 0; }
        out[0] = lo; out[1] = hi;
    }

    /**
     * Ruhige, waagerechte Oberflaeche (Canvas-Rueckfall, ohne Lage): lokale Hoehe c, bei der das Volumen der Maske
     * genau dem Anteil k entspricht (48 Spalten, Bisektion). k <= 0 -> Boden, k >= 1 -> Oberkante.
     */
    static float tankLevel(int fam, float k) {
        float[] m = MASK[safe(fam)];
        float[] top = new float[COLUMNS], bot = new float[COLUMNS], tb = new float[2];
        float full = 0, minTop = Float.MAX_VALUE, maxBot = -Float.MAX_VALUE;
        for (int j = 0; j < COLUMNS; j++) {
            column(fam, j, tb);
            top[j] = tb[0]; bot[j] = tb[1]; full += tb[1] - tb[0];
            minTop = Math.min(minTop, tb[0]); maxBot = Math.max(maxBot, tb[1]);
        }
        if (!(k > 0)) return maxBot;
        if (k >= 1) return minTop;
        float lo = -m[2], hi = m[3] + m[2];          // c klein = viel Fluessigkeit
        for (int it = 0; it < 32; it++) {
            float c = (lo + hi) / 2, v = 0;
            for (int j = 0; j < COLUMNS; j++) v += Math.max(0f, Math.min(bot[j] - c, bot[j] - top[j]));
            if (v / full > k) lo = c; else hi = c;
        }
        return (lo + hi) / 2;
    }

    /** Waagerechte Linie in lokaler Hoehe y innerhalb der Maske: out = {xLinks, xRechts}; false = ausserhalb. */
    static boolean span(int fam, float y, float[] out) {
        if (safe(fam) == APEX) {
            float dy = y - 79f;
            if (Math.abs(dy) >= 79f) return false;
            float dx = (float) Math.sqrt(79f * 79f - dy * dy);
            out[0] = 79f - dx; out[1] = 79f + dx;
            return true;
        }
        float[] p = safe(fam) == MAXIM ? MAXIM_MASK : NITRO_MASK;
        float lo = Float.MAX_VALUE, hi = -Float.MAX_VALUE;
        int n = p.length / 2;
        for (int i = 0; i < n; i++) {
            float x0 = p[2 * i], y0 = p[2 * i + 1], x1 = p[2 * ((i + 1) % n)], y1 = p[2 * ((i + 1) % n) + 1];
            if (y0 == y1 || y < Math.min(y0, y1) || y > Math.max(y0, y1)) continue;
            float x = x0 + (x1 - x0) * (y - y0) / (y1 - y0);
            lo = Math.min(lo, x); hi = Math.max(hi, x);
        }
        if (!(hi > lo)) return false;
        out[0] = lo; out[1] = hi;
        return true;
    }

    /** Volumenanteil bei waagerechter Oberflaeche c (Pruefhilfe). */
    static float volumeAt(int fam, float c) {
        float[] tb = new float[2];
        float v = 0, full = 0;
        for (int j = 0; j < COLUMNS; j++) {
            column(fam, j, tb);
            full += tb[1] - tb[0];
            v += Math.max(0f, Math.min(tb[1] - c, tb[1] - tb[0]));
        }
        return full <= 0 ? 0 : v / full;
    }

    // ================================================================== Prefs (SharedPreferences)
    /** Gespeicherte Alt-ID eines Slots; fehlend, ungueltig oder falscher Typ -> 0 Eigen. Schreibt nie. */
    static int legacySlot(SharedPreferences p, String key) {
        try { return CockpitStyle.sanitize(p.getInt(key, CockpitStyle.CUSTOM)); }
        catch (ClassCastException e) { return CockpitStyle.CUSTOM; }
    }

    private static String str(SharedPreferences p, String k) {
        try { return p.getString(k, null); } catch (ClassCastException e) { return null; }
    }
    private static boolean bool(SharedPreferences p, String k, boolean d) {
        try { return p.getBoolean(k, d); } catch (ClassCastException e) { return d; }
    }

    /** Aktivbit des Farboverrides der Familie (fehlender Farbwert = aus). */
    static boolean colorOn(SharedPreferences p, int fam) {
        if (!bool(p, colorOnKey(fam), false) || !p.contains(colorKey(fam))) return false;
        try { p.getInt(colorKey(fam), 0); return true; } catch (ClassCastException e) { return false; }
    }
    /** Gespeicherter Farbwert der Familie (auch wenn das Aktivbit aus ist), sonst 0. */
    static int color(SharedPreferences p, int fam) {
        try { return p.getInt(colorKey(fam), 0); } catch (ClassCastException e) { return 0; }
    }

    /** Helligkeitswahl "theme": 0 Auto (systemNight), 1 Hell, 2 Dunkel; falscher Typ = Auto. */
    static int theme(SharedPreferences p) {
        try { return p.getInt(THEME_KEY, CockpitStyle.AUTO); } catch (ClassCastException e) { return CockpitStyle.AUTO; }
    }
    static boolean night(SharedPreferences p, boolean systemNight) { return CockpitStyle.night(theme(p), systemNight); }

    /** Wirksame Palette (Familie, Helligkeit, aktiver Farboverride). */
    static int[] palette(SharedPreferences p, int fam, boolean night) {
        boolean on = colorOn(p, fam);
        return palette(fam, night, on, on ? color(p, fam) : 0);
    }

    /** Wurde der alte Eigen-Akzent wirklich gesetzt (accent == 7 "Eigene" und accent_custom vorhanden)? */
    static boolean legacyCustomSet(SharedPreferences p) {
        try {
            if (p.getInt(LEGACY_ACCENT, 0) != LEGACY_ACCENT_CUSTOM || !p.contains(LEGACY_CUSTOM)) return false;
            p.getInt(LEGACY_CUSTOM, 0);                            // Typpruefung (falscher Typ -> nicht gesetzt)
            return true;
        } catch (ClassCastException e) { return false; }
    }

    /**
     * Familie lesen bzw. einmalig anlegen. Ohne Marker: alte Slots nach {@link #fromLegacy} uebersetzen (Neuinstallation
     * und defekte Werte -> Apex), bei Apex einen wirklich gesetzten Eigen-Akzent als aktiven Override uebernehmen, die
     * Altschluessel als Abbild sichern und Auswahl + Marker + Sicherung in EINEM commit schreiben. Altschluessel werden
     * nie veraendert; theme und flow bleiben unberuehrt (fehlend = Auto bzw. Dezent). Schlaegt der commit fehl, bleibt
     * die Migration beim naechsten Aufruf wiederholbar. Mit Marker: nur lesen (defekt -> Apex), nie schreiben.
     */
    static int get(SharedPreferences p) {
        int cur = parse(str(p, KEY));
        if (bool(p, MIGRATED, false)) return cur < 0 ? APEX : cur;
        SharedPreferences.Editor e = p.edit();
        int fam;
        if (cur >= 0) fam = cur;                                   // ausdrueckliche Wahl vor dem Marker bleibt
        else {
            fam = fromLegacy(legacySlot(p, CockpitStyle.DAY_KEY), legacySlot(p, CockpitStyle.NIGHT_KEY));
            e.putString(KEY, id(fam));
            if (fam == APEX && legacyCustomSet(p) && !p.contains(colorKey(APEX))) {
                e.putInt(colorKey(APEX), p.getInt(LEGACY_CUSTOM, 0) | 0xFF000000);
                e.putBoolean(colorOnKey(APEX), true);
            }
        }
        if (!p.contains(BACKUP)) e.putString(BACKUP, backup(p));
        e.putBoolean(MIGRATED, true);
        e.commit();
        return fam;
    }

    /** Neue Auswahl (Design-Seite): Familie und Marker gemeinsam. */
    static void put(SharedPreferences.Editor e, int fam) {
        e.putString(KEY, id(fam)).putBoolean(MIGRATED, true);
    }

    /**
     * Abbild der Altschluessel: erste Zeile "v1", dann je vorhandenem Schluessel "Name TAB Typ TAB Wert"
     * (Typ i/l/f/b/s; in Texten sind \, TAB und Zeilenumbruch maskiert).
     */
    static String backup(SharedPreferences p) {
        java.util.Map<String, ?> all = p.getAll();
        StringBuilder b = new StringBuilder("v1");
        for (String k : LEGACY_KEYS) {
            Object v = all == null ? null : all.get(k);
            if (v == null) continue;
            char t = v instanceof Integer ? 'i' : v instanceof Long ? 'l' : v instanceof Float ? 'f' : v instanceof Boolean ? 'b' : 's';
            String s = String.valueOf(v);
            if (t == 's') s = s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n");
            b.append('\n').append(k).append('\t').append(t).append('\t').append(s);
        }
        return b.toString();
    }
}
