package local.k706.guard;

/**
 * v2.11 (Astra-Gegencheck 11): release.json ist verbindlich an die signierte APK gebunden. SelfUpdate installiert nur,
 * wenn release.json, SHA256SUMS und die geladene APK (SHA-256, versionCode) uebereinstimmen. Ein gemischter Stand –
 * z. B. waehrend der Release-Job die Assets nacheinander ersetzt – wird nicht abgelehnt, sondern spaeter erneut geprueft.
 * Rein funktional (host-testbar, core/test/UpdateMetaTest.java).
 */
final class UpdateMeta {
    private UpdateMeta() {}

    /** @return null = stimmig, sonst der Grund. apkSha/apkCode duerfen vor dem Laden null/-1 sein. */
    static String mismatch(String metaSha, int metaCode, String sumsSha, String apkSha, int apkCode) {
        if (metaSha == null || !metaSha.matches("[0-9a-fA-F]{64}") || metaCode < 0) return "release.json fehlt oder ist unvollstaendig";
        if (sumsSha == null || !metaSha.equalsIgnoreCase(sumsSha)) return "release.json (SHA-256) passt nicht zu SHA256SUMS";
        if (apkSha != null && !metaSha.equalsIgnoreCase(apkSha)) return "release.json (SHA-256) passt nicht zur APK";
        if (apkCode >= 0 && metaCode != apkCode) return "release.json (versionCode " + metaCode + ") passt nicht zur APK (" + apkCode + ")";
        return null;
    }
}
