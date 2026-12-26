package local.k706.guard;

import local.k706.guard.LimitGate.Frame;
import local.k706.guard.LimitGate.Gate;
import static local.k706.guard.LimitGate.*;

/** Astras Abnahme (K706LimitCheck) gegen die produktive Klasse LimitGate, plus K706-Ergaenzungen. */
public final class LimitGateTest {
    private static int checks;
    private static void check(boolean ok, String name) {
        if (!ok) throw new AssertionError(name);
        checks++;
    }

    private static Frame measure(Gate g, long t, float speed, int limit) {
        return g.eval(t, CAN, speed, t, 500, limit, true, 1);
    }

    public static void main(String[] args) {
        Gate g = new Gate();
        check(!measure(g,1000,119,120).warning, "unter Limit");
        check(!measure(g,1100,120,120).warning, "gleich");
        check(!measure(g,1200,121,120).warning, "erstes +1");
        check(!g.eval(1500,CAN,121,1200,500,120,true,1).warning, "Wiederholung ist kein Beleg");
        check(measure(g,1500,121,120).warning, "zweiter Beleg nach 300 ms");
        check(!measure(g,1600,120,120).warning, "bei Gleichheit sofort aus");
        for (int i=0; i<10; i++)
            check(!measure(g,1700+100*i,120+(i%2),120).warning,"120/121-Wechsel");
        check(measure(g,2700,127,120).excess == 7, "sofort +7");
        check(measure(g,2800,121,120).excess == 1, "aktive Warnung bei +1 halten");
        check(!measure(g,2900,119,120).warning,"direkt unter Limit");
        check(measure(g,3000,75,60).excess == 15,"60er Zone");
        check(!measure(g,3100,75,120).warning,"60 auf 120");
        check(measure(g,3200,127,120).excess == 7,"neuer Vergleich");
        check(!measure(g,3300,127,-1).warning,"kein Limit");
        check(!measure(g,3400,Float.NaN,120).warning,"NaN");
        check(!measure(g,3500,-1,120).warning,"kein Wert");
        check(!measure(g,3600,120.49f,120).warning,"Rundung 120");
        check(measure(g,3700,120.5f,120).speed==121,"Rundung 121");
        check(!g.eval(4000,GPS,121,4000,1500,120,true,1).warning,"Quellenwechsel");
        check(g.eval(5000,GPS,121,5000,1500,120,true,1).warning,"GPS 1 Hz");
        check(!g.eval(6500,GPS,121,5000,1500,120,true,1).warning,"ohne neue Meldung abgelaufen");
        check(measure(g,6600,127,120).warning,"aktive Warnung");
        check(!g.eval(6650,CAN,127,6600,500,120,false,1).warning,"Kartenkonflikt");
        check(!measure(g,6700,121,120).warning,"nach Konflikt neu bestätigen");
        check(!g.eval(7000,CAN,121,7000,500,120,true,2).warning,"neue Fahrt");
        check(usable(8000,7000,31,true,true,false),"kurze Lücke");
        check(!usable(10000,7000,31,true,true,false),"Zeitablauf");
        check(!usable(8000,7000,75,true,true,false),"Streckenablauf");
        check(!usable(8000,7000,5,true,true,true),"Widerspruch");
        check(!usable(8000,7000,5,true,false,false),"Abzweig");
        check(!usable(8000,7000,5,false,true,false),"Index nicht nutzbar");
        for(int L=1;L<=250;L++) {
            g=new Gate();
            measure(g,1000,L+2,L);
            for (int v=L;v>=0;v--) {
                Frame f=measure(g,1100+(L-v)*100,v,L);
                check(!f.warning && f.excess==0,"Warnung bei v <= L");
            }
        }
        // ---- K706-Ergaenzungen
        // Nur 118 -> 120 gemessen (Animation wuerde 120,85 zeigen): keine Warnung, da nur echte Messwerte zaehlen
        g = new Gate();
        check(!measure(g,1000,118,120).warning && !measure(g,2000,120,120).warning, "Animation ist kein Messwert");
        // 75 in der 60er-Zone bei 1-Hz-GPS: Warnung haelt ueber fortlaufende Messungen
        g = new Gate();
        for (int i = 0; i < 5; i++) check(g.eval(1000 + 1000L * i, GPS, 75, 1000 + 1000L * i, 1500, 60, true, 3).excess == 15, "60/+15 durchgehend");
        // Datenstopp: Frist ist nach expires() vorbei (LimitWarn maskiert ab hier ohne Callback)
        check(g.expires() == 5000 + 1500, "Ablauf ohne Callback");
        // Toleranz gibt es nicht mehr: alte Einstellung +10 beeinflusst die Regel nicht (rein im Filter)
        g = new Gate();
        check(measure(g,1000,123,120).warning, "ab +2 sofort, unabhaengig von alter Toleranz");
        // CAN-Frist 2,5 x Periode, 500..1500 ms
        check(canTtl(100) == 500 && canTtl(400) == 1000 && canTtl(1000) == 1500 && canTtl(Float.NaN) == 1500, "CAN-Frist");
        // Frame-Invariante: Warnung nie bei v <= L, egal was aktiv sagt
        check(!new Frame(120, 120, true).warning && new Frame(121, 120, true).excess == 1, "Frame-Invariante");
        check(!Frame.EMPTY.warning && Frame.EMPTY.withoutWarning() == Frame.EMPTY, "leer");
        System.out.println("LimitGateTest OK, " + checks + " Prüfungen.");
    }
}
