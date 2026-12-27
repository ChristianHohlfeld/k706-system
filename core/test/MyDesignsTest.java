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
        // Maxim-Strecke: Bytes und Pruefsumme
        byte[] j = MaximCircuit.jpeg();
        t(j != null && j.length == MaximCircuit.SIZE, "jpeg size");
        t((j[0] & 0xFF) == 0xFF && (j[1] & 0xFF) == 0xD8 && (j[j.length - 2] & 0xFF) == 0xFF && (j[j.length - 1] & 0xFF) == 0xD9, "jpeg marker");
        java.awt.image.BufferedImage im = javax.imageio.ImageIO.read(new java.io.ByteArrayInputStream(j));
        t(im != null && im.getWidth() == MaximCircuit.W && im.getHeight() == MaximCircuit.H, "jpeg 960x540");
        System.out.println("MyDesignsTest OK: " + n + " Pruefungen");
    }
}
