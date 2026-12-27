package local.k706.guard;

import java.util.List;

/** Host-JVM: v2.9 Meine Designs (Kodierung, Namen) und Maxim-Strecke (eingebettetes JPEG, Pruefsumme). */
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
        // Runde: kodieren / lesen
        List<MyDesigns.Entry> l = MyDesigns.parse("");
        t(l.isEmpty(), "leer");
        t(MyDesigns.nextName(l).equals("Design 1"), "next 1");
        l.add(new MyDesigns.Entry("Design 1", 3, 4, 0, 0, 0xFF4FC3F7));
        l.add(new MyDesigns.Entry("Burgunder\tpur", 0, 0, 6, 3, 0xFF4D1821));
        t(MyDesigns.nextName(l).equals("Design 3"), "next 3");
        String enc = MyDesigns.encode(l);
        List<MyDesigns.Entry> r = MyDesigns.parse(enc);
        t(r.size() == 2 && r.get(1).name.equals("Burgunder pur") && r.get(1).accent == 6 && r.get(1).surface == 3 && r.get(1).custom == 0xFF4D1821, "runde");
        t(r.get(0).day == 3 && r.get(0).night == 4, "slots");
        // ungueltige Werte: Designs ausserhalb 0..4 -> Eigen, Akzent/Flaeche begrenzt, kaputte Zeilen ignoriert
        r = MyDesigns.parse("A\t5\t-1\t9\t7\t1\nkaputt\nB\tx\t1\t0\t0\t0\nC\t4\t1\t7\t3\t-16777216");
        t(r.size() == 2 && r.get(0).day == 0 && r.get(0).night == 0 && r.get(0).accent == 0 && r.get(0).surface == 0, "sanitize");
        t(r.get(1).day == 4 && r.get(1).accent == 7 && r.get(1).custom == 0xFF000000, "maxim + eigene farbe");
        // hoechstens 6
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < 9; i++) b.append("D").append(i).append("\t1\t2\t0\t0\t0\n");
        t(MyDesigns.parse(b.toString()).size() == MyDesigns.MAX, "max 6");
        // native Zeilen: Trenner U+001F, kein TAB
        String[] ln = MyDesigns.lines(l);
        t(ln.length == 2 && ln[1].equals("Burgunder pur\u001f0\u001f0\u001f6\u001f3\u001f" + 0xFF4D1821), "lines");
        // Vorlagennamen
        String[] nm = MyDesigns.parseNames("\n\nClubsport GTI\n\n");
        t(MyDesigns.styleName(nm, 2).equals("Clubsport GTI") && MyDesigns.styleName(nm, 4).equals("Maxim") && MyDesigns.styleName(nm, 9).equals("Maxim"), "names");
        t(MyDesigns.parseNames(MyDesigns.encodeNames(nm))[2].equals("Clubsport GTI"), "names runde");
        t(MyDesigns.ORIGINAL.length == 5 && MyDesigns.ORIGINAL[4].equals("Maxim"), "original");
        // v2.11 (Gegencheck 10): Loeschen nur mit passender Listenrevision – A/B, doppelter Befehl, Sortieren, Umbenennen
        {
            List<MyDesigns.Entry> ab = MyDesigns.parse("A\t1\t2\t0\t0\t0\nB\t3\t4\t0\t0\t0");
            String rev0 = MyDesigns.rev(ab);
            t(rev0.equals(String.join("\n", MyDesigns.lines(ab))), "rev = gesendete Zeilen");
            t(MyDesigns.delete(ab, 0, rev0) && ab.size() == 1 && ab.get(0).name.equals("B"), "A geloescht");
            t(!MyDesigns.delete(ab, 0, rev0) && ab.size() == 1 && ab.get(0).name.equals("B"), "zweiter Befehl (alte Revision) trifft B nicht");
            List<MyDesigns.Entry> ba = MyDesigns.parse("A\t1\t2\t0\t0\t0\nB\t3\t4\t0\t0\t0");
            String revAb = MyDesigns.rev(ba);
            java.util.Collections.reverse(ba);                                  // zwischenzeitlich umsortiert
            t(!MyDesigns.delete(ba, 0, revAb) && ba.size() == 2, "nach Sortieren: Befehl verworfen, B bleibt");
            List<MyDesigns.Entry> rn = MyDesigns.parse("A\t1\t2\t0\t0\t0\nB\t3\t4\t0\t0\t0");
            String revRn = MyDesigns.rev(rn);
            rn.get(0).name = "A2";
            t(!MyDesigns.delete(rn, 0, revRn) && rn.size() == 2, "nach Umbenennen: Befehl verworfen");
            t(!MyDesigns.delete(rn, 0, null) && !MyDesigns.delete(rn, 0, "") && !MyDesigns.delete(rn, 5, MyDesigns.rev(rn)) && rn.size() == 2, "ohne/falsche Revision, Index ausserhalb");
            // Speichern erst nach positiver Namensbestaetigung
            List<MyDesigns.Entry> sv = MyDesigns.parse("");
            MyDesigns.Entry cand = new MyDesigns.Entry("Design 1", 4, 4, 2, 1, 0xFFFF0000);
            t(!MyDesigns.addNamed(sv, cand, "  \t ") && sv.isEmpty(), "leerer Name: nichts gespeichert");
            t(MyDesigns.addNamed(sv, cand, "Rennabend") && sv.size() == 1 && sv.get(0).name.equals("Rennabend") && sv.get(0).custom == 0xFFFF0000, "Name bestaetigt: gespeichert");
            for (int i = 0; i < 9; i++) MyDesigns.addNamed(sv, cand, "X" + i);
            t(sv.size() == MyDesigns.MAX, "addNamed: hoechstens 6");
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
