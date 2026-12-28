package local.k706.guard;

import java.util.List;

/** Host-JVM: Meine Designs (v2.9, v2.15 Format v3 mit Familie und Altumrechnung) und Maxim-Strecke (eingebettetes JPEG, Pruefsumme). */
public final class MyDesignsTest {
    private static int n;
    private static void t(boolean ok, String what) { ++n; if (!ok) throw new AssertionError(what); }

    public static void main(String[] a) throws Exception {
        // Namen bereinigen: Steuerzeichen/TAB/Zeilenumbruch raus, Leerraum zusammengezogen, hoechstens 24 Zeichen
        t(MyDesigns.clean("  Maxims\tAbend\n ").equals("Maxims Abend"), "clean ws");
        t(MyDesigns.clean("a\u0000b​c").equals("abc"), "clean ctrl/format");
        t(MyDesigns.clean("123456789012345678901234567890").length() == 24, "clean max");
        t(MyDesigns.clean("Ünïcödé 🏁 Rennen").equals("Ünïcödé 🏁 Rennen"), "clean unicode");
        t(MyDesigns.clean(null).isEmpty(), "clean null");
        // v2.15 neues Format (my_designs_v3): Runde kodieren / lesen
        List<MyDesigns.Entry> l = MyDesigns.parse("");
        t(l.isEmpty() && MyDesigns.parse(null).isEmpty(), "leer");
        t(MyDesigns.nextName(l).equals("Design 1"), "next 1");
        l.add(new MyDesigns.Entry("Design 1", Family.NITRO, false, 0, 0, 1));
        l.add(new MyDesigns.Entry("Burgunder\tpur", Family.MAXIM, true, 0xFF4D1821, 0, 4));
        t(MyDesigns.nextName(l).equals("Design 3"), "next 3");
        String enc = MyDesigns.encode(l);
        t(enc.equals("v3\tDesign 1\tnitro\t0\t0\t0\t1\nv3\tBurgunder pur\tmaxim\t1\t" + 0xFF4D1821 + "\t0\t4"), "kodierung: " + enc);
        List<MyDesigns.Entry> r = MyDesigns.parse(enc);
        t(r.size() == 2 && r.get(1).name.equals("Burgunder pur") && r.get(1).fam == Family.MAXIM && r.get(1).colorOn && r.get(1).color == 0xFF4D1821
                && r.get(1).surface == 0 && r.get(1).rev == 4, "runde");
        t(r.get(0).fam == Family.NITRO && !r.get(0).colorOn && r.get(0).rev == 1, "runde 0");
        // neues Format separat validiert: Version, Familie, Aktivbit, Zahlen; zusaetzliche Felder toleriert
        r = MyDesigns.parse("v2\tA\tapex\t0\t0\t0\t1\n"                 // falsche Version
                + "v3\tB\teigen\t0\t0\t0\t1\n"                            // Altname statt Familie
                + "v3\tC\t4\t0\t0\t0\t1\n"                                // Alt-ID statt Familie
                + "v3\tD\tnitro\t2\t0\t0\t1\n"                            // Aktivbit ungueltig
                + "v3\tE\tnitro\t1\tx\t0\t1\n"                            // Farbe keine Zahl
                + "v3\t \t\tnitro\t1\t0\t0\t1\n"                         // Feldversatz
                + "v3\tF\tapex\t1\t4294901760\t-3\t-1\tzukunft\n"        // vorzeichenlose Farbe, negative Werte
                + "kaputt\n"
                + "A\t4\t4\t7\t0\t0");                                     // Altzeile im neuen Schluessel
        t(r.size() == 1 && r.get(0).name.equals("F") && r.get(0).fam == Family.APEX && r.get(0).colorOn && r.get(0).color == 0xFFFF0000
                && r.get(0).surface == 0 && r.get(0).rev == 0, "validierung: " + r.size());
        // hoechstens 6
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < 9; i++) b.append("v3\tD").append(i).append("\tapex\t0\t0\t0\t1\n");
        t(MyDesigns.parse(b.toString()).size() == MyDesigns.MAX, "max 6");
        // native Zeilen (setLines 2): Name, Familie 0..2, Farbe aktiv 0|1, Farbe ARGB – Trenner U+001F, kein TAB
        String[] ln = MyDesigns.lines(l);
        t(ln.length == 2 && ln[0].equals("Design 1\u001f2\u001f0\u001f0") && ln[1].equals("Burgunder pur\u001f1\u001f1\u001f" + 0xFF4D1821), "lines");
        // Altformat (my_designs bis v2.14): Altparser unveraendert, Umrechnung nach Family.fromLegacy
        {
            List<MyDesigns.Legacy> o = MyDesigns.parseLegacy("A\t5\t-1\t9\t7\t1\nkaputt\nB\tx\t1\t0\t0\t0\nC\t4\t1\t7\t3\t-16777216");
            t(o.size() == 2 && o.get(0).day == 0 && o.get(0).night == 0 && o.get(0).accent == 0 && o.get(0).surface == 0, "alt: sanitize");
            t(o.get(1).day == 4 && o.get(1).accent == 7 && o.get(1).custom == 0xFF000000, "alt: maxim + eigene farbe");
            String old = "Eigen orange\t0\t3\t7\t2\t16744448\n"     // Eigen/Porzellan, Akzent "Eigene" -> Apex mit Farbe
                    + "Eigen blau\t0\t0\t3\t0\t255\n"                // Akzent Blau (kein eigener) -> Apex ohne Farbe
                    + "Mix\t2\t4\t7\t0\t255\n"                       // Maxim gewinnt, keine Farbe
                    + "Club\t3\t2\t7\t0\t255\n"                      // Clubsport -> Nitro, keine Farbe
                    + "Lila\t1\t1\t0\t0\t0\n"
                    + "Defekt\t99\t-1\t0\t0\t0";                      // defekt -> Eigen -> Apex
            List<MyDesigns.Entry> c = MyDesigns.load(null, old);
            t(c.size() == 6, "alt: 6 umgerechnet");
            t(c.get(0).fam == Family.APEX && c.get(0).colorOn && c.get(0).color == 0xFFFF8000 && c.get(0).surface == 0, "alt: Apex mit eigenem Akzent");
            t(c.get(1).fam == Family.APEX && !c.get(1).colorOn && c.get(1).color == 0, "alt: Apex ohne eigenen Akzent");
            t(c.get(2).fam == Family.MAXIM && !c.get(2).colorOn, "alt: Maxim");
            t(c.get(3).fam == Family.NITRO && !c.get(3).colorOn && c.get(4).fam == Family.NITRO, "alt: Nitro");
            t(c.get(5).fam == Family.APEX && c.get(5).name.equals("Defekt"), "alt: defekt -> Apex");
            for (int i = 0; i < 6; i++) t(c.get(i).fam == Family.fromLegacy(MyDesigns.parseLegacy(old).get(i).day, MyDesigns.parseLegacy(old).get(i).night), "alt: Regel " + i);
            // vorhandenes v3 hat Vorrang, auch leer (alle geloescht); Umrechnung zweimal = gleich
            t(MyDesigns.load("", old).isEmpty(), "v3 leer: keine erneute Umrechnung");
            t(MyDesigns.load(MyDesigns.encode(c), "egal").size() == 6, "v3 vorhanden");
            t(MyDesigns.rev(MyDesigns.load(null, old)).equals(MyDesigns.rev(c)), "Umrechnung wiederholbar");
            t(MyDesigns.encode(MyDesigns.parse(MyDesigns.encode(c))).equals(MyDesigns.encode(c)), "Umrechnung -> v3 -> gleich");
            t(MyDesigns.load(null, null).isEmpty() && MyDesigns.load(null, "").isEmpty(), "nichts vorhanden");
        }
        // Umbenennen: nur wenn der Name noch stimmt; Revision +1; leerer Name ignoriert
        {
            List<MyDesigns.Entry> m = MyDesigns.parse(enc);
            t(!MyDesigns.rename(m, 0, "Falsch", "Neu") && !MyDesigns.rename(m, 0, "Design 1", " \t ") && !MyDesigns.rename(m, 5, "Design 1", "Neu"), "rename abgelehnt");
            t(MyDesigns.rename(m, 0, "Design 1", " Abend\nfahrt ") && m.get(0).name.equals("Abend fahrt") && m.get(0).rev == 2, "rename");
        }
        // Vorlagennamen (Altpfad style_names)
        String[] nm = MyDesigns.parseNames("\n\nClubsport GTI\n\n");
        t(MyDesigns.styleName(nm, 2).equals("Clubsport GTI") && MyDesigns.styleName(nm, 4).equals("Maxim") && MyDesigns.styleName(nm, 9).equals("Maxim"), "names");
        t(MyDesigns.parseNames(MyDesigns.encodeNames(nm))[2].equals("Clubsport GTI") && MyDesigns.parseNames(null)[0].isEmpty(), "names runde");
        t(MyDesigns.ORIGINAL.length == 5 && MyDesigns.ORIGINAL[4].equals("Maxim"), "original");
        // v2.11 (Gegencheck 10): Loeschen nur mit passender Listenrevision – A/B, doppelter Befehl, Sortieren, Umbenennen
        {
            String two = "v3\tA\tapex\t0\t0\t0\t1\nv3\tB\tmaxim\t1\t-65536\t0\t1";
            List<MyDesigns.Entry> ab = MyDesigns.parse(two);
            String rev0 = MyDesigns.rev(ab);
            t(rev0.equals(String.join("\n", MyDesigns.lines(ab))), "rev = gesendete Zeilen");
            t(MyDesigns.delete(ab, 0, rev0) && ab.size() == 1 && ab.get(0).name.equals("B"), "A geloescht");
            t(!MyDesigns.delete(ab, 0, rev0) && ab.size() == 1 && ab.get(0).name.equals("B"), "zweiter Befehl (alte Revision) trifft B nicht");
            List<MyDesigns.Entry> ba = MyDesigns.parse(two);
            String revAb = MyDesigns.rev(ba);
            java.util.Collections.reverse(ba);                                  // zwischenzeitlich umsortiert
            t(!MyDesigns.delete(ba, 0, revAb) && ba.size() == 2, "nach Sortieren: Befehl verworfen, B bleibt");
            List<MyDesigns.Entry> rn = MyDesigns.parse(two);
            String revRn = MyDesigns.rev(rn);
            rn.get(0).name = "A2";
            t(!MyDesigns.delete(rn, 0, revRn) && rn.size() == 2, "nach Umbenennen: Befehl verworfen");
            List<MyDesigns.Entry> fc = MyDesigns.parse(two);
            String revFc = MyDesigns.rev(fc);
            fc.get(1).color = 0xFF00FF00;                                       // Farbe inzwischen geaendert
            t(!MyDesigns.delete(fc, 1, revFc) && fc.size() == 2, "nach Farbaenderung: Befehl verworfen");
            t(!MyDesigns.delete(rn, 0, null) && !MyDesigns.delete(rn, 0, "") && !MyDesigns.delete(rn, 5, MyDesigns.rev(rn)) && rn.size() == 2, "ohne/falsche Revision, Index ausserhalb");
            // Speichern erst nach positiver Namensbestaetigung
            List<MyDesigns.Entry> sv = MyDesigns.parse("");
            MyDesigns.Entry cand = new MyDesigns.Entry("Design 1", Family.APEX, true, 0xFFFF0000, 0, 1);
            t(!MyDesigns.addNamed(sv, cand, "  \t ") && sv.isEmpty(), "leerer Name: nichts gespeichert");
            t(MyDesigns.addNamed(sv, cand, "Rennabend") && sv.size() == 1 && sv.get(0).name.equals("Rennabend") && sv.get(0).colorOn && sv.get(0).color == 0xFFFF0000, "Name bestaetigt: gespeichert");
            t(MyDesigns.addNamed(sv, new MyDesigns.Entry("x", 7, false, 0, 0, 0), "Fremd") && sv.get(1).fam == Family.APEX && sv.get(1).rev == 1, "ungueltige Familie -> Apex");
            for (int i = 0; i < 9; i++) MyDesigns.addNamed(sv, cand, "X" + i);
            t(sv.size() == MyDesigns.MAX, "addNamed: hoechstens 6");
            t(MyDesigns.parse(MyDesigns.encode(sv)).size() == MyDesigns.MAX, "6 gespeichert, 6 gelesen");
        }
        // v2.11 (Gegencheck 10): Garage-Bits per ODER unter gemeinsamer Sperre – aelterer Renderer-Stand verliert nichts
        {
            final java.util.Map<String, Integer> mem = new java.util.HashMap<>();
            GarageBits.Store st = new GarageBits.Store() {
                @Override public int get(String k) { Integer v = mem.get(k); return v == null ? 0 : v; }
                @Override public void put(String k, int v) { mem.put(k, v); }
            };
            int rendererSnapshot = 0x07;                                        // Renderer kennt nur seine Bits
            GarageBits.merge(st, GarageBits.KEY, 16);                           // Java: Logbuch
            GarageBits.merge(st, GarageBits.KEY, rendererSnapshot | 0x08);      // Renderer schreibt aelteren Gesamtstand + neues Bit
            t(mem.get(GarageBits.KEY) == (0x0F | 16), "aelterer Renderer-Stand ueberschreibt Logbuch-Bit nicht");
            GarageBits.merge(st, GarageBits.SEEN_KEY, 3); GarageBits.merge(st, GarageBits.SEEN_KEY, 1);
            t(mem.get(GarageBits.SEEN_KEY) == 3, "gesehen: ebenfalls nur ODER");
            t(GarageBits.merged("garage") && GarageBits.merged("garage_seen") && !GarageBits.merged("flow"), "nur Garage-Schluessel");
            GarageBits.reset(st, GarageBits.KEY);
            t(mem.get(GarageBits.KEY) == 0, "ausdrueckliches Zuruecksetzen getrennt");
            // Rennen: zwei Schreiber gleichzeitig, jeder mit eigenem Bit -> am Ende alle Bits
            final int[] bits = new int[30];
            Thread[] th = new Thread[2];
            for (int w = 0; w < 2; w++) {
                final int off = w;
                th[w] = new Thread(() -> { for (int i = off; i < bits.length; i += 2) GarageBits.merge(st, GarageBits.KEY, 1 << i); });
            }
            for (Thread x : th) x.start();
            for (Thread x : th) x.join();
            t(mem.get(GarageBits.KEY) == (1 << 30) - 1, "zwei gleichzeitige Schreiber: kein Bit verloren");
        }
        // Maxim-Strecke: Bytes und Pruefsumme
        byte[] j = MaximCircuit.jpeg();
        t(j != null && j.length == MaximCircuit.SIZE, "jpeg size");
        t((j[0] & 0xFF) == 0xFF && (j[1] & 0xFF) == 0xD8 && (j[j.length - 2] & 0xFF) == 0xFF && (j[j.length - 1] & 0xFF) == 0xD9, "jpeg marker");
        java.awt.image.BufferedImage im = javax.imageio.ImageIO.read(new java.io.ByteArrayInputStream(j));
        t(im != null && im.getWidth() == MaximCircuit.W && im.getHeight() == MaximCircuit.H, "jpeg 960x540");
        System.out.println("MyDesignsTest OK: " + n + " Pruefungen");
    }
}
