package local.k706.guard;

/** Android-Farben im Format 0xAARRGGBB. Nur Designfarben beim Cache-Aufbau umsetzen.
 * Emblem, Limit-Schild, Warnfarben und globale Meldungen getrennt behandeln.
 */
final class CockpitColors {
    private CockpitColors() {}
    static int fromPrimary(int style, boolean night, int argb) {
        if (CockpitStyle.primary(style, night)) return argb;
        switch (style) {
            case CockpitStyle.CLUBSPORT:
                switch (argb) {
                    case 0xFFF7F9FA: return 0xFF15191F;
                    case 0xFFB4BCC6: return 0xFF46515B;
                    case 0xFF38404A: return 0xFF9FA9B1;
                    case 0xFFFFD128: return 0xFF985600;
                    case 0xFF101215: return 0xFFF5F5F3;
                    case 0xFF333A41: return 0xFFB7C1C9;
                    case 0xFFFF453A: return 0xFFD70015;
                    case 0xFF101216: return 0xFFF1F2F1;
                    case 0xFF080A0C: return 0xFFFFFFFF;
                    case 0xFF0C0D10: return 0xFFE3E7EA;
                    case 0x0AFFFFFF: return 0x0C15253A;
                    case 0xFF101317: return 0xFFE4E8EA;
                    case 0x1C101317: return 0x1CE4E8EA;
                    case 0x690D0F11: return 0x69E9ECEF;
                    case 0xFF0B0D10: return 0xFFE3E7EA;
                    case 0x000B0D10: return 0x00E3E7EA;
                    case 0xFFDDA820: return 0xFF955000;
                    case 0xFFFFD326: return 0xFFC37700;
                    case 0xFFFFE555: return 0xFFE99900;
                    case 0xFF373C42: return 0xFFC4CBD0;
                    case 0xA8FF453A: return 0xA8D70015;
                    case 0xFF848B92: return 0xFF596675;
                    case 0xFF464C55: return 0xFF96A3AE;
                    case 0xFF8D772B: return 0xFFBA843F;
                    case 0xFFCFA91F: return 0xFFCC8700;
                    case 0x14FFFFFF: return 0x2B263A4E;
                    case 0x0EFFFFFF: return 0x14263A4E;
                    case 0x60FFCD21: return 0x60D59013;
                    case 0x02FFCD21: return 0x02D59013;
                    case 0xFF252A30: return 0xFFFFFFFF;
                    case 0xFF1B1F25: return 0xFFF7F7F6;
                    case 0xFF171B1F: return 0xFFECEFF1;
                    case 0xFF394049: return 0xFFA3AEB9;
                    case 0x26FFFFFF: return 0xFFFFFFFF;
                    case 0xFF535B61: return 0xFFA0ABB4;
                    default: return argb;
                }
            case CockpitStyle.PORZELLAN:
                switch (argb) {
                    case 0xFF122D30: return 0xFFF0F9F6;
                    case 0xFF4A6263: return 0xFFB0CBC5;
                    case 0xFFAEBDB8: return 0xFF39554E;
                    case 0xFF007D71: return 0xFF65DEC3;
                    case 0xFFFBFCF8: return 0xFF11201F;
                    case 0xFFBCCFC9: return 0xFF36504C;
                    case 0xFFD70015: return 0xFFFF453A;
                    case 0xFFF7F6F1: return 0xFF101E20;
                    case 0xFFF1F1E9: return 0xFF091819;
                    case 0xFFE8E8E0: return 0xFF0A1518;
                    case 0xE0FFFFFF: return 0xBA193537;
                    case 0x8ED6E4DC: return 0x8E1B3C39;
                    case 0x6ED6E4DC: return 0x6E1B3C39;
                    case 0xFFFFFFFF: return 0xFF1C3434;
                    case 0xFFC3CDC7: return 0xFF43605D;
                    case 0xFFD3DFDA: return 0xFF304A48;
                    case 0xFF094A49: return 0xFF39BAAB;
                    case 0xFF006D61: return 0xFF53D2BC;
                    case 0xFF05947C: return 0xFF8EE7CA;
                    case 0xFF667F7B: return 0xFF91B4AC;
                    case 0x5007382F: return 0x80000000;
                    case 0xFF006B60: return 0xFF69E8C9;
                    case 0xFFECFBF8: return 0xFF123D36;
                    case 0x0094A8A2: return 0x0074A69C;
                    case 0x9F94A8A2: return 0x9F74A69C;
                    case 0x9094A8A2: return 0x9074A69C;
                    case 0x709EB4AC: return 0x5079ACA5;
                    case 0x60189D85: return 0x604DCEB9;
                    case 0x02189D85: return 0x024DCEB9;
                    case 0xFFB4C3BC: return 0xFF44625F;
                    case 0xFFC6D8D1: return 0xFF36504B;
                    case 0xAAFFFFFF: return 0x7790BCB9;
                    case 0xFF29AA88: return 0xFF7DFAD3;
                    case 0xFF007A6F: return 0xFF40BBAA;
                    case 0xFF58736F: return 0xFFA2C6C1;
                    case 0x24163E33: return 0x73000000;
                    case 0xFFF8F9F6: return 0xFF132728;
                    case 0xFFD1DCD6: return 0xFF3E615D;
                    case 0xFFE1F1EB: return 0xFF254742;
                    case 0xFF006C61: return 0xFF8AF0D1;
                    default: return argb;
                }
            case CockpitStyle.AMETHYST:
                switch (argb) {
                    case 0xFFFCF8FC: return 0xFF241D38;
                    case 0xFFCBC3D9: return 0xFF534964;
                    case 0xFF565067: return 0xFFAF9FB9;
                    case 0xFFFFD6A8: return 0xFF8B4F2C;
                    case 0xFF251A34: return 0xFFFBF7FF;
                    case 0xFF4B425E: return 0xFFCBC1D8;
                    case 0xFFFF453A: return 0xFFD70015;
                    case 0xFF0C0B19: return 0xFFF1EDF8;
                    case 0xFF151227: return 0xFFFAF7FC;
                    case 0xFF111024: return 0xFFF2EDF7;
                    case 0xFF0C0B18: return 0xFFE9E3F0;
                    case 0xA6423461: return 0x99D4C6EE;
                    case 0x9C382459: return 0x99E4D9F5;
                    case 0xA830244A: return 0x98EAD9EF;
                    case 0x105B457C: return 0x14765AA2;
                    case 0x28AC83EB: return 0x339E72DD;
                    case 0x00090817: return 0x00FCF8FF;
                    case 0xFFFFC29D: return 0xFF8A441B;
                    case 0xFFCA91D9: return 0xFF773171;
                    case 0xFFC992FD: return 0xFF7349A1;
                    case 0x006356C5: return 0x004A37A9;
                    case 0x80CBC0FF: return 0x817759A9;
                    case 0x909E75E3: return 0x908F63BD;
                    case 0x7DD491C5: return 0x7DA25B95;
                    case 0x00E4B47F: return 0x00804422;
                    case 0x319565EE: return 0x31976AEA;
                    case 0x30C46ACA: return 0x32C46ACA;
                    case 0x00100D1C: return 0x00ECE5F4;
                    case 0xCC0D0B19: return 0xCCEDE6F4;
                    case 0xFF0D0B19: return 0xFFEDE6F4;
                    case 0xAB050611: return 0xEDFBF8FF;
                    case 0x839382A6: return 0x78846F9A;
                    case 0xFF403A58: return 0xFFC5B9CF;
                    case 0xFF9786EE: return 0xFF6850BB;
                    case 0xFFC89BE9: return 0xFF8657AC;
                    case 0xFFF4BBB1: return 0xFFB9626B;
                    case 0xFFFFDCAB: return 0xFF9F511D;
                    case 0x55FFFFFF: return 0x67FFFFFF;
                    case 0xFFDDC6E1: return 0xFF725979;
                    case 0xFFBFA9D7: return 0xFF77558F;
                    case 0xFF746987: return 0xFF917EA2;
                    case 0xFFE4DAEF: return 0xFF413858;
                    case 0x6AFFB98E: return 0x4DFDA574;
                    case 0xFFFFF0D4: return 0xFF7D340D;
                    case 0xFF2B1939: return 0xFFFFF2D7;
                    case 0x00BC95DF: return 0x008565A4;
                    case 0x7DB1A5DD: return 0x80876EAD;
                    case 0x81FBC3A5: return 0x81BF7647;
                    case 0x00E69BCC: return 0x00AC5B8C;
                    case 0x27CDBDE5: return 0x3382629C;
                    case 0xFF9881D8: return 0xFF6650A9;
                    case 0xFFC999E4: return 0xFF834A9F;
                    case 0x55CA93F3: return 0x55A565D2;
                    case 0x00C391E9: return 0x00A565D2;
                    case 0x52EBCEFB: return 0x5A735478;
                    case 0x2DEBCEFB: return 0x32735478;
                    case 0xFF48405F: return 0xFFD4C5DE;
                    case 0xFFA482E2: return 0xFF7054BA;
                    case 0xFFE7A8C6: return 0xFF974A76;
                    case 0xFFFFE0BA: return 0xFF945326;
                    case 0xFF20162F: return 0xFFFFFCFF;
                    case 0xE6393252: return 0xECFFFFFF;
                    case 0xE625203B: return 0xF0FBF9FF;
                    case 0xFA1C192F: return 0xFFF1EBF7;
                    case 0x6B050412: return 0x3534234C;
                    case 0x85B0A0DE: return 0x8585699D;
                    case 0x2B7B6D96: return 0x4B927597;
                    case 0x578B81AA: return 0x6FA089B3;
                    case 0x00FFDEBA: return 0x00814224;
                    case 0xB0FFDEBA: return 0xABA45127;
                    case 0xFFA99DE9: return 0xFF7454A3;
                    case 0xFFFED6AB: return 0xFF995029;
                    default: return argb;
                }
            default: return argb;
        }
    }
}
