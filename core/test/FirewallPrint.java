package local.k706.guard;

/** v2.11: gibt Root.firewall(admins) aus (fuer firewall-test.sh mit iptables-Testdoppel). */
public class FirewallPrint {
    public static void main(String[] a) { System.out.print(Root.firewall(a.length > 0 ? a[0] : null) + " [ -z \"$E\" ] && echo baseline-ok || echo \"baseline-fehler:$E\""); }
}
