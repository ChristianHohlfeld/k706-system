package local.k706.guard;

import java.util.ArrayList;
import java.util.List;
import static local.k706.guard.MyDesigns.*;

/** v2.9 Meine Designs: Prefs und Namensdialog (UI-Thread). Gemeinsam fuer nativen Renderer (CMD_DESIGN) und Canvas-Rueckfall. */
final class MyDesignsUi {
    private MyDesignsUi() {}

    static List<Entry> load(android.content.SharedPreferences p) {
        try { return parse(p.getString(KEY, "")); } catch (ClassCastException e) { return new ArrayList<>(); }
    }
    static String[] names(android.content.SharedPreferences p) {
        try { return parseNames(p.getString(NAMES_KEY, "")); } catch (ClassCastException e) { return parseNames(""); }
    }
    private static int i(android.content.SharedPreferences p, String k, int d) {
        try { return p.getInt(k, d); } catch (ClassCastException e) { return d; }
    }

    /**
     * Befehl des Renderers (CMD_DESIGN). v2.11 (Gegencheck 10): rev = Listenrevision, die der Renderer beim Tippen sah
     * (MyDesigns.rev); Loeschen und Umbenennen nur, wenn die Liste seitdem unveraendert ist – sonst ignoriert.
     */
    static void command(android.content.Context ctx, android.content.SharedPreferences p, int arg, String rev) {
        int op = arg / 1000, idx = arg % 1000;
        List<Entry> l = load(p);
        switch (op) {
            case SAVE: {   // v2.11: erst nach "Speichern" im Namensdialog anlegen; "Abbrechen" legt nichts an
                if (l.size() >= MAX) return;
                final Entry e = new Entry(nextName(l), DashView.Painter.slotId(p, CockpitStyle.DAY_KEY), DashView.Painter.slotId(p, CockpitStyle.NIGHT_KEY),
                        clampAccent(i(p, "accent", 0)), clampSurface(i(p, "surface", 0)), i(p, "accent_custom", DashView.Painter.DEFAULT_CUSTOM));
                ask(ctx, "Design speichern", "Name für das aktuelle Tag/Nacht-Paar", e.name, null, n -> {
                    List<Entry> m = load(p);
                    if (addNamed(m, e, n)) p.edit().putString(KEY, encode(m)).apply();
                });
                break;
            }
            case RENAME: {
                if (idx < 0 || idx >= l.size() || rev == null || !rev.equals(MyDesigns.rev(l))) return;
                final String old = l.get(idx).name;
                ask(ctx, "Design umbenennen", null, old, null, n -> {
                    List<Entry> m = load(p);
                    if (idx < m.size() && m.get(idx).name.equals(old)) { m.get(idx).name = n; p.edit().putString(KEY, encode(m)).apply(); }
                });
                break;
            }
            case DELETE: {   // Bestaetigung zweistufig auf der Seite selbst; doppelte/ueberholte Befehle ignorieren
                if (MyDesigns.delete(l, idx, rev)) p.edit().putString(KEY, encode(l)).apply();
                break;
            }
            case RENAME_PRESET: {
                if (idx < 0 || idx > 4) return;
                final String[] cur = names(p);
                ask(ctx, "Vorlage umbenennen", "Original: " + MyDesigns.ORIGINAL[idx], styleName(cur, idx), MyDesigns.ORIGINAL[idx], n -> {
                    String[] m = names(p);
                    m[idx] = n.equals(MyDesigns.ORIGINAL[idx]) ? "" : n;
                    p.edit().putString(NAMES_KEY, encodeNames(m)).apply();
                });
                break;
            }
            default: break;
        }
    }

    interface Done { void name(String n); }

    /** Namensdialog (Tastatur); leere Eingabe wird ignoriert. original != null: Schaltflaeche "Original". */
    static void ask(android.content.Context ctx, String title, String hint, String value, final String original, final Done done) {
        try {
            final android.widget.EditText in = new android.widget.EditText(ctx);
            in.setSingleLine(true);
            in.setText(value);
            in.setSelectAllOnFocus(true);
            in.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(NAME_MAX)});
            in.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
            if (hint != null) in.setHint(hint);
            int pad = Math.round(24 * ctx.getResources().getDisplayMetrics().density);
            android.widget.FrameLayout box = new android.widget.FrameLayout(ctx);
            box.setPadding(pad, pad / 2, pad, 0);
            box.addView(in);
            android.app.AlertDialog.Builder b = new android.app.AlertDialog.Builder(ctx)
                    .setTitle(title).setView(box)
                    .setPositiveButton("Speichern", (d, w) -> { String n = clean(in.getText().toString()); if (!n.isEmpty()) done.name(n); })
                    .setNegativeButton("Abbrechen", null);
            if (original != null) b.setNeutralButton("Original", (d, w) -> done.name(original));
            final android.app.AlertDialog dlg = b.create();
            in.setOnEditorActionListener((v, a, e) -> {
                if (a != android.view.inputmethod.EditorInfo.IME_ACTION_DONE) return false;
                String n = clean(in.getText().toString());
                if (!n.isEmpty()) done.name(n);
                dlg.dismiss();
                return true;
            });
            if (dlg.getWindow() != null) dlg.getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
            dlg.show();
            in.requestFocus();
        } catch (RuntimeException e) {
            android.util.Log.w("K706Dash", "Namensdialog", e);
        }
    }
}
