package local.k706.guard;

public final class FahrtOptionTest {
    public static void main(String[] args) {
        for (String family : new String[]{"apex", "maxim", "nitro"}) {
            FamilyTest.Mem p = new FamilyTest.Mem();
            p.edit().putString(Family.KEY, family).putInt(Family.THEME_KEY, 2).commit();
            java.util.Map<String, ?> before = p.getAll();
            if (!FahrtOption.enabled(p) || !before.equals(p.getAll()))
                throw new AssertionError("Update aktiviert 3D ohne gespeicherte Auswahl zu veraendern");
            p.edit().putBoolean(FahrtOption.KEY, false).commit();
            if (FahrtOption.enabled(p)) throw new AssertionError("Aus bleibt aus");
            p.edit().putBoolean(FahrtOption.KEY, true).commit();
            if (!FahrtOption.enabled(p)) throw new AssertionError("An bleibt an");
        }
        System.out.println("FahrtOptionTest OK: 3 Familien, Update an, explizit aus/an erhalten");
    }
}
