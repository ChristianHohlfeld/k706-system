package local.k706.guard;

/**
 * v2.5.13: Iconpfade der Cockpit-Designs im eigenen 24 x 24-System (Astra, Spezifikation Anhang B).
 * Reine Daten ohne Android-Abhaengigkeit; Android-Paths entstehen einmal beim Profilaufbau (Cockpit).
 */
final class CockpitIcons {
    static final int WEB = 0, GROK = 1, VIDEO = 2, APPS = 3, WIFI = 4, LOCK = 5, GPS = 6, MODE = 7, BATTERY = 8,
            TEMP = 9, TANK = 10, NAV = 11, RPM = 12, LOAD = 13;
    /** APPS hat keinen Pfad (vier Rechtecke); Zusatzpunkte und Fuellungen zeichnet Cockpit.icon. */
    static final String[] SRC = {
            "M21.3 12 A9.3 9.3 0 1 1 2.7 12A9.3 9.3 0 1 1 21.3 12Z M2.7 12H21.3 M12 2.7C6.5 7 6.5 17 12 21.3C17.5 17 17.5 7 12 2.7Z",
            "M7.5 19.2L2.5 21.3L4.1 16.3C.6 10.1 5 3.2 12.2 3.2C17.6 3.2 21.6 7 21.6 11.6C21.6 18.5 14.1 22.2 7.5 19.2Z",
            "M7 5H17Q21 5 21.5 8Q22 12 21.5 16Q21 19 17 19H7Q3 19 2.5 16Q2 12 2.5 8Q3 5 7 5Z",
            null,
            "M2 8 Q12 -0.5 22 8 M5.4 11.6Q12 6 18.6 11.6 M8.7 15.3Q12 12.5 15.3 15.3",
            "M6 10H18Q19 10 19 11V20Q19 21 18 21H6Q5 21 5 20V11Q5 10 6 10Z M8 10V7A4 4 0 0 1 16 7V10 M12 14V17",
            "M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12M12 1V4M12 20V23M1 12H4M20 12H23",
            "M21 12A9 9 0 1 1 3 12A9 9 0 0 1 21 12Z",
            "M3 6H21Q22 6 22 7V19H2V7Q2 6 3 6Z M5 4H8 M16 4H19 M5 12.5H9 M14.5 12.5H19 M16.75 10.25V14.75",
            "M9 13.6V5 A3 3 0 0 1 15 5V13.6 A4.8 4.8 0 1 1 9 13.6Z M12 9V17.3 M18.5 5H21M18.5 9H20",
            "M3 21H15M5 21V5Q5 3 7 3H12Q14 3 14 5V21 M5 10H14 M14 13H15Q17.2 13 17.2 15V17.5A1.9 1.9 0 0 0 21 17.5V9L17 5 M21 9 H19Q18 9 18 8V6.2",
            "M20 4L13.5 21L10.5 13.5L3 10.5Z",
            "M4 18.5 A10 10 0 1 1 20 18.5 M13 13L18 7 M4 13H5.5 M12 5V6.5 M6 7L7.1 8.1 M18.5 13H20",
            "M4 18.5 A10 10 0 1 1 20 18.5 M12 14L18 8",
    };
    /** Feste Flaechen der Zeichenvorlage (Clubsport-Maske, Trennboegen, Zeiger). */
    static final String CLUB_MASK = "M0 75H1280V575H927L996 209L1012 193H446L353 575H0Z",
            AMETHYST_RIM_L = "M396 215Q426 351 396 497", AMETHYST_RIM_R = "M970 215Q940 351 970 497",
            AMETHYST_WAVE = "M-25 552C132 499 200 593 401 550S667 477 712 497",
            AMETHYST_NEEDLE = "M0 -20L5 -7L4 10L0 19L-4 10L-5 -7Z",
            CLUB_FRAME_L = "M50 233H364L406 190H446L373 492", CLUB_FRAME_R = "M1235 193H1012L996 209L947 467",
            VIDEO_PLAY = "M10 8.7L15.6 12 10 15.3Z";

    private CockpitIcons() {}
}
