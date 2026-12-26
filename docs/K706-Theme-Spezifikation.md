# K706 · Technische Spezifikation für Amethyst, Clubsport und Porzellan

**Auftrag für Claude Opus 5.5 · Android 10 · UIS7862S · Canvas 1280 × 720 · Paket local.k706.guard**

Verbindliche Basis ist [ChristianHohlfeld/k706-system, v2.5.12, fab117d](https://github.com/ChristianHohlfeld/k706-system/tree/fab117d86fb56fa5f453727b5517f9e58a23b4fd), vollständig `fab117d86fb56fa5f453727b5517f9e58a23b4fd`. Die Zeilennummern beziehen sich auf diesen Stand. Dieses Dokument beschreibt den Einbau. Es enthält keinen bereits ausgerollten Build.

**Lesereihenfolge.** Kapitel 1–4 regeln die Integration und die Bedienung, 5–7 die Instrumente und Warnungen, 8–10 den Build, das Renderbudget und die Abnahme. Anhang A enthält die Farben, Anhang B die genauen Zeichenbefehle und Anhang C die Vergleichsdateien.

## 1 · Entscheidung und Lieferumfang

**Beim Update bleibt das bisherige Cockpit aktiv.** Das gilt auch bei Erstinstallation. Die Gestaltung heißt im Editor **Eigen** und verwendet die bisherigen Werte einschließlich des gespeicherten HSV-Farbtons. Die drei freigegebenen Presets werden in beiden Lichtmodi wählbar. Der Vorschlag für Chris ist **Auto, Tag Porzellan, Nacht Amethyst**. Clubsport kann für Tag, Nacht oder beide eingestellt werden. Keine automatische Vorauswahl beim ersten Öffnen.

| Design | Von Chris freigegebene Grundansicht und dezente Warnung | Ergänzende Ausarbeitung für die andere Helligkeit |
|---|---|---|
| Amethyst | Nacht, violette Lichtlinien, goldener Zeiger, Jost | Tag, helles Flieder, dunkle Ziffern |
| Clubsport | Nacht, Graphit, gelbe Lamellen, echte Kursivziffern | Tag, hellgraue Flächen und Bernstein |
| Porzellan | Tag, warmweiß, grüne Skala und vertikaler Tank | Nacht, dunkles Petrol und Mint |

Die drei Gegenvarianten, der Editor und die Ansichten für neutrales Schild und **Deutlich** sind ergänzende Entwürfe. Ihre Geometrie folgt den sechs freigegebenen Ansichten. Im ZIP liegen unter `bilder/` je Design und Licht vier Vergleichsbilder, zusammen 24 PNGs. `Editor.png` zeigt die optionale Paarung für Chris mit dem bisherigen grünen Editor-Akzent. Die Dateinamen folgen `Design-Licht-Zustand.png`.

| Zustand | Feste Testszene, 108 km/h | Sichtbar |
|---|---|---|
| Normal | Kein verfügbares Schild oder „Nur drüber“ ohne Warnung | Keine Marke, kein Schild, kein Warnstrich |
| Neutral | 120, „Schild ein“, kein Überschreiten | Schild und OSM, keine Warnung |
| Dezent | Gemessene 108 bei 100, aktive Warnung | Bandabschnitt, Marke, Ring, +8 und kurzer Strich |
| Deutlich | Gleiche Messung und Freigabe | Zusätzlich Ziffer und Einheit in Warnfarbe, stärkerer Ring und Strich |

**Verbindliche Rangfolge** bei der Umsetzung ist zuerst die vorhandene Daten- und Warnlogik, dann die Benutzereinstellungen, dann die Geometrie und Farbwerte dieses Dokuments. Die Bilder sind visuelle Testfälle. Die darin gezeigten Messwerte, die Version und die aktive Internetverbindung sind keine Laufzeitkonstanten.

## 2 · Abgrenzung des Eingriffs

- Hauptänderung in `core/src/local/k706/guard/DashView.java`, insbesondere `Painter`. Bestehende Abläufe für HOME, App-Grid, Diagnose, Einstellungen, Picker und Theme-Editor erhalten. Ergänzen um die Designseite und eigene Zeichenfunktionen. Neue Hilfsklassen im selben Paket sind zulässig.
- `java/CockpitStyle.java` liefert Preset-IDs, Auswahl, Kurven, Lamellen, Fäden, Band-Alpha und Tempo-Metriken. `java/CockpitColors.java` liefert die exakten Gegenfarben als Android-Ints. `java/CockpitTypeData.java` enthält elf komprimierte, umbenannte Schriftschnitte mit Lizenzhinweisen. Diese drei Dateien sind optionale Bausteine und ergeben allein noch kein geändertes Cockpit.
- `VwEmblem.java`, `LimitGate.java`, `LimitWarn.java`, `SpeedLimit.java`, `Car.java`, `Live.java`, `Torque.java`, `SelfUpdate.java`, `GuardService.java`, `EngineSound.java`, `Fft.java`, Buildskripte, Manifest, Workflows und Signierung bleiben unverändert. Kein Eingriff in CAN, MCU, Sensorfrequenz, Netzwerk, Audio, Updatekanal, Launcher-Rolle oder Startverhalten. CAN bleibt ausschließlich lesend. Keine Zugriffs-, Fahr- oder App-Sperre ergänzen.
- `DashActivity` verwendet bereits `Painter.palette(this).bg`. Die zentrale Auflösung dort verfügbar machen. `Http.java` muss nicht geändert werden, wenn `forced.night` als Lichtvorgabe ausgewertet wird. Keine zusätzlichen Endpunkte, Ports oder Schreibparameter.
- Alle Farben, Icons und Schriften außerhalb der ausdrücklich genannten HOME-Zeichnung und der Editor-Ergänzungen über bestehende Komponenten führen. Keine systemweite Änderung am QF001-Theme. Die bisherigen Kachelaktionen und alle installierten Apps bleiben erhalten.

## 3 · Persistenz und Lichtwahl

### 3.1 Schlüssel und Defaults

Bestehenden gerätegeschützten Speicher `Prefs.get(ctx)` verwenden, Datei `k706`. Genau zwei neue optionale Int-Schlüssel. Kein neues Format, kein Überschreiben beim Programmstart, kein Hochzählen eines Migrationsflags.

| Schlüssel | Werte bzw. Fallback | Schreibrecht |
|---|---|---|
| `cockpit_day` | 0 Eigen, 1 Amethyst, 2 Clubsport, 3 Porzellan. Fehlend oder ungültig → 0 | Designs übernehmen, Tag auf Eigen zurückstellen, Standard |
| `cockpit_night` | dieselben IDs, Fallback 0 | Designs übernehmen, Nacht auf Eigen zurückstellen, Standard |
| `theme` | 0 Auto, 1 Hell, 2 Dunkel | vorhandener Moduswähler |
| `accent` | 0 CRT-Grün, 1 Türkis, 2 Cosmic Orange, 3 Blau, 4 Magenta, 5 Neutral, 6 Burgunder, 7 Eigene | vorhandene Farbflächen oder HSV |
| `accent_custom` | ARGB, bisheriger Default `0xFF4FC3F7` | HSV, Deckkraft wie bisher setzen |
| `surface` | 0…3. Nacht Graphit, Schwarz, Marine, Burgunder. Tag Standard, Warm, Kühl, Rosé | vorhandene Flächenauswahl |
| `oem_logo` | Boolean, true | Herstellerlogo |
| `limit_sign` | 0 Schild ein, 1 Nur drüber | Schildschalter |
| `over_style` | 0 Dezent, 1 Deutlich | Warnstil |
| `over_color` | 0 Rot, 1 Gelb, 2 Magenta | Warnfarbwahl |
| `over_tol` | bleibt ignoriert | nur beim expliziten Standard-Reset entfernen |

`CockpitStyle.CUSTOM` bedeutet **0 Eigen**. `DashView.Painter.CUSTOM` bedeutet **7 Eigene Akzentfarbe**. Keine unqualifizierten Static-Imports. Die neuen Presets nicht an `ACCENT_NAMES` oder `SURFACES` anhängen. Die Tag/Nacht-Indizes der bestehenden Farbtabellen sind nicht die Modus-IDs.

### 3.2 Auflösung

1. Die bestehende `basePalette(ctx)` entscheidet die Helligkeit. In Auto bedeutet nur `UI_MODE_NIGHT_NO` Tag, auch UNDEFINED ergibt weiterhin Nacht. Hell und Dunkel überschreiben Auto. Die Reihenfolge der sichtbaren Modustasten bleibt Auto, Dunkel, Hell mit `{0,2,1}`. Keine Uhrzeit-, GPS- oder Tunnelheuristik.
2. Für die Offscreen-Vorschau hat `forced.night` Vorrang. Die Vorgabe wirkt genau auf diesen Painter. Dann genau einen Slot auswählen. Lesen bei benachrichtigter Änderung, Wechsel des Lichtmodus und beim ersten Zeichnen. Ungültige neue IDs über `sanitize` abfangen, bei falschem SharedPreferences-Typ nur diesen Slot als Eigen behandeln. Beim Lesen nichts persistieren.
3. Bei Eigen exakt die bestehende `derive(base,accent,surface,custom)` bzw. die erzwungene Legacy-Palette benutzen. Alte `DERIVED`- und `customPal`-Caches nicht mit Presetfarben befüllen. Für ein Preset sechs getrennte, unveränderliche Paletten und Geometrieprofile vorsehen. `Pal.night` muss der effektiven Lichtwahl entsprechen.
4. `palette(ctx)` und der Painter nutzen denselben Resolver. Pro Bild die einmal ermittelte Kombination aus ID, Licht und Palette weitergeben. Bei Konfigurationswechsel im Vordergrund neu auflösen, im Hintergrund beim Wiederanzeigen vor dem ersten sichtbaren Bild. Keine halbe Umschaltung mit altem Band auf neuem Hintergrund.

```java
// Auszug für die Auflösung in Painter, ohne neue Objekte pro Frame.
Pal base = forced != null ? forced : basePalette(ctx);
boolean night = base.night;
int style = CockpitStyle.resolve(night, dayId, nightId);
if (style == CockpitStyle.CUSTOM) {
    t = forced != null ? forced : derive(base, accentId, surfaceId, customArgb);
} else {
    t = presetPal[style][night ? 1 : 0]; // eigene Tabelle, hier 0 Tag, 1 Nacht
}
```

### 3.3 Auswahl, manuelle Änderungen und Reset

| Aktion | Verbindliches Ergebnis |
|---|---|
| Designs öffnen | Beide bisherigen IDs in zwei lokale Entwurfsfelder des Painters kopieren. Keine Prefs schreiben. |
| Designkarte antippen | Nur die zugehörige Zeile ändern, Auswahl und Haken sofort aktualisieren. Keine Änderung der laufenden Messung. |
| Übernehmen | Nur die beiden Slot-IDs mit einem gemeinsamen `edit().putInt(...).putInt(...).apply()` schreiben. Zum Theme-Editor zurück. Nur bei geänderter wirksamer Kombination HOME-Cache verwerfen. |
| Abbrechen, Zurück, Home, Abbruch des Dialogs | Entwurf ohne Schreiben verwerfen. Zurück oder Abbrechen → THEME. Home → HOME. Keine implizite Übernahme bei Hintergrundwechsel. |
| Modus Hell/Dunkel/Auto | Nur `theme` ändern. Die gewählte Zeile wird neu sichtbar. |
| Fläche, Akzent oder HSV tatsächlich bedienen | In derselben Prefs-Transaktion den beim Drücken aktiven Slot auf 0 setzen und nur die jeweilige bisherige Einstellung schreiben. Bei HSV außerdem `accent=7`. Andere Slot-ID unverändert lassen. |
| Logo, Warnstil, Warnfarbe, Schild | Nur den betreffenden globalen Schlüssel ändern. Das Preset bleibt gewählt. |
| Standard ausdrücklich antippen | Bisherigen Reset aus Z. 1323–1324 um `remove("cockpit_day")` und `remove("cockpit_night")` erweitern. Er setzt theme, surface und accent auf 0 und entfernt accent_custom, oem_logo, over_color, over_tol, over_style und limit_sign. Niemals `clear()`. |

**Eigen ist weiterhin eine gemeinsame manuelle Konfiguration.** Sind beide Zeilen auf Eigen, wirkt eine Änderung des bisherigen Akzents wie bisher in beiden Lichtmodi. Bei einem festen Preset in der anderen Zeile bleibt dessen Optik unverändert. Reine Presetwahl muss auch nach Neustart den letzten benutzerdefinierten RGB-Wert und die bisherige Fläche exakt wiederherstellbar lassen.


## 4 · Editor und Touch

### 4.1 Bestehende Seite erweitern

Koordinaten sind logische Pixel. Rechtecke als [links, oben, rechts, unten), rechts und unten jeweils exklusiv. Y-Werte bei Text sind Grundlinien. Auf `SETTINGS` in der Theme-Editor-Zeile bei (204,312) entweder wie bisher Akzent und Fläche oder „Porzellan · Tag“ bzw. aktives Design und Licht ausgeben. Die linke Vorschau benutzt die aktive Akzentfarbe.

Auf `THEME` bleiben alle bisherigen Bedienelemente oberhalb y=620 erreichbar. Im Modusblock den aktiven Designnamen rechtsbündig bei (605,148) in 21 px Medium anzeigen. Bei einem festen Preset die Gruppenüberschriften „Fläche · Auswahl aktiviert Eigen“ und „Akzentfarbe · Auswahl aktiviert Eigen“ setzen. Keine fiktive Markierung in den alten Farb- und Flächenfeldern setzen. Aktuell gespeicherten HSV-Wert, Farbvorschau und Hexanzeige immer zeigen.

| Ziel auf THEME | Bereich | Verhalten |
|---|---|---|
| Modus | x=64+184i, y=164, 168×64 | wie bisher |
| Flächen | x=64, y=322+55i, 544×48 | wie bisher, plus aktive Slot-ID 0 |
| Acht Farbfelder | x=672+140·(i mod 4), y=164+108·floor(i/4), 128×98 | wie bisher, plus aktive Slot-ID 0 |
| HSV | Regler x=800…1212, y=428+62i. Treffer x=776…1236, y−6…y+46 | `sliderAt` und `dragSlider` nur im Modus THEME. Slot beim Down festhalten. |
| Warnfarbe | x=176+58i, Treffer [x−4,544,x+48,598) | unverändert |
| Schild ein / Nur drüber | [356,548,476,594) | unverändert |
| Dezent / Deutlich | [488,548,608,594) | unverändert |
| Standard | [40,636,232,712) | schmalere Taste, Schrift 24 |
| Designs | [248,636,440,712) | neue Taste, Schrift 24 |
| Herstellerlogo | [456,636,840,712) | originales Emblem bei (494,674), Größe 40, bisheriger Schalter |
| Fertig | [856,636,1236,712) | zurück zu SETTINGS |

### 4.2 Neue Seite Cockpit-Designs

`DESIGNS=6` hinter `THEME=5` ergänzen. In `draw()` vor dem Diagnose-Fallback ausdrücklich routen. `back()` um `DESIGNS → THEME` ergänzen. Auf dieser Seite keine HSV-Hitboxes, keine Aktionen aus dem App-Raster. Alle Ziele in Zeichenreihenfolge neu anmelden oder passende vorbereitete Listen verwenden. Bei Wechsel von Modus, Inset, Geometrie, Fokus oder Helligkeit während einer Geste zuerst `release(false)` und `clearFade()`, danach Trefferliste neu aufbauen. Ein Up aus der alten Geometrie darf keinen anderen Button auslösen. Bereits wirksame HSV-Touch-Änderungen werden wie bisher sofort gespeichert.

- Eigene Kopfzeile anstelle der normalen Statusicons nur auf DESIGNS. Zurück [24,8,96,80), Pfeil wie `subHeader`. „Cockpit-Designs“ bei (112,54), 28 Bold. Rechtsbündig Modus und „ · Vorschau“ bei (1236,52), 22 Regular. Keinen unsichtbaren Treffer [880,0,1280,80) unter diesem Text belassen. Bei eingeblendeter QF-Leiste den gesamten Header samt Treffern weglassen.
- Zeile Tag y=136, Nacht y=410. Überschrift x=40, Grundlinie y−15, 24 Bold. Rechts x=1240, Grundlinie y−15, 20 Regular „Hell“ / „Dunkel“.
- Spalten in ID-Reihenfolge Eigen, Amethyst, Clubsport, Porzellan. Kartenursprung x=40+304i. Jede Karte 288×196, Radius 18, Farbe `tile`. Ganze Karte antippbar. Vorschaurechteck (x+16,y+10), 256×144, Radius 10. Darunter Titel bei (x+20,y+182), 22 Bold.
- Ausgewählt je Zeile genau eine Karte. Kontur 4 px in `accent`, Pfad 2 px nach innen versetzt, Radius 16. Haken aus (x+242,y+174) → (x+248,y+180) → (x+260,y+167), Strich 3. Auswahltext `accent`. Beim Drücken `pressed`. Kein Blinkeffekt.
- Abbrechen [40,636,632,712), Übernehmen [648,636,1240,712), Radius 21. Zentren x=336 und 944, Grundlinie 684, 26 Regular bzw. Bold. Übernehmen mit `accent` hinterlegen und `bg` als Textfarbe verwenden.
- Die Miniaturen sind eingefrorene Vorschaudaten. Für Eigen reichen die echte Hintergrund-, Spur-, Akzent- und Kachelfarbe mit „108“. Für die Presets den Normalfall über eine lokale, reine Zeichenszene bei Canvas-Skalierung 0,2 rendern. Je Licht unabhängig von der aktuell erzwungenen Betriebsart. Logo-Schalter beachten. Keine Datenfilter aufrufen, keine Update-Toasts konsumieren, keine laufenden CAN-Werte in die Miniaturen kopieren. Die Vorschau darf die App weder starten noch konfigurieren.
- Bei verspätetem Laden der Schriften erst lesbaren Titel und Farbfeld, danach die fertige Miniatur zeichnen. Beim Schließen Speicher freigeben. Haken und Auswahl auf die fertige Vorschau legen. Für frei eingegebene Texte und App-Namen die vollständige Systemschrift verwenden.

### 4.3 Paletten für Unterseiten

`Pal` außerhalb HOME bleibt eine flache, lesbare Oberfläche. Es gelten die folgenden zusätzlichen UI-Farben. Sie ergänzen die Bildreferenzen. Für Eigen kommen sämtliche Werte unverändert aus `derive`. Tabellenwerte sind deckend, außer wo ausdrücklich anders angegeben.

| Design | Licht | bg | tile | pressed | toast | text | text2 | accent |
|---|---|---|---|---|---|---|---|---|
| Amethyst | Nacht | #101020 | #25203B | #473952 | #312947 | #FCF8FC | #CBC3D9 | #FFD6A8 |
| Amethyst | Tag | #F1EDF8 | #FFFFFF | #E9D9CF | #FFFCFF | #241D38 | #534964 | #8B4F2C |
| Clubsport | Nacht | #101216 | #1B1F25 | #3C3420 | #272D34 | #F7F9FA | #B4BCC6 | #FFD128 |
| Clubsport | Tag | #F1F2F1 | #FFFFFF | #F1E2CA | #FFFFFF | #15191F | #46515B | #985600 |
| Porzellan | Tag | #F1F1E9 | #FFFFFF | #D9EDE5 | #FFFFFF | #122D30 | #4A6263 | #007D71 |
| Porzellan | Nacht | #101E20 | #1C3434 | #284B46 | #223F3E | #F0F9F6 | #B0CBC5 | #65DEC3 |

| Design | Licht | track | tick | divider | histTop | histBot | accent2 |
|---|---|---|---|---|---|---|---|
| Amethyst | Nacht | #4B425E | #BFA9D7 | #565067 | #CA93F355 | #C391E900 | #9786EE |
| Amethyst | Tag | #CBC1D8 | #77558F | #AF9FB9 | #A565D255 | #A565D200 | #6850BB |
| Clubsport | Nacht | #333A41 | #848B92 | #38404A | #FFCD2160 | #FFCD2102 | #FFE555 |
| Clubsport | Tag | #B7C1C9 | #596675 | #9FA9B1 | #D5901360 | #D5901302 | #E99900 |
| Porzellan | Tag | #BCCFC9 | #667F7B | #AEBDB8 | #189D8560 | #189D8502 | #29AA88 |
| Porzellan | Nacht | #36504C | #91B4AC | #39554E | #4DCEB960 | #4DCEB902 | #7DFAD3 |

`Pal.over/hint/crit` aus den bisherigen Grundpaletten kopieren. Nacht #FFE3C0 / #FFC16B / #FF8686, Tag #462C1B / #9B4800 / #B32624. Die Tempowarnung hat separat `overColor()`. App-Grid und Zuordnung behalten App-Icons, Treffer, Sortierung und Seitenwechsel. Diagnose, Editor, Einstellungen und Toasts behalten die bisherigen Roboto-Schriften, Geometrien und Anzeigezeiten. Darstellung von Drittanbieter-Apps und Systemeinstellungen bleibt unter deren Kontrolle.

## 5 · Koordinaten und Zeichensystem

- Canvas 1280×720, Ursprung links oben, X nach rechts, Y nach unten. `ly0=sysTop>0 ? 80 : 0`, `k=min(w/1280f,(h−sysTop)/(720−ly0))`, `ox=(w−1280k)/2`, `oy=sysTop+(h−sysTop−(720−ly0)k)/2`. Zeichnen mit translate(ox,oy), scale(k,k), translate(0,−ly0). Touch invers `x=(rawX−ox)/k`, `y=(rawY−oy)/k+ly0`, außerhalb und über Systemleiste verwerfen. Vor allem bei sichtbarer Systemleiste keine doppelte Uhr und keine doppelte Spannung.
- Werte ohne Einheit sind px im logischen Raster. Rechteck in der Zeichenreferenz bedeutet x,y,Breite,Höhe,Radius. Text wird ohne zusätzliche Dichte- oder sp-Skalierung über die Grundlinie gesetzt. Antialiasing und Subpixeltext einschalten. Z-Ordnung von hinten nach vorn wie im Anhang. Bei dynamischen Werten den statischen Referenzwert ersetzen, nicht darüber schreiben.
- Alle Farben im Fließtext und in der Zeichenreferenz sind sRGB `#RRGGBB` oder `#RRGGBBAA`, Alpha ganz hinten. Beispiel `#FF453A96` ist in Java `0x96FF453A`, also 150/255. `Color.parseColor` nicht unverändert mit achtstelligen CSS-Werten füttern. Kein unbeabsichtigtes Überschreiben des Quellalphas durch `Paint.setAlpha(255)`. Für zusätzliche Deckkraft alpha=round(Quellalpha·Faktor). SRC_OVER, keine additiven Lichter.
- `vertical(y,h,…)` reicht von y bis y+h, `horizontal(x,w,…)` von x bis x+w. Stops gleichmäßig bei i/(n−1), CLAMP. `haze(cx,cy,rx,ry,c)` ist ein elliptischer Radialverlauf von c auf denselben RGB-Wert mit Alpha null, kein Weichzeichner. Statische Schatten im Software-Cache berechnen. Die Blurwerte entsprechen Canvas-shadowBlur, als Startwert für Skia-Sigma den halben Blur verwenden und anhand der PNGs abgleichen. Außenabstände mitrendern. Keine zusätzlichen Schatten, Glows oder Textkonturen.
- `path` mit runden Kappen und Verbindungen, `line` mit gerader Kappe, sofern nicht anders angegeben. Icons in eigenem 24×24-System. `icon(name,cx,cy,d,c,w)` bedeutet translate(cx−d/2,cy−d/2), scale(d/24,d/24), Strich w vor der Transformation. Standard w=1,65. Die Pfade in Anhang B einmalig als Android Paths herstellen. Für Kreisbögen und SVG-Arcs echte Kurven verwenden.
- Für die Primäransicht die Literalwerte im Zeichenrezept verwenden. Für die Gegenvariante nur die mit `col(...)` markierten Literale aus Tabelle A ersetzen. In Java dafür `CockpitColors.fromPrimary(style,night,argb)` einmal beim Profilaufbau. Kein Farbfilter auf dem fertigen Bild. Weiß im Schild bleibt weiß, auch wenn Weiß in der Porzellan-Leiste nachts zu Petrol wird.

### 5.1 Kopfzeile und Fuß

| Element | Geometrie und Schrift |
|---|---|
| Uhr | x=40, y=53, 31/700, Laufweite −0,7. Nur bei Minutenwechsel neu formatieren. |
| Kurs | Trenner (151,31)…(151,53) mit 1,3. Pfeil (180,42), d=21, w=1,85. Text links (199,50), 21/400, `text2`. |
| VW | Unverändert `emblem.draw(c,t.night,logoVis)`. Mittelpunkt (640,42), Größe 48, Nacht #F6F8F9CC, Tag #142025B3. |
| Bordnetz | Akku (920,42), d=29, w=1,45. Wert rechts (1021,51), 24/400, −0,35. |
| WLAN, VPN, GNSS, Modus | Zentren x=1057,1110,1164,1216, y=42. d=30,26,25,30, w=1,78. |
| Version | `versionText` rechts bei (1240,705), 17/400, +0,15, `text2`. Keine feste Versionszeichenfolge im Produkt. |

`slot` und `logo` aus Z. 466–503 erhalten. Kritische Meldung vor Update vor Hinweisen vor Logo/Kurs. Platz [464,14,816,70) freihalten, Logo mit bisherigen 220 ms aus- und einblenden. Bei `oem_logo=false` keine Restgrafik. Wischwasser bleibt aus HOME entfernt. Kurs in den drei Presets links bei freiem Slot, bei Eigen weiter wie zuvor. Nur mit `Car.fixFresh(2000)`, Kurs ≥0, GPS-Tempo ≥10 und Winkelgenauigkeit 0…20 zeigen. Bei fehlendem Kurs auch den Trenner ausblenden. Der Beispielpfeil ist für 96° um 0,53 rad gedreht. Live Winkel `0.53 + radians(bearing−96)` passend zum vorgezeichneten Pfad verwenden. Kein künstlich laufender Kompass.

`Car.displayVolt()` und `GuardService.status()` wie in Z. 447–462 auswerten. Spannung ungültig → „— V“, gültig unter 11,8 oder über 15,0 → `hint`. Bei normaler Spannung Akku in `text2`. Für aktive Symbole WLAN/Modus `text` und VPN/GNSS `text2`. Inaktive Symbole `track`. Bestehende Pause-, Hotspot- und Fixregeln sowie der HOME-Treffer [880,0,1280,80) bleiben erhalten.


### 5.2 Verbindliche Schriftmetriken

Die Grundschrift eines Presets gilt für alle in der Zeichenreferenz nicht eigens benannten Texte. Größe/Gewicht, Laufweite in px, horizontale Skalierung und Grundlinie sind folgende.

| Preset | Grundschrift 400/700 | Tempo bei x=640 | Einheit zentriert x=640 | Drehzahl links | Temperatur links |
|---|---|---|---|---|---|
| Amethyst | Manrope | Jost 241/400, −6, ×0,97, y417 | 29/400, −0,35, y477 | (50,349), 76/400, −1,6 | (997,332), 65/400, −1 |
| Clubsport | Inter | Barlow Condensed **Bold Italic** 258/700, −4, ×1,08, y417 | 29/700, −0,6, y477 | (50,359), Barlow Condensed 93/700, −0,7 | (1008,324), Barlow Condensed 76/700, −1 |
| Porzellan | DM Sans | DM Sans 224/700, −11, ×0,97, y408 | 29/400, −0,35, y476 | (49,360), 82/700, −3,4 | (990,335), 67/700, −2,6 |

- Ausschließlich die mittlere Clubsport-Zahl verwendet den echten kursiven Schnitt `BARLOW_BI`. Keine künstliche Scherung und kein FakeBold. Alle anderen Schnitte aufrecht. `Paint.setTextSkewX(0)`. Die in der Legacy-Ansicht gesetzten Schriftfeatures für diese Text-Paints nicht erben. Keine erzwungenen tabellarischen Ziffern in der Referenzansicht.
- Textanker im Anhang sind `txt` links, `right` rechts, `centre` mittig. Laufweite `paint.setLetterSpacing(trackingPx / textSizePx)`. Ausrichtung der Geschwindigkeit an den tatsächlichen eingefärbten Konturen des gesamten Strings. Metriken nach Schriftladen pro Design vorberechnen, einschließlich „—“, 0…300. `getTextBounds` mit linksbündigem Paint, Skalierung 1. Dann bei (640,baseline) horizontal mit `fitSpeedX(style,width)` skalieren und bei `−(bounds.left + bounds.right)/2f`, y=0 zeichnen. Maximalbreite 350 px, damit der rechte Rand ≤815 bleibt. Bei Bedarf subpixelgenau anhand der Testszene nachjustieren. Beim Warnen niemals den Mittelpunkt verschieben.
- Dezimaltrennzeichen Komma, Tausenderpunkt bei U/min, echtes Minus U+2212, fehlende Werte U+2014 in `text2`. Bei GPS-Quelle weiterhin „km/h · GPS“. Einheit nie auf den Wert drucken. Wo die feste Einheitenposition knapp wird, zuerst `unitX=max(SollX,inkRight+8)`, danach die Zahl so weit horizontal einpassen, dass Einheit und Zahl rechts vor der Grenze liegen. Endgrenzen für Drehzahl inklusive Einheit A/C/P = 394/380/396, Temperatur = 1238/1238/1230, Tank = 1238/1238/1150. Immer testen mit 0, 7, 88, 108, 188, 288, −59,9 °C, 8.888 U/min und 119 L.

## 6 · Drei eigenständige Instrumente

Die Algorithmen in Anhang B sind die numerische Zeichenvorlage für Text, Formen und Reihenfolge. Die folgenden Regeln machen daraus Live-Instrumente. Alle Primärfarben haben die komplette Tag-/Nacht-Entsprechung in Anhang A.

**Gemeinsam** gilt `u(v)=clamp(v/180,0,1)`. Die 180 ist nur das Skalenende. Zahlen darüber weiter ausgeben. Die drei neuen Skalen beschriften 0 bis 180 alle 20 km/h einschließlich Endwert. Der Legacy-Wert `BAND_LABEL_MAX=160` wird nicht global verändert. Die Spitzenposition wird immer aus dem ermittelten Tempo bestimmt. Bei ungültigem Tempo nur die inaktive Spur, keine Endmarke. Bei gültigen 0 km/h Zeiger am Ursprung und keine künstliche Füllstrecke. `CockpitStyle.Rail` je Design einmal anlegen. Er interpoliert 201 Stützpunkte, während das Referenzbild für jede durchgezogene Teilkurve 200 Segmente benutzt.

### 6.1 Amethyst

- Grundfläche vertikal #0C0B19 → #151227 → #111024 → #0C0B18. Drei elliptische Aufhellungen und unten links und rechts je 34 gespiegelte Bézierfäden. Geometrie in `filament(t,out)`, t=i/33. Alpha `0.075+0.18(1−t)³+0.15t³`, erste Linie 2 px, weitere 1 px, Farbverlauf zusätzlich mit seinem Stop-Alpha multiplizieren. Spiegelung um x=640. Darunter und darüber liegende Lasuren nach `amethyst()`. Linien statisch.
- Band `x=54+1172u`, `y=137+24(1−cos(2πu))`. Abgesenkte Mitte. Schichten von hinten (Y-Versatz, Breite, Farbe) = (+3,16,#050611AB), (+0.5,12,#9382A683), (0,9,#403A58). Füllung 9 px, horizontal x=44…784 über #9786EE, #C89BE9, #F4BBB1, #FFDCAB. Lichtkante y−3,4, Breite 1,25, #FFFFFF55. 91 Teilstriche alle 2 km/h. Im Livebild kleine Teilstriche bis zum Zeiger heller, im Beispiel i≤54. Die hervorgehobene Hauptzahl ist die unmittelbar links erreichte 20er-Stufe, in der Szene 100. Dafür nur die veränderten Ticks über eine transparente Teilfläche oder kleine vorberechnete Pfade zeichnen.
- Zeiger am tatsächlichen Kurvenpunkt, Drehung −0,08 rad = −4,584°. Sechseck #FFF0D4, Rand #2B1939 mit 1,65. Lokales Licht (rx=35,ry=29) #FFB98E6A → transparent. Einmal als kleiner transparenter Sprite mit Innenabstand erzeugen, gemeinsam mit Zeiger verschieben. Keine Laufzeitunschärfe.
- Trennbögen von (396,215) bzw. (970,215) nach y497 mit Kontrollpunkten (426,351) und (940,351), 1,3 px. Verlauf links (56,375), 300×88, Strich 3,8. Rechts Tankspur von (1007,454) bis (1227,454), 11 px rund. Endpunkt im Bild `1006+220f`, f=Füllanteil. Bei 0 nur leere Spur, ansonsten Endpunkt auf die Spur begrenzen. Marker Radius 7, Kontur 1. Den mehrfarbigen Füllverlauf über die aktive Strecke strecken.
- Vier einzelne Tasten ab y572, je 288×100, Radius 24. Schatten #0504126B mit Blur 9 und (0,5), Kontur 1,4, warme Oberkante 1,5. Icon (x+144,603), d=36. Titel zentriert bei (x+144,650), 23/400, −0,1.

### 6.2 Clubsport

- Vertikal #101216 → #080A0C → #0C0D10. Seitliche Maske mit 8×8-Muster aus zwei diagonal wiederholten Pixeln pro Zeile, #FFFFFF0A. Verlauf und Zuschnitt nach `clubsport()`. Schräge Außenlinien 1,25, Akzentabschnitte 3. Keine bewegte Textur, kein Schatten, kein Glow.
- Band `x=53+1174u`, `y=147+54·max(0,1−u/0.39)^2.1`. 90 Lamellen von jeweils 2 km/h. Für jede Lamelle a=i/90 und b=(i+0,78)/90 mit vier Punkten gemäß `blade(i,xy)`. Vertikal ±12 px, horizontal −3 bzw. +4. Inaktiv #373C42. Aktiv x=52…759, #DDA820 → #FFD326 → #FFE555. Bei 108 sind 54 Lamellen aktiv. Skalenstriche je 10 mit Beschriftung je 20, bis einschließlich der gerade erreichten 20er-Stufe in `text`, weiter rechts in `text2`.
- Dynamische Füllgrenze entlang der Schräglage durch den aktuellen Kurvenpunkt führen. In lokalen Koordinaten Δx, Δy gehört `Δx+(7/24)·Δy≤0` zur gefüllten Seite. Bei exakter Zweierschwelle ganze vorherige Lamelle und keine nächste, Anfang/Ende gesondert begrenzen. Die Warnfarbe nur innerhalb der Lamellen zeichnen, die Aussparungen bleiben offen. Möglich sind vormontierte Lamellenpfade plus eine dynamische Grenzlamelle. **Keine** 90 SVG-Strings pro Bild.
- Bei `m=x(u), n=y(u)` statt des festen Beispiel-y=147 den Strich mit lokalen Punkten (−7,+18), (+4,−18), (+9,−18), (−2,+18) und das Dreieck (0,+23), (−7,+32), (+7,+32) in `text` zeichnen. An der linken Kurve muss die Markierung der Höhe folgen.
- Verlauf (56,390), 300×88, gerade Segmente mit 3,8 px und einem 9×9-Endquadrat, Radius 1. Tank 20 Schrägbalken ab (993,431), Abstand 12,1, Breite 9, Versatz −6 bis y464. `round(20f)` aktive Balken. Skala 0, ½, 1.
- Vier Tasten mit zwei abgeschnittenen Ecken von 14 px gemäß Pfad in `clubsport()`, Kontur 1,25 und obere Kante 1. Akzentwinkel 2. Icon (x+60,622), d=38. Trenner x+100, y601…643, 1,2. Text links (x+122,631), 25/700, −0,5.

### 6.3 Porzellan

- Hintergrund #F7F6F1 → #F1F1E9 → #E8E8E0 und drei elliptische Aufhellungen. Trennlinien x408 und 952, y224…511, 1,3 px mit beidseitig auslaufendem Alpha. Keine zusätzliche Rahmenfläche um die Geschwindigkeit.
- Band `x=55+1170u`, `y=140+51(2u−1)²`. Schichten (+2,19,#FFFFFF), (−1,18,#C3CDC7), (0,15,#D3DFDA). 16 px aktive Skala mit runden Kappen, x=48…773 über #094A49, #006D61 und #05947C. 37 Teilstriche alle 5 km/h, Hauptstriche 2,3 px, Zehner 1,9, Rest 1,55. Laufender Keramikpunkt aus Radien 15/10/3,8 in #FFFFFF / #006B60 / #ECFBF8. Schatten #07382F50, Blur 7, Offset (0,3) nur am äußeren Kreis, als Sprite vorberechnen.
- Verlauf (56,380), 304×94, 4,5 px. Tankzahl links (990,488), 67/700, Laufweite −2,6. Vertikale Tankkapsel (1205,388), 20×111, Radius 10, Rand #FFFFFFAA mit 1,5 px. Fülloberkante `388+111(1−f)`, Höhe `111f`, r=min(10,Höhe/2), innerhalb der Kapsel clippen. Vertikaler Verlauf y388…500 #29AA88 → #007A6F. Bei 0 keine Restfüllung. Fünf Striche ab y392 alle 25,5 px.
- Eine durchgehende Leiste (40,572), 1200×100, Radius 35, Schatten #163E3324, Blur 17, Offset (0,6). Weiße Unterlage, Verlauf #FFFFFF → #F8F9F6, Kontur 1,3. Innentrenner x336,640,944, y595…649, Breite 1,5. Icons bei (x+66,622), d=34, runder Grund Radius 28. Titel links (x+112,631), 26/700, −0,5. Trotz gemeinsamer Fläche weiter vier separate Treffer.

### 6.4 Bedienleiste für alle drei Presets

Die vier bisherigen `TILES` bleiben exakt erhalten. Browser [40,572,328,672), Grokbot [344,572,632,672), YouTube [648,572,936,672), Apps [952,572,1240,672). Die 16-px-Zwischenräume sind nicht aktiv. `openTile(i)`, Zielwechsel, MAG-Sonderfall, Grok-URL, fehlendes Ziel → Picker, Apps → volles Raster Seite 0 unverändert. Keine zusätzliche Medienleiste, Navikarte oder App-Sperre.

Für die Presets im gedrückten Zustand die jeweilige Grundform innerhalb des Treffers mit `accent` bei 16 % Deckkraft überlagern, dann Icon und Text wieder voll deckend zeichnen. Bei Porzellan zusätzlich auf die gemeinsame Kapsel clippen. Beim Loslassen linear über die bestehenden 120 ms ausblenden. Bei Seitenwechsel sofort Fade löschen. Kein Versatz, keine Skalierung. Bei Eigen bestehendes Touch-Feedback behalten.


## 7 · Eine Messung, drei Darstellungen

### 7.1 Ablauf pro HOME-Bild

Die Datenarbeit in `Painter.draw`, `rpmBand`, `speed`, `load`, `history` und `right` nicht dreimal kopieren. Für die Presets einmal vorhandene Werte übernehmen und lediglich unterschiedliche Zeichenmethoden aufrufen. Eigen behält seinen bisherigen Pfad. Uptime für die bisherigen UI-Animationen, elapsedRealtime für die Datenfristen. Keine der Zeitbasen ineinander umrechnen.

```java
// In draw() genau ein Aufruf. Skizze, neue Zeichenmethoden sind zu ergänzen.
long nowE = SystemClock.elapsedRealtime();
LimitWarn.State ls = limitState(nowE);
LimitGate.Frame fr = ls.frame;
boolean over = fr.warning;
int signLimit = over ? fr.limit : ls.sign;
boolean showSign = CockpitStyle.signVisible(over, signOnlyOver(), signLimit);
boolean strong = over && overStrong();
int warnArgb = overColor();
if (ls.until > nowE) next = Math.min(next, ls.until - nowE + 5);
```

1. Hintergrund und inaktive Skalen aus dem Cache. Bei eigener Statuszeile die aktuellen Headerdaten zeichnen. `UpdateToast.takePending` nur in der bestehenden Vordergrundlogik. Keinen weiteren Aufruf durch Vorschau oder Miniaturen.
2. `Car.displaySpeed()` und `displaySpeedGps()` wie v2.5.12. Keine Extrapolation für GPS. Bei gültigem CAN, animate=true und gültigem `Live.speed.at(nowE)` diesen Wert rein visuell nutzen. Bestehende `spHyst=hyst(spHyst,sp,1f,0.3f)` und die Prüfung auf fehlende Werte erhalten. Bei Warnung das gemessene `fr.speed` für Digit und Bandende verwenden. Ohne Warnung und mit vorhandener Messung bei `fr.limit>0 && fr.speed<=fr.limit` die Animation nach oben auf `fr.limit` begrenzen. Niemals aus einem animierten Wert eine Warnung erzeugen. Bei Messausfall keine Eigenprognose fortschreiben.
3. Aktivstrecke, Überschreitungsabschnitt, Limitmarke und aktuellen Zeiger in dieser Reihenfolge malen. Danach Ziffer, Einheit, Warnstrich und Schild aus genau demselben `ls`. Gleiche Zeichenbefehle für Hardware-Canvas und Offscreen-Canvas, getrennte veränderliche Objekte.
4. Links RPM, darunter 30 Sekunden, mittig Last, rechts Außentemperatur und Füllstand. Tasten samt Touch-Feedback und ggf. Version. Keine erneute Filterfortschreibung aus einem Zeichenzweig. Die vorhandenen Rückgabewerte für Animation und nächstes Redraw zusammenführen.

### 7.2 Warnlogik und Schalter

**Einzige Freigabe ist `fr.warning`.** Keine zweite Schwelle, kein Render-Debounce, kein Persistieren eines früheren Limits. In der Basis rundet `LimitGate` echte Werte mit Math.round. Ein erstmaliges +1 braucht eine weitere eigenständige Probe frühestens 300 ms nach Beginn. Ab +2 sofort bei gültiger Freigabe. Bereits aktive Warnung bleibt bei +1 aktiv, bis der Filter sie zurücknimmt. Gleicher Zeitstempel, erneutes Zeichnen oder eine Animation sind kein zweiter Nachweis. Bei ≤Limit erlischt die Warnung sofort. Quellenwechsel, Ablauf, Streckenbruch und Gültigkeit entscheidet ausschließlich der Bestandscode. Ein von `ls.signHeld` gehaltenes Schild liefert keine Warnberechtigung.

| `fr.warning` | Schalter | `ls.sign` | Ergebnis |
|---|---|---|---|
| false | Schild ein | >0 | neutrales Schild inklusive Herkunft, auch bei Gleichheit |
| false | Schild ein | ≤0 | nichts |
| false | Nur drüber | beliebig | nichts |
| true | beide | beliebig | Schild mit `fr.limit`, Delta `fr.excess` und Warnmarkierung |

Wenn das Limit wechselt, das neutrale Schild an `ls.sign` und die Warnung ausschließlich an das aktuelle Frame binden. Bei nicht bestätigtem +1 darf die Zahl 121 lauten, ohne eine aktive Warnung vorzutäuschen. Die Einstellung Deutlich beeinflusst niemals die Normal- oder Neutralansicht.

| Element | Neutral | Dezent | Deutlich |
|---|---|---|---|
| Digit und km/h | `text` und `text2` | `text` und `text2` | beide in `warnArgb` |
| Schild | Mitte (884,372), Außenkreis r44 #D53339, Innenkreis r36 #FFFFFF | gleich | gleich |
| Ziffer im Schild | #14181B, Roboto Bold, L≥100 Größe 32 Grundlinie 383, sonst 40 Grundlinie 386 | gleich | gleich |
| Zusatzring | keiner | r51, Strich 3 | r54, Strich 7 |
| Unterstrich | keiner | [609,439,671,443) | [609,437,671,445) |
| Zusatztext x884 | „OSM“ bzw. „OSM ·“ bei held, Roboto 400/18, y445, `text2` | „+N“, Roboto 700/21, y450 | „+N“, Roboto 700/26, y455 |
| Band über Limit | keines | A/P Alpha 150, C Alpha 168 | Alpha 255 |
| Marke an L | keine | 3 px | 3 px |

Zusatzring, Strich, Delta und Bandabschnitt nutzen die gewählte globale Warnfarbe. Farbe des äußeren Verkehrszeichens bleibt immer rot. Falls `ls.zone` und Schild sichtbar, „Zone“ mittig bei x884 in Roboto 400/18, `text2`. Basislinie 469 wie im Bestand, bei Deutlich mit Delta für ausreichenden Abstand **479**. Die Ergänzung ändert ausschließlich die Textposition für diese Kombination. Kein OSM-Text bei aktivem Delta. Keine Animation, Audio-Ausgabe oder flächige Warnblende.

| `over_color` | Nacht | Tag |
|---|---|---|
| 0 Rot | #FF453A | #D70015 |
| 1 Gelb | #FFD60A | #9A7400 |
| 2 Magenta | #FF2D92 | #C2006B |

Bei Rot die kleine 3-px-Marke auf dem Band wie in der Bildvorlage in #D53339 zeichnen. Bei Gelb und Magenta folgt auch diese Marke `warnArgb`. Der eigene Farb-Picker kann die Warnfarbe nicht ersetzen. Bandmarke nur bei `over && fr.limit > 0 && fr.limit <= 180`. Halbe Länge um y(L) für Amethyst 9,5, Clubsport 16, Porzellan 13 px. Der eingefärbte Abschnitt folgt der echten Spur ausschließlich von `u(fr.limit)` bis `u(fr.speed)`. Kein Vollrechteck. Amethyst Strich 9, Porzellan 16, je gerade Enden. Clubsport maskiert die betroffenen Lamellen anteilig. Bei leeren Intervallen überspringen, bei Limit über Skalenende bleiben Zahl, Schild, Delta und Strich erhalten. Bei inaktiver Warnung keine Reste im Cache, auch wenn `ls.sign` weiterhin positiv ist.

### 7.3 Drehzahl und 30-Sekunden-Verlauf

- `Car.g2show() && Car.rpm>=0`, bei Animation `Live.rpm.at(nowE)` mit Rückfall auf `Car.rpm`. `hyst(rpmHyst,rpmVis,10f,6f)` beibehalten, bei ungültig „—“. Einheit an den oben definierten Grundlinien.
- Vorhandene `Car.rpmLog.copy(nowE−31500,hT,hV)`, zeitbasierte X-Position `x0+w·(1−AlterMs/30000)`, Höhe `y0+h·(1−clamp(rpm/7000,0,1))`. Auf das sichtbare Zeitfenster clippen. Mindestlücke 1500 ms wie bisher dynamisch über die Abstandsstatistik erweitern. Pro zusammenhängendem Abschnitt neue Kontur im wiederverwendeten Path beginnen und Fläche nur bis zum eigenen Abschnittsende schließen. Lücken niemals mit einer Linie oder erfundenen Nullpunkten auffüllen.
- Clubsport verbindet linear. Die anderen beiden nutzen die kubischen Kontrollpunkte aus `history()` in Anhang B. Bei unregelmäßigen Proben die Kontrollpunkte auf das lokale X-Intervall und die lokalen Y-Extrema begrenzen. Einzelprobe als Punkt r1,75. Aktuellster Punkt nur bis `Car.SHOW_1HZ`, außerhalb des Flächenclips, mit Freistellung wie im Bild. Leere Historie → nur Raster und Achsentexte.
- Bei ansonsten ruhendem Bild 1 px pro 100 ms für 300 px, 1 px pro rund 99 ms für 304 px, Eigen 82 ms. Nicht 60 Neuberechnungen je Sekunde erzwingen. Szenenprobe im Anhang benutzt 46 feste Punkte und eine gespreizte Darstellung mit `(rpm−1400)/2700`. Diese Stauchung ausschließlich im visuellen Referenztest verwenden. Im Livebild bleibt die 7000er-Skala erhalten.

### 7.4 Lastzeile, Außentemperatur und Tank

Last bei y526. Nm rechts an (478,536), Einheit links (485,536). kW rechts an (804,536), Einheit links (811,536). Ziffern 32/700 mit −0,8, Einheiten 21/400. „Schub“ (536,555) und „Zug“ rechts (750,555), 17/400. Längere kW-Zahl in x=754…804 horizontal einpassen. Balken x539…747, Nullmarke `z=584.76`. Visuelle Schubfarbe `t.hint`, Zugfarbe wie `loadRow()`. Schub nach links, Zug nach rechts. Negatives Vorzeichen bleibt sichtbar.

```text
positive Last    end = z + (747 − z) × min(1, tqVis / maxTq)
negative Last    end = z − (z − 539) × min(1, −tqVis / 80)
```

`Torque.valid()`, NaN-Prüfung, Startwert maxTq=160 und laufende Maximalwertpflege, bisherige Hysterese sowie Zeitkonstante 0,22 s beibehalten. Der alte Kommentar mit 90 ms ist nicht der implementierte Wert. Bei ungültiger Quelle „—“, Füllung gemäß Bestandslogik zur Ruhe bringen. Die Referenz zeichnet 73 % Zug als Gestaltungsbeispiel, niemals als live aus 106 Nm abgeleiteten Festwert.

Temperatur nur mit `Car.g2show()` und −60 < T < 80, eine Nachkommastelle. Tank in Litern nur bei gültigem G2 und 0 ≤ fuel < 120. `tankCapacity()` verwenden, keine hart kodierte Golf-Tankgröße. Füllung nur bei cap>0 und fuel≤cap+3. Vorhandene Interpolation 450 ms, `e=1−(1−u)²`, bei Zielwechsel vom aktuellen `tankVis` starten. Bei ungültiger Kapazität aber gültigen Litern nur die Zahl, keine scheinbar leere Gauge. Bei ungültigen Litern „— L“ und leere, gedimmte Grundspur ohne Marker oder aktive Zellen. Bei echten 0 „0 L“. In den neuen Designs ersetzen die drei dargestellten Gauges den Flüssigkeitsbehälter, kein zweiter Tank. Eigen behält unverändert die vorhandene Schwapp-Physik.


## 8 · Einbau der Schriften und Hilfsklassen

### 8.1 Buildgrenzen

[core/build.sh](https://github.com/ChristianHohlfeld/k706-system/blob/fab117d86fb56fa5f453727b5517f9e58a23b4fd/core/build.sh), [ops/ci-build.sh](https://github.com/ChristianHohlfeld/k706-system/blob/fab117d86fb56fa5f453727b5517f9e58a23b4fd/ops/ci-build.sh) und der Release-Workflow kompilieren `core/src/local/k706/guard/*.java` mit Java-8-Syntax. Der vorhandene Link-Schritt übergibt das Manifest ohne ein Asset-Verzeichnis. Die Quelldateien unter `java/` können direkt in dieses Java-Paket übernommen werden. Keine zusätzliche Android-Bibliothek nötig. Die mitgelieferten Java-Klassen besitzen keine Android-Abhängigkeit, der folgende Adapter gehört in den Android-Code.

- `CockpitStyle` und `CockpitColors` sind reine Rechenhilfen. Nur mit den IDs 1…3 Geometrien anfordern. Bei Eigen den bisherigen Pfad aufrufen. `CockpitStyle.Rail.atX/atY` nur mit gültigem normiertem Wert aufrufen. Die Stützpunkte und die Puffer für `filament` und `blade` sind pro Painter lokal.
- `CockpitTypeData.java` hat 272111 Bytes. Die Quelle enthält die verkleinerten TTF-Schnitte als komprimierte Daten und `NOTICE` mit den Lizenztexten. Lizenztexte unter `lizenzen/` mit den Schriften beibehalten, bei Weitergabe mitliefern und `NOTICE` im Build behalten. Der geänderte Familienname hat das Präfix „K706“. Nur feste HOME-Beschriftungen und Messzahlen damit zeichnen. System-Roboto weiter für fremde App-Namen, frei eingebbare Inhalte, Diagnosen und beliebige Unicode-Zeichen einsetzen.
- Die Repository-Prüfung begrenzt einzelne Dateien auf 300000 Bytes und schließt insbesondere PNG, ZIP, JAR und kompilierte Klassen aus. `bilder/`, `Editor.png`, Referenzrenderer und ZIP bleiben außerhalb des App-Repos. Den Hosttest mit `java.awt.Font` nie in `core/src/local/k706/guard/` ablegen. Keine Änderungen an CI oder Release-Workflow vornehmen.

| Konstanten | Einsatz |
|---|---|
| `MANROPE`, `MANROPE_B`, `JOST` | Amethyst Grundschrift, Fett, Tempo |
| `INTER`, `INTER_B`, `BARLOW_B`, `BARLOW_BI` | Clubsport Grundschrift, Fett, Instrumente, kursives Tempo |
| `DM`, `DM_B` | Porzellan Regular und Bold |
| `ROBOTO`, `ROBOTO_B` | Referenzschrift für Schild, OSM, Zone und Delta |

### 8.2 Android-Adapter

Auf einem einzelnen Hintergrund-Executor einmal je benötigtem Schnitt entpacken. Beim Öffnen des Editors die noch fehlenden Schnitte im Hintergrund ergänzen. Keine Arbeit mit Dateien oder Base64 aus `onDraw`. Privaten gerätegeschützten Cache verwenden. Keine Downloads oder externen Schriftpfade.

```java
// In eine neue Klasse im Paket local.k706.guard oder in den Painter einfügen.
// Verwendet android.graphics.Typeface und android.content.Context.
static Typeface readFace(Context app, int id)
        throws java.io.IOException, java.util.zip.DataFormatException {
    byte[] bytes = CockpitTypeData.inflate(id);
    java.io.File dir = app.createDeviceProtectedStorageContext().getCacheDir();
    if (dir == null) throw new java.io.IOException("No app cache");
    java.io.File file = java.io.File.createTempFile("k706-font-", ".ttf", dir);
    try {
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(file)) {
            out.write(bytes);
        }
        return Typeface.createFromFile(file);
    } finally {
        if (!file.delete()) {
            android.util.Log.w("K706Dash", "Font cache cleanup pending");
        }
    }
}
```

Anwendungskontext statt Activity halten. Immutable Veröffentlichung der fertigen Typeface-Gruppe auf dem UI-Thread, Font-Generation hochzählen, Textmetriken und Layer genau einmal aktualisieren. Bei IOException, DataFormatException oder RuntimeException einmal protokollieren, bis zur nächsten expliziten Initialisierung passende Systemschrift verwenden. Keine Endlosschleife. Fehlende Kursivschrift als einzige Ersatzlösung über System-Condensed Bold Italic. Die Rückfallebene verändert weder Prefs noch die Warnberechtigung. Der Beispieladapter erfordert noch einen Android-Buildtest.

Android-Referenzen für die Umsetzung sind [Typeface.createFromFile](https://developer.android.com/reference/android/graphics/Typeface#createFromFile(java.io.File)), [Paint.setLetterSpacing](https://developer.android.com/reference/android/graphics/Paint#setLetterSpacing(float)), [Base64](https://developer.android.com/reference/java/util/Base64) und [Rendering-Zeiten](https://developer.android.com/topic/performance/issues/render).

## 9 · Renderbudget und Cache

**Ziel** sind 60 Bilder/s bei einem 60-Hz-Display und aktiver Bewegung, entsprechend 16,67 ms Gesamtzeit je Frame. Bei anderer realer Frequenz ein Bild je verfügbarem VSync anstreben und Ist-Hz separat ausweisen. Keine CPU-Governor-Änderung. Das folgende Budget ist eine Abnahmevorgabe für das Gerät.

| Bestandteil | Zielwert / Verhalten |
|---|---|
| CPU-Zeit `p.draw` warm | p95 ≤ 6 ms, p99 ≤ 10 ms, GPU und Komposition separat prüfen |
| Frameabstand bei durchgehender Animation | p95 ≤ 1,2 × tatsächliche VSync-Periode, also ≤20 ms bei 60 Hz. Verpasste Frames unter 1 % je Messfenster. |
| HOME-Hintergrund | 1280×720 ARGB_8888 = 3 686 400 B |
| Transparentes aktives Band | 1280×320 ARGB_8888 = 1 638 400 B |
| Zusammen im stabilen HOME | 5 324 800 B ≈ 5,08 MiB, plus kleine Marker, Typen und Pfade. Nur ein aktives Paar. |
| Auswahlbilder | maximal 8 × 256×144 ARGB_8888 = 1,125 MiB, nur bei geöffnetem Editor |
| Wechsel | Höchstens ein zusätzliches Paar während des Aufbaus. Kein dauerhafter Stapel aller sechs Vollbilder. |
| Neue Allokationen der Preset-Zeichnung | Im warmen, unveränderten Frame 0 neue Bitmaps, Shader, Fonts, Paths, Arrays, Listen oder Stringformatierungen. Nur bei echter Wert- oder Konfigurationsänderung neue Daten vorbereiten. |

### 9.1 Layeraufteilung

1. **Statischer Layer** mit Hintergrund, Texturen, Lichtlinien, festen Trennlinien, inaktiver Bandspur, Teilstrichen, Grundbeschriftungen, Verlaufsgitter, festen Labels und Kacheln in Ruhe. Version nur mit korrektem Cache-Schlüssel. Kein Logo, kein Messwert, kein Warnelement und keine Zustandsanzeige in die Fläche backen.
2. **Akzent-Layer** mit kompletter aktiver Skala in finaler Farbe und transparenten Zwischenräumen. Im Frame gezielt entlang der Fortschrittsgrenze clippen. Runde Kappen der durchgezogenen Bänder mit vorberechneter Farbe am Endpunkt ergänzen, soweit nicht vom Marker verdeckt. Veränderte Tick- oder Zahlenfarbe ohne Erneuern des gesamten Layers auflegen.
3. **Dynamisch** bleiben Messwerte, Zeiger, Verlauf, Last, Füllstand, Warnung, Zustandsicons, Logo, Toast und Touch. Vorberechnete Füllshader mit wiederverwendeter lokaler Matrix auf Länge bringen. Kurvenpfade und Rechtecke wiederverwenden. Bei null Länge keine singuläre Matrix erzeugen. Marker als kleine lokale Sprites mit transparentem Rand. Keine dynamischen Schatten, großen Masken, `saveLayer` über den ganzen Screen, SVG-Parser oder Vollbild-Filter.
4. **Zeichenobjekte** pro Painter halten. Vorbereitete, unveränderliche Typeface-Objekte dürfen geteilt werden. `Paint`-Zustand separat setzen oder dedizierte Paints verwenden. `Canvas.restore()` setzt Paint-Shader, Alpha, Kappen und Laufweite nicht zurück. `save/restoreToCount` bei jeder Transformation paaren. Keine parallele Nutzung desselben veränderlichen Canvas, Path oder Paint durch HTTP und UI.
5. **Cache-Schlüssel** mindestens (Design-ID, Licht, wirksame Legacy-Palette bei Eigen, Geometrieversion, Schriftgeneration, Versionstext). `layerPal==t` allein genügt im allgemeinen Fall nicht. Neue Generation bei wirksamer Änderung. Logo, Warnstil, Warnfarbe, Schild, Uhrzeit und Messdaten sind dynamisch. Sie lösen nur ein Redraw aus. Kein Vollbildaufbau je HSV-Move, solange der Editor sichtbar ist.
6. **Wechsel** im Hintergrund mit eigenem Canvas und isoliertem Zeichensatz vorbereiten. Generation vor der Übernahme abgleichen und veraltete Ergebnisse ignorieren. Nur vollständige Paare auf dem UI-Thread wechseln. Bis zur Fertigstellung konsistent alte Darstellung oder neue vereinfachte Grundfläche mit aktuellen Live-Daten anzeigen. Warnung immer weiterzeichnen. Beim ersten Frame und nach Speicherdruck muss ein unmittelbarer leichter Zeichenpfad ohne Dekoration funktionieren. Kein Recycling noch benutzter Bitmaps. Keine Warteoperation im UI-Thread.
7. **Offscreen** `animate=false`, kein Fortschreiben des Live-Painters, keine Rückschreibung in Prefs. Für `/dash.png?theme=day` und `?theme=night` die jeweilige Slot-ID trotz `forced` auflösen. Bei `mode=theme` denselben Editor mit passendem Licht anzeigen. Die existierende lokale `previewLimit`-Logik bleibt ausschließlich im Offscreen-Painter. Kein neuer Netzwerkzugriff fürs Design.

### 9.2 Scheduling

`onDraw` Z. 83–98 und `Painter.draw` Z. 389–430 behalten die ereignisgesteuerte Struktur. `postInvalidateOnAnimation()` nur bei laufender Animation, Messwertänderungen weiter über `dataChanged`. Sonst frühester Termin für Uhr, Historie, Gültigkeit oder Warnablauf. `ls.until−nowE+5` bei aktiver Frist beibehalten. Versteckte View stoppt. Keine dauernde 60-Hz-Schleife für statische Flächen und keinen separaten Thread für einen künstlichen Zeigerschwung.

Im vorhandenen Pfad fallen unter anderem `new float[s.length()]`, Trefferarrays, Lambdas, Formatierung und die Meldungslisten auf. Bei der Preset-Implementierung feste Puffer, vorberechnete Texte für Geschwindigkeiten, wiederverwendbare Treffer und geänderte Statusstrings verwenden. Vorhandene Diagnosemessung und Filtersemantik nicht verändern. Im Unterseitenpfad ein altes `fadeTile` nach Navigation explizit löschen, sonst kann der Animationszweig trotz ruhender Seite dauerhaft aktiv bleiben.

## 10 · Reihenfolge für Claude und Abnahme

### 10.1 Umsetzung in fünf Schritten

1. Auf dem festgelegten Stand zuerst Legacy-Ansicht und Prefs vor der Änderung dokumentieren. Neue Getter und Slotwahl ergänzen, Hosttest ausführen. Ohne die beiden neuen Schlüssel muss das bisherige Bild unverändert bleiben.
2. `DESIGNS` inklusive Touch, Entwurf, Abbruch, Übernahme und Reset verkabeln. Vor dem Einbau der Grafik Moduswechsel, beide Eigen-Slots und globale Schalter testen.
3. Schriften laden und sechs Profile statisch vorbereiten. `palette`, `forced` und Cache-Invalidierung zusammenführen. Erst das statische Layout und die skalierte Vorschau, danach Messwerte integrieren.
4. Genau einen Warnzustand konsumieren. Gemeinsamen Laufzeitpfad für Zeit, Tempo, RPM, Last, Tank und Meldungen verwenden. Presetabhängige Geometrie und dekorative Zeichnung davon trennen.
5. Bildvergleich, Prefs-Regressionen, Android-Build und Leistung prüfen. Als Abschluss Diff der gesperrten Dateien gegen den Basiscommit kontrollieren. Kein Versionswechsel, Release, automatisches Deployment oder CAN-Test ist Bestandteil dieses Entwurfspakets.

### 10.2 Prüftabelle

| Fall | Eingabe oder Aktion | Erwartung |
|---|---|---|
| Bestand | Beide neuen Schlüssel fehlen, accent=7, eigener ARGB, surface=3, Logo aus, Gelb, Nur drüber, Deutlich | Identische Auswahl und Darstellung von Eigen. Kein Schreibvorgang beim Start. |
| Neuinstallation | Leere Prefs | Eigen/Eigen, Auto, alter CRT-Grün-Default, Logo an, Rot, Dezent, Schild ein. |
| IDs | −1, 4, falscher Typ je Slot | Nur betroffener Slot wird wie Eigen gelesen. Kein Crash. |
| Auto | Tag Porzellan, Nacht Amethyst, Konfiguration NO → YES → NO | Sofort nach Umschaltung passende Geometrie und Farben. Werte und Filter laufen weiter. |
| Manuell | Hell bzw. Dunkel erzwingen und Systemmodus wechseln | Erzwungener Modus bleibt. Bei Auto wieder Systemmodus. |
| Speichern | Entwurf ändern, einmal abbrechen, einmal übernehmen, Prozess neu starten | Nur bestätigte Auswahl überlebt. Keine Änderung von theme, accent, surface oder globalen Schaltern. |
| HSV | Bei aktivem Tagespreset H, S und V bis zu beiden Enden ziehen | Tag wechselt auf Eigen, accent=7, andere Slot-ID unverändert. Späteres Auswählen eines Presets überschreibt den gespeicherten Wert nicht. |
| Gesten | Auf Nacht-Miniaturen bei y=440/500/560 tippen. Back oder Home während Druck. Wiederholung bei sysTop>0. | Kein HSV-Schreibvorgang, keine Doppelaktion, keine aktive unsichtbare Taste, kein ewiger Fade. |
| Logo | Global aus/an, Hinweis, Update und kritische Meldung einzeln und zusammen | Emblem korrekt zentriert oder ganz weg. Bisherige Prioritäten und Überblendung. |
| Unter Limit | 119/120 und 120/120 | Kein Warnfarbanteil. Neutral nur bei Schild ein. |
| Grenze | 121/120 einmal, identische Probe wiederholt, dann frische Bestätigung nach ≥300 ms bei gültiger Frist | Erst die bestätigte Warnung zeigt +1. Keine Aktivierung durch Renderframes. |
| Sofort / Ende | 122/120 → 120/120 → 119/120 | Sofort +2, dann im nächsten Frame komplette Warnung aus. |
| Datenverlust | CAN → GPS, kein Fix, auslaufendes `ls.until`, held, Zone, Quellen- oder Limitwechsel | Kein altes Delta, kein neues Filterverhalten, neutrale Quelle gemäß `ls`. |
| Farbe und Breite | 3 Designs × 2 Lichtmodi × 3 Warnfarben × 2 Warnstile × 2 Schildmodi | 72 Kombinationen prüfen, jeweils unterhalb, bei und über dem Limit. Keine Verschiebung der Tempozahl. |
| Extremwerte | 0, fehlend, 180, 181, 250, 300 km/h. L=180 bzw. 200. Temp −59,9. Tank 0, unbekannte Kapazität, Ausfall. | Band sauber begrenzt, Zahl lesbar, keine falsche Null, kein übermaltes Schild. |
| Historie | Probe, Lücke, neue Probe, 30 s ohne Proben | Keine Verbindung über Lücken, keine künstliche Historie oder stehen gebliebener Endpunkt. |
| Apps | Alle vier Ziele, nicht installiert, Auswahl, mehrseitiges Grid und Zurück | Identische Bedienung wie v2.5.12. Keine Sperren. |
| Reset | Standard nach mehreren Änderungen | Bestehender Reset plus Löschen beider neuer Schlüssel. Ziele, Tankkapazität und sonstige Prefs unverändert. |
| Vorschau | Vordergrund hell, parallel `/dash.png?theme=night` und `/dash.png?mode=theme&theme=day` | Kein Flackern im Vordergrund und keine Mutation der aktiven Werte oder Warnung. |

### 10.3 Bild- und Leistungstest

- Für den reinen Bildtest genau die Szene im Anhang B verwenden. 17:42, O 96°, 14,2 V, 108 km/h, 3.420 U/min, 106 Nm, 38 kW, 8,5 °C, 38/55 L. Gesundheitsstatus wie im Renderer. Fixe Werte nur in der Testumgebung. Die vorhandene HTTP-Vorschau mit `limit=100` verwendet aktuelle echte Geschwindigkeit und umgeht die zeitliche Filterfreigabe. Sie ist kein Test für LimitGate.
- `Normal`, `Neutral`, `Dezent` und `Deutlich` in beiden Lichtmodi für alle drei Presets vergleichen. In der Testszene ohne Systemleiste 1280×720 prüfen. Toleranz für geometrische Anker ±1 px, Schriftgrundlinien und optische Mitte ±2 px. Farben in deckenden Vollflächen ±2 pro RGB-Kanal. Kantenglättung und Schatten separat visuell abgleichen. Unterschiedliche Rasterizer müssen nicht binär identisch sein. Bei Live-Tests den Bereich von Last und Verlauf entsprechend den echten Daten beurteilen.
- Je Design und Licht 15 s aufwärmen, dann 60 s ununterbrochene Bewegung in reproduzierbarer Testwiedergabe auf dem K706, danach 30 s Stillstand. Zusätzlich 20 Tag/Nacht-Wechsel und mehrfaches Öffnen/Schließen des Editors. Keine Fahrt und keine Schreibzugriffe auf den Fahrzeugbus für den Test erforderlich.
- In `/state` pro Messfenster `workP95Ms`, `workP99Ms`, `frameGapP95Ms` sowie Anfangs- und Endstand von `framesTimed` und `framesMissed` dokumentieren. Anteil = 100 × ΔframesMissed / ΔframesTimed, bei Nenner null als „keine Messung“ ausweisen. Die interne Schwelle beträgt 25,9 ms, die Perzentile beziehen sich auf rollende Fenster. Ergänzend Android-Framestats bzw. Systemtrace für echte Präsentationszeiten und GC prüfen. Bei Stillstand keine Endlosschleife und nach Schließen des Editors kein stetiger Speicheranstieg. Ein 60-fps-Nachweis setzt den Test auf der Headunit voraus.

### 10.4 Paket verwenden und verifizieren

Der ZIP-Inhalt ist eine Arbeitskopie für den Entwurf. Die eigenständige Markdown-Datei ist mit der gleichnamigen Datei im ZIP identisch. `SHA256SUMS` umfasst alle Dateien außer der Prüfliste selbst.

```bash
# Im entpackten Paket, Linux mit JDK und sha256sum
bash test/pruefen.sh

# Optional in diesem separaten Verzeichnis für die erneute PNG-Erzeugung
npm install --no-save --package-lock=false @napi-rs/canvas@0.1.100
node referenz/render.cjs rendered
bash test/pruefen.sh --render
```

Der Test mit `--render` fordert identische PNG-Dateien und wurde mit Node 24 unter Linux vorbereitet. Andere native Bibliotheken oder Encoder können abweichende Bytes liefern. Die 24 Bilder im Paket sind dann weiterhin die visuelle Referenz. Für die App ist weder Node noch npm erforderlich.

**Prüfstand des Entwurfspakets.** Die sechs freigegebenen PNGs wurden mit den eingebetteten Schriftschnitten bytegleich nachgebildet. Die drei Java-Hilfsklassen wurden auf der Host-JVM mit Java-8-Sprachziel kompiliert. Der Hosttest prüft die Auswahl, die Geometrie, Farb- und Warnhilfen und alle elf Schnitte. Separat liefen die vorhandenen Tests des unveränderten Basisstands für LimitGate und SpeedLimit mit 31.676 und 49 Prüfungen, für Android-Abhängigkeiten mit lokalen Test-Doubles. Es liegt kein integrierter APK-Build und kein Messwert vom K706 vor.


## Anhang A · Alle Farbzuordnungen

Die Einträge sind pro Design gerichtet. In der freigegebenen Grundansicht bleiben die Ausgangsfarben unverändert. Für das jeweils andere Licht wird pro `col(...)`-Aufruf genau einmal die zugehörige Ersatzfarbe verwendet. Keine mehrfache Anwendung. Das letzte Byte in CSS ist die Deckkraft. Die beiden Java-Spalten sind direkt verwendbare 32-Bit-ARGB-Werte. Die Spalten α geben die unmultiplizierten Deckkräfte von 0 bis 255 an. Wo der Zeichenbefehl zusätzlich eine globale Deckkraft setzt, wird diese multipliziert. Die Warnrot-Werte sind die Referenz für die globale Einstellung Rot. Abschnitt 7.2 hat bei der tatsächlichen Warnfarbwahl Vorrang.

### Amethyst · Nacht → Tag

| CSS Nacht | CSS Tag | α Nacht | α Tag | Java Nacht | Java Tag |
|---|---|---:|---:|---|---|
| `#FCF8FC` | `#241D38` | 255 | 255 | `0xFFFCF8FC` | `0xFF241D38` |
| `#CBC3D9` | `#534964` | 255 | 255 | `0xFFCBC3D9` | `0xFF534964` |
| `#565067` | `#AF9FB9` | 255 | 255 | `0xFF565067` | `0xFFAF9FB9` |
| `#FFD6A8` | `#8B4F2C` | 255 | 255 | `0xFFFFD6A8` | `0xFF8B4F2C` |
| `#251A34` | `#FBF7FF` | 255 | 255 | `0xFF251A34` | `0xFFFBF7FF` |
| `#4B425E` | `#CBC1D8` | 255 | 255 | `0xFF4B425E` | `0xFFCBC1D8` |
| `#FF453A` | `#D70015` | 255 | 255 | `0xFFFF453A` | `0xFFD70015` |
| `#0C0B19` | `#F1EDF8` | 255 | 255 | `0xFF0C0B19` | `0xFFF1EDF8` |
| `#151227` | `#FAF7FC` | 255 | 255 | `0xFF151227` | `0xFFFAF7FC` |
| `#111024` | `#F2EDF7` | 255 | 255 | `0xFF111024` | `0xFFF2EDF7` |
| `#0C0B18` | `#E9E3F0` | 255 | 255 | `0xFF0C0B18` | `0xFFE9E3F0` |
| `#423461A6` | `#D4C6EE99` | 166 | 153 | `0xA6423461` | `0x99D4C6EE` |
| `#3824599C` | `#E4D9F599` | 156 | 153 | `0x9C382459` | `0x99E4D9F5` |
| `#30244AA8` | `#EAD9EF98` | 168 | 152 | `0xA830244A` | `0x98EAD9EF` |
| `#5B457C10` | `#765AA214` | 16 | 20 | `0x105B457C` | `0x14765AA2` |
| `#AC83EB28` | `#9E72DD33` | 40 | 51 | `0x28AC83EB` | `0x339E72DD` |
| `#09081700` | `#FCF8FF00` | 0 | 0 | `0x00090817` | `0x00FCF8FF` |
| `#FFC29D` | `#8A441B` | 255 | 255 | `0xFFFFC29D` | `0xFF8A441B` |
| `#CA91D9` | `#773171` | 255 | 255 | `0xFFCA91D9` | `0xFF773171` |
| `#C992FD` | `#7349A1` | 255 | 255 | `0xFFC992FD` | `0xFF7349A1` |
| `#6356C500` | `#4A37A900` | 0 | 0 | `0x006356C5` | `0x004A37A9` |
| `#CBC0FF80` | `#7759A981` | 128 | 129 | `0x80CBC0FF` | `0x817759A9` |
| `#9E75E390` | `#8F63BD90` | 144 | 144 | `0x909E75E3` | `0x908F63BD` |
| `#D491C57D` | `#A25B957D` | 125 | 125 | `0x7DD491C5` | `0x7DA25B95` |
| `#E4B47F00` | `#80442200` | 0 | 0 | `0x00E4B47F` | `0x00804422` |
| `#9565EE31` | `#976AEA31` | 49 | 49 | `0x319565EE` | `0x31976AEA` |
| `#C46ACA30` | `#C46ACA32` | 48 | 50 | `0x30C46ACA` | `0x32C46ACA` |
| `#100D1C00` | `#ECE5F400` | 0 | 0 | `0x00100D1C` | `0x00ECE5F4` |
| `#0D0B19CC` | `#EDE6F4CC` | 204 | 204 | `0xCC0D0B19` | `0xCCEDE6F4` |
| `#0D0B19FF` | `#EDE6F4FF` | 255 | 255 | `0xFF0D0B19` | `0xFFEDE6F4` |
| `#050611AB` | `#FBF8FFED` | 171 | 237 | `0xAB050611` | `0xEDFBF8FF` |
| `#9382A683` | `#846F9A78` | 131 | 120 | `0x839382A6` | `0x78846F9A` |
| `#403A58` | `#C5B9CF` | 255 | 255 | `0xFF403A58` | `0xFFC5B9CF` |
| `#9786EE` | `#6850BB` | 255 | 255 | `0xFF9786EE` | `0xFF6850BB` |
| `#C89BE9` | `#8657AC` | 255 | 255 | `0xFFC89BE9` | `0xFF8657AC` |
| `#F4BBB1` | `#B9626B` | 255 | 255 | `0xFFF4BBB1` | `0xFFB9626B` |
| `#FFDCAB` | `#9F511D` | 255 | 255 | `0xFFFFDCAB` | `0xFF9F511D` |
| `#FFFFFF55` | `#FFFFFF67` | 85 | 103 | `0x55FFFFFF` | `0x67FFFFFF` |
| `#DDC6E1` | `#725979` | 255 | 255 | `0xFFDDC6E1` | `0xFF725979` |
| `#BFA9D7` | `#77558F` | 255 | 255 | `0xFFBFA9D7` | `0xFF77558F` |
| `#746987` | `#917EA2` | 255 | 255 | `0xFF746987` | `0xFF917EA2` |
| `#E4DAEF` | `#413858` | 255 | 255 | `0xFFE4DAEF` | `0xFF413858` |
| `#FFB98E6A` | `#FDA5744D` | 106 | 77 | `0x6AFFB98E` | `0x4DFDA574` |
| `#FFF0D4` | `#7D340D` | 255 | 255 | `0xFFFFF0D4` | `0xFF7D340D` |
| `#2B1939` | `#FFF2D7` | 255 | 255 | `0xFF2B1939` | `0xFFFFF2D7` |
| `#BC95DF00` | `#8565A400` | 0 | 0 | `0x00BC95DF` | `0x008565A4` |
| `#B1A5DD7D` | `#876EAD80` | 125 | 128 | `0x7DB1A5DD` | `0x80876EAD` |
| `#FBC3A581` | `#BF764781` | 129 | 129 | `0x81FBC3A5` | `0x81BF7647` |
| `#E69BCC00` | `#AC5B8C00` | 0 | 0 | `0x00E69BCC` | `0x00AC5B8C` |
| `#CDBDE527` | `#82629C33` | 39 | 51 | `0x27CDBDE5` | `0x3382629C` |
| `#9881D8` | `#6650A9` | 255 | 255 | `0xFF9881D8` | `0xFF6650A9` |
| `#C999E4` | `#834A9F` | 255 | 255 | `0xFFC999E4` | `0xFF834A9F` |
| `#CA93F355` | `#A565D255` | 85 | 85 | `0x55CA93F3` | `0x55A565D2` |
| `#C391E900` | `#A565D200` | 0 | 0 | `0x00C391E9` | `0x00A565D2` |
| `#EBCEFB52` | `#7354785A` | 82 | 90 | `0x52EBCEFB` | `0x5A735478` |
| `#EBCEFB2D` | `#73547832` | 45 | 50 | `0x2DEBCEFB` | `0x32735478` |
| `#48405F` | `#D4C5DE` | 255 | 255 | `0xFF48405F` | `0xFFD4C5DE` |
| `#A482E2` | `#7054BA` | 255 | 255 | `0xFFA482E2` | `0xFF7054BA` |
| `#E7A8C6` | `#974A76` | 255 | 255 | `0xFFE7A8C6` | `0xFF974A76` |
| `#FFE0BA` | `#945326` | 255 | 255 | `0xFFFFE0BA` | `0xFF945326` |
| `#20162F` | `#FFFCFF` | 255 | 255 | `0xFF20162F` | `0xFFFFFCFF` |
| `#393252E6` | `#FFFFFFEC` | 230 | 236 | `0xE6393252` | `0xECFFFFFF` |
| `#25203BE6` | `#FBF9FFF0` | 230 | 240 | `0xE625203B` | `0xF0FBF9FF` |
| `#1C192FFA` | `#F1EBF7FF` | 250 | 255 | `0xFA1C192F` | `0xFFF1EBF7` |
| `#0504126B` | `#34234C35` | 107 | 53 | `0x6B050412` | `0x3534234C` |
| `#B0A0DE85` | `#85699D85` | 133 | 133 | `0x85B0A0DE` | `0x8585699D` |
| `#7B6D962B` | `#9275974B` | 43 | 75 | `0x2B7B6D96` | `0x4B927597` |
| `#8B81AA57` | `#A089B36F` | 87 | 111 | `0x578B81AA` | `0x6FA089B3` |
| `#FFDEBA00` | `#81422400` | 0 | 0 | `0x00FFDEBA` | `0x00814224` |
| `#FFDEBAB0` | `#A45127AB` | 176 | 171 | `0xB0FFDEBA` | `0xABA45127` |
| `#A99DE9` | `#7454A3` | 255 | 255 | `0xFFA99DE9` | `0xFF7454A3` |
| `#FED6AB` | `#995029` | 255 | 255 | `0xFFFED6AB` | `0xFF995029` |

### Clubsport · Nacht → Tag

| CSS Nacht | CSS Tag | α Nacht | α Tag | Java Nacht | Java Tag |
|---|---|---:|---:|---|---|
| `#F7F9FA` | `#15191F` | 255 | 255 | `0xFFF7F9FA` | `0xFF15191F` |
| `#B4BCC6` | `#46515B` | 255 | 255 | `0xFFB4BCC6` | `0xFF46515B` |
| `#38404A` | `#9FA9B1` | 255 | 255 | `0xFF38404A` | `0xFF9FA9B1` |
| `#FFD128` | `#985600` | 255 | 255 | `0xFFFFD128` | `0xFF985600` |
| `#101215` | `#F5F5F3` | 255 | 255 | `0xFF101215` | `0xFFF5F5F3` |
| `#333A41` | `#B7C1C9` | 255 | 255 | `0xFF333A41` | `0xFFB7C1C9` |
| `#FF453A` | `#D70015` | 255 | 255 | `0xFFFF453A` | `0xFFD70015` |
| `#101216` | `#F1F2F1` | 255 | 255 | `0xFF101216` | `0xFFF1F2F1` |
| `#080A0C` | `#FFFFFF` | 255 | 255 | `0xFF080A0C` | `0xFFFFFFFF` |
| `#0C0D10` | `#E3E7EA` | 255 | 255 | `0xFF0C0D10` | `0xFFE3E7EA` |
| `#FFFFFF0A` | `#15253A0C` | 10 | 12 | `0x0AFFFFFF` | `0x0C15253A` |
| `#101317` | `#E4E8EA` | 255 | 255 | `0xFF101317` | `0xFFE4E8EA` |
| `#1013171C` | `#E4E8EA1C` | 28 | 28 | `0x1C101317` | `0x1CE4E8EA` |
| `#0D0F1169` | `#E9ECEF69` | 105 | 105 | `0x690D0F11` | `0x69E9ECEF` |
| `#0B0D10` | `#E3E7EA` | 255 | 255 | `0xFF0B0D10` | `0xFFE3E7EA` |
| `#0B0D1000` | `#E3E7EA00` | 0 | 0 | `0x000B0D10` | `0x00E3E7EA` |
| `#DDA820` | `#955000` | 255 | 255 | `0xFFDDA820` | `0xFF955000` |
| `#FFD326` | `#C37700` | 255 | 255 | `0xFFFFD326` | `0xFFC37700` |
| `#FFE555` | `#E99900` | 255 | 255 | `0xFFFFE555` | `0xFFE99900` |
| `#373C42` | `#C4CBD0` | 255 | 255 | `0xFF373C42` | `0xFFC4CBD0` |
| `#FF453AA8` | `#D70015A8` | 168 | 168 | `0xA8FF453A` | `0xA8D70015` |
| `#848B92` | `#596675` | 255 | 255 | `0xFF848B92` | `0xFF596675` |
| `#464C55` | `#96A3AE` | 255 | 255 | `0xFF464C55` | `0xFF96A3AE` |
| `#8D772B` | `#BA843F` | 255 | 255 | `0xFF8D772B` | `0xFFBA843F` |
| `#CFA91F` | `#CC8700` | 255 | 255 | `0xFFCFA91F` | `0xFFCC8700` |
| `#FFFFFF14` | `#263A4E2B` | 20 | 43 | `0x14FFFFFF` | `0x2B263A4E` |
| `#FFFFFF0E` | `#263A4E14` | 14 | 20 | `0x0EFFFFFF` | `0x14263A4E` |
| `#FFCD2160` | `#D5901360` | 96 | 96 | `0x60FFCD21` | `0x60D59013` |
| `#FFCD2102` | `#D5901302` | 2 | 2 | `0x02FFCD21` | `0x02D59013` |
| `#252A30` | `#FFFFFF` | 255 | 255 | `0xFF252A30` | `0xFFFFFFFF` |
| `#1B1F25` | `#F7F7F6` | 255 | 255 | `0xFF1B1F25` | `0xFFF7F7F6` |
| `#171B1F` | `#ECEFF1` | 255 | 255 | `0xFF171B1F` | `0xFFECEFF1` |
| `#394049` | `#A3AEB9` | 255 | 255 | `0xFF394049` | `0xFFA3AEB9` |
| `#FFFFFF26` | `#FFFFFFFF` | 38 | 255 | `0x26FFFFFF` | `0xFFFFFFFF` |
| `#535B61` | `#A0ABB4` | 255 | 255 | `0xFF535B61` | `0xFFA0ABB4` |

### Porzellan · Tag → Nacht

| CSS Tag | CSS Nacht | α Tag | α Nacht | Java Tag | Java Nacht |
|---|---|---:|---:|---|---|
| `#122D30` | `#F0F9F6` | 255 | 255 | `0xFF122D30` | `0xFFF0F9F6` |
| `#4A6263` | `#B0CBC5` | 255 | 255 | `0xFF4A6263` | `0xFFB0CBC5` |
| `#AEBDB8` | `#39554E` | 255 | 255 | `0xFFAEBDB8` | `0xFF39554E` |
| `#007D71` | `#65DEC3` | 255 | 255 | `0xFF007D71` | `0xFF65DEC3` |
| `#FBFCF8` | `#11201F` | 255 | 255 | `0xFFFBFCF8` | `0xFF11201F` |
| `#BCCFC9` | `#36504C` | 255 | 255 | `0xFFBCCFC9` | `0xFF36504C` |
| `#D70015` | `#FF453A` | 255 | 255 | `0xFFD70015` | `0xFFFF453A` |
| `#F7F6F1` | `#101E20` | 255 | 255 | `0xFFF7F6F1` | `0xFF101E20` |
| `#F1F1E9` | `#091819` | 255 | 255 | `0xFFF1F1E9` | `0xFF091819` |
| `#E8E8E0` | `#0A1518` | 255 | 255 | `0xFFE8E8E0` | `0xFF0A1518` |
| `#FFFFFFE0` | `#193537BA` | 224 | 186 | `0xE0FFFFFF` | `0xBA193537` |
| `#D6E4DC8E` | `#1B3C398E` | 142 | 142 | `0x8ED6E4DC` | `0x8E1B3C39` |
| `#D6E4DC6E` | `#1B3C396E` | 110 | 110 | `0x6ED6E4DC` | `0x6E1B3C39` |
| `#FFFFFF` | `#1C3434` | 255 | 255 | `0xFFFFFFFF` | `0xFF1C3434` |
| `#C3CDC7` | `#43605D` | 255 | 255 | `0xFFC3CDC7` | `0xFF43605D` |
| `#D3DFDA` | `#304A48` | 255 | 255 | `0xFFD3DFDA` | `0xFF304A48` |
| `#094A49` | `#39BAAB` | 255 | 255 | `0xFF094A49` | `0xFF39BAAB` |
| `#006D61` | `#53D2BC` | 255 | 255 | `0xFF006D61` | `0xFF53D2BC` |
| `#05947C` | `#8EE7CA` | 255 | 255 | `0xFF05947C` | `0xFF8EE7CA` |
| `#667F7B` | `#91B4AC` | 255 | 255 | `0xFF667F7B` | `0xFF91B4AC` |
| `#07382F50` | `#00000080` | 80 | 128 | `0x5007382F` | `0x80000000` |
| `#006B60` | `#69E8C9` | 255 | 255 | `0xFF006B60` | `0xFF69E8C9` |
| `#ECFBF8` | `#123D36` | 255 | 255 | `0xFFECFBF8` | `0xFF123D36` |
| `#94A8A200` | `#74A69C00` | 0 | 0 | `0x0094A8A2` | `0x0074A69C` |
| `#94A8A29F` | `#74A69C9F` | 159 | 159 | `0x9F94A8A2` | `0x9F74A69C` |
| `#94A8A290` | `#74A69C90` | 144 | 144 | `0x9094A8A2` | `0x9074A69C` |
| `#9EB4AC70` | `#79ACA550` | 112 | 80 | `0x709EB4AC` | `0x5079ACA5` |
| `#189D8560` | `#4DCEB960` | 96 | 96 | `0x60189D85` | `0x604DCEB9` |
| `#189D8502` | `#4DCEB902` | 2 | 2 | `0x02189D85` | `0x024DCEB9` |
| `#B4C3BC` | `#44625F` | 255 | 255 | `0xFFB4C3BC` | `0xFF44625F` |
| `#C6D8D1` | `#36504B` | 255 | 255 | `0xFFC6D8D1` | `0xFF36504B` |
| `#FFFFFFAA` | `#90BCB977` | 170 | 119 | `0xAAFFFFFF` | `0x7790BCB9` |
| `#29AA88` | `#7DFAD3` | 255 | 255 | `0xFF29AA88` | `0xFF7DFAD3` |
| `#007A6F` | `#40BBAA` | 255 | 255 | `0xFF007A6F` | `0xFF40BBAA` |
| `#58736F` | `#A2C6C1` | 255 | 255 | `0xFF58736F` | `0xFFA2C6C1` |
| `#163E3324` | `#00000073` | 36 | 115 | `0x24163E33` | `0x73000000` |
| `#F8F9F6` | `#132728` | 255 | 255 | `0xFFF8F9F6` | `0xFF132728` |
| `#D1DCD6` | `#3E615D` | 255 | 255 | `0xFFD1DCD6` | `0xFF3E615D` |
| `#E1F1EB` | `#254742` | 255 | 255 | `0xFFE1F1EB` | `0xFF254742` |
| `#006C61` | `#8AF0D1` | 255 | 255 | `0xFF006C61` | `0xFF8AF0D1` |


## Anhang B · Numerische Zeichenvorlage für Android Canvas

Der folgende Auszug aus `referenz/render.cjs` fixiert die Koordinaten, genauen Verlaufslängen, Transparenzen, Radien, Linien, Iconpfade, Typografie und die Bildreihenfolge. Er ist eine eigenständige Beschreibung der **statischen Testszene**. Im ZIP enthält die vollständige ausführbare Datei auch den Loader für die exakt passenden Schriften, `badge.txt`, `Farben.json` und die Zuordnung der Zustände. Für Android die Formeln und Pfade übernehmen, JavaScript-Objekte, Beispielwerte, Vordergrundzustände und Laufzeitallokationen durch die Regeln aus den Kapiteln 5 bis 9 ersetzen. Der Pfad `vwPath` entspricht dem bestehenden gefüllten Emblem. In der App ausschließlich `VwEmblem.draw` verwenden.

Die Modi von `loadRow` und `history` sind interne Nummern dieser Illustration. Dort ist 1 Clubsport, 2 Porzellan, 3 Amethyst. Sie sind **keine** IDs für die Einstellungen. Die persistenten IDs stehen in Kapitel 3. Bei der Portierung nach Namen zuordnen.

```js
let strong=false, neutral=false;
let colorMap=null;
function col(c){return colorMap && colorMap[c] || c}
function speedInk(){return strong ? a.warn : a.text}
function unitInk(){return strong ? a.warn : a.sub}

const W=1280,H=720,PI=Math.PI,TAU=2*PI;
let C,p,a,warning;
const apps=['Browser','Grokbot','YouTube','Apps'],keys=['web','grok','video','apps'];
const paths={
  web:'M21.3 12 A9.3 9.3 0 1 1 2.7 12A9.3 9.3 0 1 1 21.3 12Z M2.7 12H21.3 M12 2.7C6.5 7 6.5 17 12 21.3C17.5 17 17.5 7 12 2.7Z',
  grok:'M7.5 19.2L2.5 21.3L4.1 16.3C.6 10.1 5 3.2 12.2 3.2C17.6 3.2 21.6 7 21.6 11.6C21.6 18.5 14.1 22.2 7.5 19.2Z',
  video:'M7 5H17Q21 5 21.5 8Q22 12 21.5 16Q21 19 17 19H7Q3 19 2.5 16Q2 12 2.5 8Q3 5 7 5Z',
  wifi:'M2 8 Q12 -0.5 22 8 M5.4 11.6Q12 6 18.6 11.6 M8.7 15.3Q12 12.5 15.3 15.3',
  lock:'M6 10H18Q19 10 19 11V20Q19 21 18 21H6Q5 21 5 20V11Q5 10 6 10Z M8 10V7A4 4 0 0 1 16 7V10 M12 14V17',
  gps:'M20 12A8 8 0 1 1 4 12A8 8 0 1 1 20 12M12 1V4M12 20V23M1 12H4M20 12H23',
  mode:'M21 12A9 9 0 1 1 3 12A9 9 0 0 1 21 12Z',
  battery:'M3 6H21Q22 6 22 7V19H2V7Q2 6 3 6Z M5 4H8 M16 4H19 M5 12.5H9 M14.5 12.5H19 M16.75 10.25V14.75',
  temp:'M9 13.6V5 A3 3 0 0 1 15 5V13.6 A4.8 4.8 0 1 1 9 13.6Z M12 9V17.3 M18.5 5H21M18.5 9H20',
  tank:'M3 21H15M5 21V5Q5 3 7 3H12Q14 3 14 5V21 M5 10H14 M14 13H15Q17.2 13 17.2 15V17.5A1.9 1.9 0 0 0 21 17.5V9L17 5 M21 9 H19Q18 9 18 8V6.2',
  nav:'M20 4L13.5 21L10.5 13.5L3 10.5Z',
  rpm:'M4 18.5 A10 10 0 1 1 20 18.5 M13 13L18 7 M4 13H5.5 M12 5V6.5 M6 7L7.1 8.1 M18.5 13H20',
  load:'M4 18.5 A10 10 0 1 1 20 18.5 M12 14L18 8',
  graph:'M2 16L7 11 12 14 20.5 5.5 M15 5.5H20.5V11'
}
function path(d,fill,stroke,w=1,cap='round',join='round'){
 let q=typeof d==="string"?new Path2D(d):d;if(fill){p.fillStyle=fill;p.fill(q)}
 if(stroke){p.lineWidth=w;p.lineJoin=join;p.lineCap=cap;p.strokeStyle=stroke;p.stroke(q)}return q
}
function line(x1,y1,x2,y2,w,color,cap='butt'){
 p.strokeStyle=color;p.lineWidth=w;p.lineCap=cap;p.beginPath();p.moveTo(x1,y1);p.lineTo(x2,y2);p.stroke()
}
function rect(x,y,w,h,r,c,s,lw=1){
 p.beginPath();if(r)p.roundRect(x,y,w,h,r);else p.rect(x,y,w,h);if(c){p.fillStyle=c;p.fill()}if(s){p.strokeStyle=s;p.lineWidth=lw;p.stroke()}
}
function dot(x,y,r,c,s,lw=1){p.beginPath();p.arc(x,y,r,0,TAU);if(c){p.fillStyle=c;p.fill()}if(s){p.lineWidth=lw;p.strokeStyle=s;p.stroke()}}
function icon(n,x,y,d,c,w=1.65){
 p.save();p.translate(x-d/2,y-d/2);p.scale(d/24,d/24);
 if(paths[n])path(paths[n],null,c,w);
 if(n==='apps'){for(let i=0;i<4;i++) rect(3.35+10.5*(i%2),3.35+10.5*Math.floor(i/2),6.8,6.8,1.35,null,c,w)}
 if(n==='grok'){for(let i=0;i<3;i++)dot(8+4*i,11.7,1.05,c)}
 if(n==='video')path("M10 8.7L15.6 12 10 15.3Z",c);
 if(n==='wifi')dot(12,19,1.6,c);
 if(n==='temp')dot(12,17.4,1.92,c);
 if(n==='gps'||n==='rpm'||n==='load')dot(12,n==='gps'?12:14,n==='gps'?3:1.75,c);
 if(n==='mode'){p.beginPath();p.arc(12,12,9,PI/2,1.5*PI);p.fillStyle=c;p.fill()}
 p.restore();
}
const stops=(g,s)=>{s.forEach((v,i)=>Array.isArray(v)?g.addColorStop(v[0],v[1]):g.addColorStop(i/(s.length-1),v));return g};
const grad=(x,y,u,v,s)=>stops(p.createLinearGradient(x,y,u,v),s);
const vertical=(y,h,s)=>grad(0,y,0,y+h,s);
const horizontal=(x,w,s)=>grad(x,0,x+w,0,s);
const radial=(x,y,r,s)=>stops(p.createRadialGradient(x,y,0,x,y,r),s);
function haze(x,y,rx,ry,c){p.save();p.translate(x,y);p.scale(1,ry/rx);rect(-rx,-rx,2*rx,2*rx,0,radial(0,0,rx,[c,c.slice(0,7)+'00']));p.restore()}
function txt(s,x,y,size,c,w=400,align='left',sp=0,f=a.f,scale=1,italic=false){
 p.save();p.translate(x,y);p.scale(scale,1);p.fillStyle=c;p.font=(italic?'italic ':'')+w+' '+size+'px "K706 '+f+'", sans-serif';p.letterSpacing=sp+'px';p.textAlign=align;p.fillText(String(s),0,0);p.restore()
}
const centre=(s,x,y,sz,c,w=400,sp=0,f=a.f,scale=1,italic=false)=>txt(s,x,y,sz,c,w,'center',sp,f,scale,italic)
const right=(s,x,y,sz,c,w=400,sp=0,f=a.f,scale=1)=>txt(s,x,y,sz,c,w,'right',sp,f,scale)
function head(){
 txt('17:42',40,53,31,a.text,700,'left',-.7);
 line(151,31,151,53,1.3,a.line);
 p.save();p.translate(180,42);p.rotate(.53);icon('nav',0,0,21,a.sub,1.85);p.restore();
 txt('O  96°',199,50,21,a.sub,400);
 p.save();p.translate(616,18);p.scale(.48,.48);p.fillStyle=a.day?'#142025B3':'#F6F8F9CC';p.fill(vwPath);p.restore()
 icon('battery',920,42,29,a.sub,1.45);right('14,2 V',1021,51,24,a.text,400,-.35);
 for(const [t,i,size] of [['wifi',1057,30],['lock',1110,26],['gps',1164,25],['mode',1216,30]])icon(t,i,42,size,(t==='lock'||t==='gps')?a.sub:a.text,1.78);
}
function warn(){
 if(!warning&&!neutral)return;
 if(warning){rect(609,strong?437:439,62,strong?8:4,0,a.warn);dot(884,372,strong?54:51,null,a.warn,strong?7:3)}dot(884,372,44,'#D53339');dot(884,372,36,'#FFFFFF');
 centre(neutral?'120':'100',884,383,32,'#14181B',700,0,'Roboto');
 if(warning) centre('+8',884,strong?455:450,strong?26:21,a.warn,700,0,'Roboto');else centre('OSM',884,445,18,a.sub,400,0,'Roboto');
}
function version(){right('v2.5.12',1240,705,17,a.sub,400,.15)}
function speedLabel(sz,baseline,face,weight,space,xScale=1,it=false){
 let str='108';
 p.save();
 p.font=(it?'italic ':'')+weight+' '+sz+'px "K706 '+face+'"';p.letterSpacing=space+'px';p.textAlign='left';
 const m=p.measureText(str);let mid=(m.actualBoundingBoxRight-m.actualBoundingBoxLeft)/2;
 p.translate(640,baseline);p.scale(xScale,1);p.fillStyle=speedInk();p.fillText(str,-mid,0);p.restore()
}
const uV=108/180,uL=100/180,tank=38/55;
const samples=[1720,1760,1830,1920,2020,2250,2560,2750,2890,3020,3200,3440,3630,3710,3490,2550,2410,2450,2560,2700,2820,2890,2970,3030,3080,3180,3280,3480,3660,3850,3890,3680,2650,2480,2590,2690,2840,2960,3030,3080,3120,3200,3260,3310,3360,3420];
function history(x,y,w,h,top,bot,stroke,lw=3.5,mode=0){
 const pts=samples.map((v,i)=>[x+w*i/(samples.length-1),y+h*(1-(v-1400)/2700)]);let q=new Path2D();
 const [ex,ey]=pts[pts.length-1];
 q.moveTo(...pts[0]);
 for(let i=1;i<pts.length;i++){
   let l=pts[i-1],r=pts[i];if(mode===1)q.lineTo(...r);else{let a1=pts[Math.max(0,i-2)],b1=pts[Math.min(pts.length-1,i+1)];q.bezierCurveTo(l[0]+(r[0]-a1[0])/6,l[1]+(r[1]-a1[1])/6,r[0]-(b1[0]-l[0])/6,r[1]-(b1[1]-l[1])/6,r[0],r[1])}
 }
 let shade=new Path2D(q);shade.lineTo(x+w,y+h);shade.lineTo(x,y+h);shade.closePath();path(shade,vertical(y,h,[top,bot]));
 path(q,null,stroke,lw);if(mode===1){rect(ex-4.5,ey-4.5,9,9,1,a.acc)} else dot(ex,ey,5.5,a.acc,a.dot,2.4);
}
function statColumn(x,y,n,s,sz,unit,ux,uy,weight=700){
 txt(n,x,y,sz,a.text,weight,'left',-1.6);txt(s,ux,uy,unit,a.sub,400)
}
function blip(x,y,h,c=a.acc){
 path('M'+x+' '+y+'l'+(-h*.33)+' '+h+'h6l'+(h*.33)+' '+(-h)+'Z',c)
}
function bandStroke(start,end,X,Y,c,w,cap='butt'){
 let b=new Path2D();b.moveTo(X(start),Y(start));for(let i=1;i<=200;i++){const u=start+(end-start)*i/200;b.lineTo(X(u),Y(u))}path(b,null,c,w,cap)
}
function highlight(X,Y,h){
 if(!warning)return;
 bandStroke(uL,uV,X,Y,a.warn+(strong?'FF':'96'),h);
 line(X(uL),Y(uL)-h/2-5,X(uL),Y(uL)+h/2+5,3,'#D53339');
}
function loadRow(mode){
 const cy=526;
 const x=539,w=208,z=x+w*.22,fill=z+(x+w-z)*.73;
 right('106',478,cy+10,32,a.text,700,-.8);txt('Nm',485,cy+10,21,a.sub,400);
 right('38',804,cy+10,32,a.text,700,-.8);txt('kW',811,cy+10,21,a.sub,400);
 if(mode===1){
  for(let i=0;i<27;i++){let px=x+i*7.8;
   path('M'+px+' 533 l4 -14h5l-4 14Z',px>=z&&px<=fill?a.acc:a.track)}
  line(z+2,515,z+2,537,2.6,a.text);
 }else{
  let h=mode===2?9:6;
  line(x,cy,x+w,cy,h,a.track,'round');
  line(z,cy,fill,cy,h,mode===2?a.acc:horizontal(z,fill-z,[col('#A99DE9'),col('#FED6AB')]),'round');
  line(z,cy-10,z,cy+10,2.6,a.text,'round');
  dot(fill,cy,h*.72,a.acc)
 }
 txt('Schub',x-3,cy+29,17,a.sub,400);right('Zug',x+w+3,cy+29,17,a.sub,400);
}
function clubsport(){
 a={day:!!colorMap,text:col('#F7F9FA'),sub:col('#B4BCC6'),line:col('#38404A'),acc:col('#FFD128'),dot:col('#101215'),track:col('#333A41'),warn:col('#FF453A'),f:'Inter'};
 rect(0,0,W,H,0,vertical(0,720,[col('#101216'),col('#080A0C'),col('#0C0D10')]));
 // Fine woven shoulders and a tapered surface around the instrument panel.
 const pat=createCanvas(8,8),q=pat.getContext('2d');q.fillStyle=col('#FFFFFF0A');for(let j=0;j<8;j++){q.fillRect(7-j,j,1,1);q.fillRect((11-j)%8,j,1,1)}
 p.save();const mask=path('M0 75H1280V575H927L996 209L1012 193H446L353 575H0Z',col('#101317'));p.clip(mask);
 rect(0,0,W,720,0,p.createPattern(pat,'repeat'));
 rect(0,0,W,570,0,vertical(74,485,[col('#101216'),col('#1013171C'),col('#0D0F1169'),col('#0B0D10')]));
 p.restore();
 const x=u=>53+1174*u, y=u=>147+54*Math.pow(Math.max(0,1-u/.39),2.1);
 rect(0,72,1280,145,0,vertical(72,145,[col('#101216'),col('#0B0D1000')]));
 head();
 // Speed ribbon with slanted slots, from 0 to 180.
 for(let i=0;i<90;i++){
  const t=i/90,j=(i+.78)/90;let d='M'+(x(t)-3)+' '+(y(t)+12)+'L'+(x(t)+4)+' '+(y(t)-12)+'L'+(x(j)+4)+' '+(y(j)-12)+'L'+(x(j)-3)+' '+(y(j)+12)+'Z';
  path(d,i<54?horizontal(52,707,[col('#DDA820'),col('#FFD326'),col('#FFE555')]):col('#373C42'));
  if(warning&&i>=50&&i<54)path(d,strong?a.warn:col('#FF453AA8'));
 }
 for(let i=0;i<=18;i++){
  const t=i/18,X=x(t),Y=y(t),big=i%2===0;
  line(X,Y-18,X+2.2,Y-(big?29:24),big?2.3:1.55,big?a.text:col('#848B92'));
  if(big)centre(i*10,X+3,Y-38,25,i<=10?a.text:a.sub,700,-.35,'Barlow Condensed');
 }
 if(warning)line(x(uL),y(uL)-16,x(uL),y(uL)+16,3,col('#D53339'));
 const m=x(uV);
 path('M'+(m-7)+' 165l11 -36h5l-11 36Z',a.text);
 path('M'+m+' 170l-7 9h14Z',a.text);
 // Instrument surfaces follow the same rake as the speed slots.
 path('M50 233H364L406 190H446L373 492',null,col('#464C55'),1.25);
 path('M1235 193H1012L996 209L947 467',null,col('#464C55'),1.25);
 path('M55 233H192',null,a.acc,3);
 path('M1104 193H1235',null,a.acc,3);
 for(let j=0;j<3;j++)blip(62+j*10,261,17,j===0?col('#8D772B'):j===1?col('#CFA91F'):a.acc);
 txt('DREHZAHL',104,278,20,a.sub,700,'left',1.6);
 txt('3.420',50,359,93,a.text,700,'left',-.7,'Barlow Condensed');
 txt('U/min',250,358,24,a.sub,400);
 for(let j=0;j<4;j++)line(56,389+30*j,358,389+30*j,1.3,col('#FFFFFF14'));
 for(let i=0;i<7;i++)line(56+i*50,389,56+i*50,480,1.2,col('#FFFFFF0E'));
 history(56,390,300,88,col('#FFCD2160'),col('#FFCD2102'),a.acc,3.8,1);
 for(let j=0;j<7;j++)line(56+j*50,479,56+j*50,485,1.4,a.sub);
 txt('−30 s',54,509,18,a.sub,400);right('Jetzt',357,509,18,a.sub,400);
 // Central, motorsport-inspired slant.
 speedLabel(258,417,'Barlow Condensed',700,-4,1.08,true);
 centre('km/h',640,477,29,unitInk(),700,-.6);
 icon('temp',1029,244,30,a.acc,1.95);txt('AUSSEN',1056,251,20,a.sub,700,'left',1.5);
 txt('8,5',1008,324,76,a.text,700,'left',-1,'Barlow Condensed');txt('°C',1101,321,32,a.sub,400);
 line(1002,352,1239,352,1.2,a.line);
 icon('tank',1012,391,29,a.acc,1.9);txt('TANK',1042,398,20,a.sub,700,'left',1.4);
 right('38',1207,405,50,a.text,700,0,'Barlow Condensed');txt('L',1214,404,24,a.sub);
 for(let i=0;i<20;i++){let px=993+12.1*i;path('M'+px+' 431 h9 l-6 33 h-9Z',i<Math.round(20*tank)?a.acc:a.track)}
 txt('0',985,492,18,a.sub);centre('½',1107,492,19,a.sub);right('1',1231,492,18,a.sub);
 loadRow(1);
 apps.forEach((s,i)=>{
  let x=40+304*i;
  const d='M'+x+' 586L'+(x+14)+' 572H'+(x+288)+'V658L'+(x+274)+' 672H'+x+'Z';
  path(d,vertical(572,100,[col('#252A30'),col('#1B1F25'),col('#171B1F')]),col('#394049'),1.25);
  line(x+15,573,x+287,573,1,col('#FFFFFF26'));
  path('M'+(x+2)+' 599L'+(x+2)+' 588L'+(x+16)+' 574H'+(x+30),null,a.acc,2);
  icon(keys[i],x+60,622,38,a.acc,1.8);
  line(x+100,601,x+100,643,1.2,col('#535B61'));
  txt(s,x+122,631,25,a.text,700,'left',-.5);
 });
 version();warn()
}
function shadow(col,blur,dx,dy,fn){p.save();p.shadowColor=col;p.shadowBlur=blur;p.shadowOffsetX=dx;p.shadowOffsetY=dy;fn();p.restore()}
function porzellan(){
 a={day:!colorMap,text:col('#122D30'),sub:col('#4A6263'),line:col('#AEBDB8'),acc:col('#007D71'),dot:col('#FBFCF8'),track:col('#BCCFC9'),warn:col('#D70015'),f:'DM Sans'};
 rect(0,0,1280,720,0,vertical(0,720,[col('#F7F6F1'),col('#F1F1E9'),col('#E8E8E0')]));
 haze(634,320,568,394,col('#FFFFFFE0'));
 haze(1190,488,416,271,col('#D6E4DC8E'));
 haze(104,458,360,260,col('#D6E4DC6E'));
 head();
 const X=u=>55+1170*u,Y=u=>140+51*(2*u-1)**2;
 // Recessed glaze and polished rail
 bandStroke(0,1,X,u=>Y(u)+2,col('#FFFFFF'),19,'round');
 bandStroke(0,1,X,u=>Y(u)-1,col('#C3CDC7'),18,'round');
 bandStroke(0,1,X,Y,col('#D3DFDA'),15,'round');
 bandStroke(0,uV,X,Y,horizontal(48,725,[col('#094A49'),col('#006D61'),col('#05947C')]),16,'round');
 for(let i=0;i<=36;i++){
  const t=i/36,xx=X(t),yy=Y(t),major=i%4===0,mid=i%2===0;
  line(xx,yy-14,xx,yy-(major?25:mid?21:17),major?2.3:mid?1.9:1.55,major?a.text:col('#667F7B'),'round');
  if(major)centre(i*5,xx,yy-34,23,a.text,700,-.65);
 }
 highlight(X,Y,16);
 const mx=X(uV),my=Y(uV);
 shadow(col('#07382F50'),7,0,3,()=>dot(mx,my,15,col('#FFFFFF')));dot(mx,my,10,col('#006B60'));dot(mx,my,3.8,col('#ECFBF8'));
 const rule=vertical(224,287,[col('#94A8A200'),col('#94A8A29F'),col('#94A8A290'),col('#94A8A200')]);
 line(408,224,408,511,1.3,rule);line(952,224,952,511,1.3,rule);
 // The speed is centred on the physical panel, independently of the warning.
 speedLabel(224,408,'DM Sans',700,-11,.97);
 centre('km/h',640,476,29,unitInk(),400,-.35);
 // Left
 icon('rpm',72,267,32,a.acc,1.85);
 txt('Drehzahl',101,276,24,a.sub,700,'left',-.7);
 txt('3.420',49,360,82,a.text,700,'left',-3.4);
 txt('U/min',279,357,24,a.sub,400,'left',-.25);
 for(let i=0;i<4;i++)line(56,386+i*29,364,386+i*29,1.3,col('#9EB4AC70'));
 history(56,380,304,94,col('#189D8560'),col('#189D8502'),col('#007D71'),4.5,2);
 for(let i=0;i<=6;i++)line(56+i*(304/6),474,56+i*(304/6),480,1.5,a.sub);
 txt('−30 s',53,508,19,a.sub,400);right('Jetzt',364,508,19,a.sub);
 // Right. Fuel in a vertical capsule.
 icon('temp',1005,259,30,a.acc,1.85);txt('Außen',1030,268,24,a.sub,700,'left',-.6);
 txt('8,5',990,335,67,a.text,700,'left',-2.6);
 txt('°C',1100,334,30,a.sub,400);
 line(992,365,1229,365,1.4,col('#B4C3BC'));
 icon('tank',1005,405,30,a.acc,1.85);txt('Tank',1031,414,24,a.sub,700,'left',-.6);
 txt('38',990,488,67,a.text,700,'left',-2.6);txt('L',1081,487,30,a.sub,400);
 const ax=1205,ay=388,w=20,h=111;
 rect(ax,ay,w,h,10,col('#C6D8D1'),col('#FFFFFFAA'),1.5);
 rect(ax,ay+h*(1-tank),w,h*tank,10,vertical(ay,112,[col('#29AA88'),col('#007A6F')]));
 for(let i=0;i<=4;i++)line(ax-9,392+i*25.5,ax-(i%2===0?22:16),392+i*25.5,2,col('#58736F'),'round');
 right('1',1173,398,16,a.sub,700);right('0',1173,499,16,a.sub,700);
 loadRow(2);
 shadow(col('#163E3324'),17,0,6,()=>rect(40,572,1200,100,35,col('#FFFFFF')));
 rect(40,572,1200,100,35,vertical(572,100,[col('#FFFFFF'),col('#F8F9F6')]),col('#FFFFFF'),1.3);
 apps.forEach((s,i)=>{
  const x=40+304*i;if(i>0)line(x-8,595,x-8,649,1.5,col('#D1DCD6'));
  dot(x+66,622,28,col('#E1F1EB'));
  icon(keys[i],x+66,622,34,col('#006C61'),1.7);
  txt(s,x+112,631,26,a.text,700,'left',-.5);
 });
 version();warn()
}
function amethyst(){
 a={day:!!colorMap,text:col('#FCF8FC'),sub:col('#CBC3D9'),line:col('#565067'),acc:col('#FFD6A8'),dot:col('#251A34'),track:col('#4B425E'),warn:col('#FF453A'),f:'Manrope'};
 rect(0,0,W,H,0,vertical(0,H,[col('#0C0B19'),col('#151227'),col('#111024'),col('#0C0B18')]));
 haze(640,170,690,305,col('#423461A6'));
 haze(60,403,430,330,col('#3824599C'));
 haze(1260,352,460,370,col('#30244AA8'));

 // Brushed filaments are part of the static illustration.
 function side(flip){
  p.save();if(flip){p.translate(1280,0);p.scale(-1,1)}
  const ribbon=(t)=>{
   const q=new Path2D();q.moveTo(-50,402+159*t);
   q.bezierCurveTo(72,601+104*t,277-132*t,475+116*t,467+62*t,609-43*t);
   q.bezierCurveTo(565,654,618,657,809,701);return q};
  const shade=ribbon(.33);shade.lineTo(800,720);shade.lineTo(-60,720);shade.closePath();
  path(shade,vertical(380,312,[col('#5B457C10'),col('#AC83EB28'),col('#09081700')]));
  for(let i=0;i<34;i++){
   let t=i/33;const k=.075+.18*Math.pow(1-t,3)+.15*Math.pow(t,3);p.globalAlpha=k;
   path(ribbon(t),null,horizontal(-20,550,[col('#FFC29D'),col('#CA91D9'),col('#C992FD'),col('#6356C500')]),i===0?2:1);
  }
  p.globalAlpha=1;
  path('M-25 552C132 499 200 593 401 550S667 477 712 497',null,horizontal(0,463,[col('#CBC0FF80'),col('#9E75E390'),col('#D491C57D'),col('#E4B47F00')]),1.3);
  p.restore()
 }
 side(false);side(true);
 haze(88,522,208,76,col('#9565EE31'));haze(1237,522,210,72,col('#C46ACA30'));
 rect(0,560,1280,160,0,vertical(560,160,[col('#100D1C00'),col('#0D0B19CC'),col('#0D0B19FF')]));
 head();
 // Curved white-gold guide, dark anodised seat, fine scale.
 const X=t=>54+1172*t,Y=t=>137+48*(1-Math.cos(t*2*PI))*.5;
 bandStroke(0,1,X,t=>Y(t)+3,col('#050611AB'),16,'round');
 bandStroke(0,1,X,t=>Y(t)+.5,col('#9382A683'),12,'round');
 bandStroke(0,1,X,Y,col('#403A58'),9,'round');
 bandStroke(0,uV,X,Y,horizontal(44,740,[col('#9786EE'),col('#C89BE9'),col('#F4BBB1'),col('#FFDCAB')]),9,'round');
 bandStroke(0,uV,X,t=>Y(t)-3.4,col('#FFFFFF55'),1.25,'round');
 for(let i=0;i<=90;i++){
  const t=i/90,x=X(t),y=Y(t),big=i%10===0,mid=i%5===0;
  let h=big?17:mid?11:5,ii=i<=54;
  let off=48*PI*Math.sin(t*TAU)/1172;
  line(x+off*10,y-10,x+off*(10+h),y-10-h,big?2.3:mid?1.8:1.2,big?a.text:mid?col('#DDC6E1'):ii?col('#BFA9D7'):col('#746987'));
  if(big)centre(i*2,x+off*41,y-37,23,i===50?a.text:col('#E4DAEF'),400,-.4);
 }
 highlight(X,Y,9);
 let mx=X(uV),my=Y(uV);
 haze(mx,my,35,29,col('#FFB98E6A'));
 p.save();p.translate(mx,my);p.rotate(-.08);path('M0 -20L5 -7L4 10L0 19L-4 10L-5 -7Z',col('#FFF0D4'),col('#2B1939'),1.65);p.restore();
 speedLabel(241,417,'Jost',400,-6,.97);
 centre('km/h',640,477,29,unitInk(),400,-.35);
 // Side instruments with narrow copper edges
 const rim=vertical(228,260,[col('#BC95DF00'),col('#B1A5DD7D'),col('#FBC3A581'),col('#E69BCC00')]);
 path('M396 215Q426 351 396 497',null,rim,1.3);
 path('M970 215Q940 351 970 497',null,rim,1.3);
 icon('rpm',72,253,30,a.acc,1.63);
 txt('Drehzahl',102,262,24,a.sub,400,'left',.3);
 txt('3.420',50,349,76,a.text,400,'left',-1.6);
 txt('U/min',253,347,24,a.sub,400);
 for(let i=0;i<3;i++)line(56,386+i*35,355,386+i*35,1,col('#CDBDE527'));
 const tone=horizontal(56,304,[col('#9881D8'),col('#C999E4'),col('#FFD6A8')]);
 history(56,375,300,88,col('#CA93F355'),col('#C391E900'),tone,3.8,3);
 txt('−30 s',53,491,18,a.sub);right('Jetzt',360,491,18,a.sub);
 icon('temp',1015,250,31,a.acc);txt('Außen',1045,259,24,a.sub);
 txt('8,5',997,332,65,a.text,400,'left',-1);
 txt('°C',1102,331,30,a.sub);
 line(1003,358,1239,358,1.2,horizontal(1000,244,[col('#EBCEFB52'),col('#EBCEFB2D')]));
 icon('tank',1016,405,30,a.acc);txt('Tank',1045,413,24,a.sub);
 right('38',1205,420,48,a.text,400,-1);txt('L',1213,419,25,a.sub);
 const fp=1006+220*tank;
 line(1007,454,1227,454,11,col('#48405F'),'round');
 line(1007,454,fp,454,11,horizontal(1007,220*tank,[col('#A482E2'),col('#E7A8C6'),col('#FFD6A8')]),'round');
 for(let i=0;i<5;i++)line(1007+55*i,466,1007+55*i,i%2?471:474,1.6,a.sub);
 dot(fp,454,7,col('#FFE0BA'),col('#20162F'),1);
 loadRow(3);
 apps.forEach((s,i)=>{
  let x=40+304*i;
  const g=vertical(572,100,[col('#393252E6'),col('#25203BE6'),col('#1C192FFA')]);
  shadow(col('#0504126B'),9,0,5,()=>rect(x,572,288,100,24,g));
  rect(x,572,288,100,24,null,vertical(572,100,[col('#B0A0DE85'),col('#7B6D962B'),col('#8B81AA57')]),1.4);
  line(x+44,573,x+244,573,1.5,horizontal(x+44,200,[col('#FFDEBA00'),col('#FFDEBAB0'),col('#FFDEBA00')]));
  icon(keys[i],x+144,603,36,a.acc,1.65);
  centre(s,x+144,650,23,a.text,400,-.1);
 });
 version();warn()
}

const dir=process.argv[2]||'rendered';
fs.mkdirSync(dir,{recursive:true});
for(const [name,fn,main] of [['Amethyst',amethyst,'Nacht'],['Clubsport',clubsport,'Nacht'],['Porzellan',porzellan,'Tag']]){
 for(const light of ['Tag','Nacht'])for(const state of ['Normal','Dezent','Deutlich','Neutral']){
  colorMap=main===light?null:paletteMaps[name];
  warning=state==='Dezent'||state==='Deutlich';strong=state==='Deutlich';neutral=state==='Neutral';
  C=createCanvas(1280,720);p=C.getContext('2d');fn();
  fs.writeFileSync(root.join(dir,name+'-'+light+'-'+state+'.png'),C.toBuffer('image/png'));
 }
}
```

## Anhang C · Abgleich der freigegebenen Bilder

Diese sechs SHA-256-Summen beziehen sich auf die Originaldateien und die jeweils bytegleiche Neuberechnung im Paket. Die übrigen Prüfsummen enthält `SHA256SUMS`.

| Freigegebenes Original | Datei im Ordner bilder | SHA-256 |
|---|---|---|
| `K706-Amethyst.png` | `Amethyst-Nacht-Normal.png` | `9acf065a94d0a562d7d499ad26c60db6336bbe13ede468bf64b4afe47da75f73` |
| `K706-Amethyst-Warnung.png` | `Amethyst-Nacht-Dezent.png` | `8ba6ad24748d573972fc6b34a1c8340227a6dfd0b28f4bc4e4272e83215eb26d` |
| `K706-Clubsport.png` | `Clubsport-Nacht-Normal.png` | `3729d66bcc2f178ea61b4a2dc8481dd1a52163784c82aaf6f90c8d3fd12b742f` |
| `K706-Clubsport-Warnung.png` | `Clubsport-Nacht-Dezent.png` | `b959f524127b7cd83d2aca4fe704e2d213f725f1f49d9a9f3612cfef99bb3375` |
| `K706-Porzellan.png` | `Porzellan-Tag-Normal.png` | `5286da4f86fe64236bf6669a713734eb147c0bad79a4519c346bc51e8162250e` |
| `K706-Porzellan-Warnung.png` | `Porzellan-Tag-Dezent.png` | `78b370dd575f6265c018ac04d2fc1564e86251bb8a1fd03a42521c65264c24bd` |

Für einen visuellen Vergleich zuerst alle drei Normalansichten nebeneinander prüfen, dann im jeweiligen Design zwischen Normal, Neutral, Dezent und Deutlich wechseln. Die große Zahl muss auf derselben Mittelachse stehen bleiben.
