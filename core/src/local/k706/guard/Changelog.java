package local.k706.guard;

/**
 * v2.18 Änderungsprotokoll ("Was ist neu", Einstellungen): je Version ein Eintrag in einfachen Worten für den Fahrer,
 * neueste zuerst. Im APK eingebaut, also offline lesbar.
 *
 * Format (streng, von ops/changelog-check.py in build-check und release geprüft – ohne passenden Eintrag kein Release):
 *   "@ versionName | versionCode | JJJJ-MM-TT | Titel"   Kopf einer Version
 *   "- Text"                                              ein Punkt (mindestens einer je Version)
 * Der oberste Eintrag muss genau versionName/versionCode aus AndroidManifest.xml tragen. Keine Backslashes, keine
 * Namen, Schlüssel, Orte oder Koordinaten, kein Entwickler-Jargon (Commits, Dateinamen).
 * Quelle der älteren Einträge: Git-Historie und docs/ (versionCode aus dem Manifest der jeweiligen Version). Vor 2.5
 * (versionCode 25) gibt es keine belastbare Historie; 2.15.1 wurde nie einzeln veröffentlicht (steckt in 2.16.0).
 */
final class Changelog {
    private Changelog() {}

    // BEGIN-CHANGELOG
    static final String[] TEXT = {
        "@ 2.22.3 | 67 | 2027-01-02 | Alle Seiten im gewählten Design, Ort auch bei seltenem GPS richtig",
        "- Der Ort auf Karte und in der 3D-Fahrt ist genauer: GPS vom Radio, GPS vom Handy, Tacho, Lenkrad und Straßen zählen jetzt zugleich.",
        "- Bisher galt immer nur ein GPS, entweder das vom Radio oder das vom Handy.",
        "- In Kurven hilft das Lenkrad, die Stelle auf der Straße zu finden. Das Auto dreht dort, wo die Straße dreht.",
        "- Zwischen zwei Werten vom Auto rechnet das Radio Tempo und Lenkung voraus, bis das Bild auf dem Display steht.",
        "- Was das Radio über Lenkrad und Tacho gelernt hat, gilt jetzt auch nach dem Neustart. Ein Ort wird dabei nicht gespeichert.",
        "- In nachgestellten Fahrten lag der Ort mit allen Quellen meist 1,3 m daneben statt 2,8 m. Im Auto ist das noch nicht gemessen.",
        "- Liegt neben der Hauptstraße eine Zufahrt, die unter einer Brücke abbiegt, bleibt das Bild jetzt auf der Hauptstraße.",
        "- In 2.22.2 konnte das Bild dort quer stehen und im Stand quer bleiben. Die GPS-Meldungen berichtigten das im Stand nicht.",
        "- Kommt der Standort nur alle 5 bis 10 Sekunden, findet das Bild nach dem Abbiegen schneller auf die richtige Straße.",
        "- Zwischen zwei so seltenen Meldungen kann es nach dem Abbiegen weiterhin einige Sekunden geradeaus laufen.",
        "- Fehlt dabei auch das Tempo vom Auto, fährt das Bild die bekannte Strecke etwas später nach, statt geradeaus zu raten.",
        "- Ohne GPS zeichnet das Radio im Stand, etwa in der Tiefgarage, nicht mehr dauernd neu. Das spart Leistung und Wärme.",
        "- Einstellungen und Fahrtenbuch tragen jetzt das gewählte Design: Violett-Neon, Vektor oder Flutlicht, jeweils hell und dunkel.",
        "- Bisher zeigten diese Seiten noch Farben, Formen und Namen der alten Designs, etwa Grün bei Violett-Neon und Rot bei Vektor.",
        "- Gewähltes Design, eigene Farben, Einstellungen und gespeicherte Fahrten bleiben dabei, wie sie sind.",
        "@ 2.22.2 | 66 | 2027-01-02 | Karte und 3D-Fahrt laufen in Echtzeit, die Straße liegt gerade",
        "- Die Straße, auf der man fährt, liegt im 3D-Fenster jetzt gerade: Der Blick geht die Straße entlang, der Fluchtpunkt liegt geradeaus.",
        "- Bisher richtete sich der Blick nur nach dem GPS. Das liegt oft einige Meter und einige Grad daneben.",
        "- Dadurch standen Straßen und Gebäude schräg im Bild. Das war in 2.22.0 und in 2.22.1 so.",
        "- Jetzt erkennt das Radio die Straße aus den geladenen Kartenausschnitten und hält Karte und 3D-Fenster auf ihr.",
        "- Karte und 3D-Fenster zeigen den Ort von jetzt. Bisher lagen sie bei 50 km/h rund 15 bis 18 m zurück, jetzt meist 3 bis 4 m.",
        "- Zwischen zwei GPS-Meldungen laufen beide mit dem Tempo vom Tacho weiter, in jedem Bild und ohne Ruck.",
        "- Fällt das GPS aus, etwa im Tunnel, fahren beide auf der Straße bis zu 3 Minuten weiter. Bisher blieben sie stehen.",
        "- Auch wenn der Standort nur alle 5 Sekunden kommt, bleibt die Bewegung auf gerader Strecke flüssig.",
        "- Karte und 3D-Fenster nutzen jetzt denselben Ort und dieselbe Richtung.",
        "- Beim Abbiegen schwenkt der Blick mit. Bis die Richtung wieder ganz stimmt, vergeht etwa eine Sekunde.",
        "- Nach einigen Minuten Fahrt kennt das Radio die Wirkung des Lenkrads und erkennt das Abbiegen früher. CAN wird dafür nur gelesen.",
        "- An engen Abzweigen kann kurz die falsche Straße gelten. Die nächsten GPS-Meldungen berichtigen das weich, ohne Sprung.",
        "- Abseits der Straßen, etwa auf Parkplätzen, gelten GPS, Tacho und Lenkrad. Dort ist der Ort so genau wie das GPS.",
        "- Ohne Tacho-Wert vom CAN gilt das Tempo aus dem GPS. Dann kann die Bewegung beim Anfahren bis etwa 2 Sekunden später beginnen.",
        "- Im Stand steht das Bild weiterhin völlig still. Mit Rückwärtsgang bleiben Ort und Richtung im Bild stehen.",
        "- Neu: Das GPS vom Handy hilft mit, wenn das Radio im WLAN-Hotspot des Handys ist.",
        "- Dafür muss auf dem Handy eine App laufen, die das GPS im WLAN als NMEA über TCP bereitstellt, zum Beispiel GPS2IP auf dem iPhone.",
        "- Das Radio findet sie von selbst auf den Ports 11123, 10110, 4352 und 50000. Der Hotspot allein überträgt kein GPS.",
        "- Es gilt immer die bessere Quelle. In der Vollbildkarte steht bei GPS dann Empfang vom Handy.",
        "- Das Handy-GPS zählt nur für Karte und 3D-Fenster. Fahrtenbuch, Tempo und Tempolimit nutzen weiter das GPS des Radios.",
        "- Das Radio liest nur. Es schickt keinen Standort an das Handy und öffnet keinen eigenen Zugang.",
        "- Fahrt, Fahrtenbuch und Einstellungen bleiben beim Update erhalten.",
        "- Diese Version ist am Rechner mit nachgestellten Fahrten geprüft, noch nicht auf dem Radio und nicht mit einem echten Handy.",
        "@ 2.22.1 | 65 | 2027-01-01 | Karte in Fahrtrichtung und ohne Stillstand, in jedem Maßstab",
        "- Die Karte liegt jetzt in Fahrtrichtung: Was vor dem Auto liegt, ist oben. Das gilt auch für die Vollbildkarte.",
        "- Bisher lag Norden fest oben. Das N-Zeichen dreht jetzt mit und zeigt, wo Norden ist.",
        "- Im Stand und beim Rückwärtsfahren mit Rückwärtsgang bleibt die Ausrichtung stehen.",
        "- Die Streckenkarte im Fahrtenbuch bleibt nach Norden ausgerichtet.",
        "- In der Fahrt stand die Karte fast immer still und sprang dann bis zu 17 m weiter.",
        "- Jetzt fährt sie ohne Halt mit, solange der Standort regelmäßig kommt, auch wenn das nur alle 5 Sekunden ist.",
        "- Fällt eine Standortmeldung aus, steht die Karte weiterhin kurz, meist unter einer Sekunde.",
        "- Kommt der Standort nur alle 4 bis 5 Sekunden, steht das 3D-Fenster wie bisher zeitweise, bis gut eine Sekunde lang.",
        "- Im 3D-Fenster verschwanden Straßenkanten an Kreuzungen für ein bis zwei Bilder. Dieses Flackern ist behoben.",
        "- Es war vor allem im Design Vektor zu sehen, hell und dunkel. Gefunden und geprüft am Rechner.",
        "- Kam der Standort selten, wechselten Pfeil und Ring, Letzter Standort und der Kompass ständig hin und her.",
        "- Jetzt schalten sie erst um, wenn 10 Sekunden lang kein Standort kam. Bisher waren es 3 Sekunden.",
        "- Das 3D-Fenster blieb in der Fahrt oft ein Bild zu lange stehen und lief ungleichmäßig. Das ist behoben.",
        "- Das Cockpit zeichnet in der Fahrt jetzt bis zu 30 Bilder je Sekunde. Bisher waren es oft nur 20.",
        "- Verschiebt man die Vollbildkarte in der Fahrt, findet sie nach 20 Sekunden von selbst zum Auto zurück.",
        "- Weit herausgezoomt blieb die Karte leer. Jetzt zeigt sie in jedem Maßstab Straßen, Wasser und Grünflächen.",
        "- Dafür lädt sie bei weitem Maßstab gröbere Kartenausschnitte. Gebäude zeigt sie wie bisher bis zum Stadtmaßstab.",
        "- Bis die groben Ausschnitte geladen sind, zeigt die Karte rund um ihre Mitte die schon geladenen feinen.",
        "- In der Vollbildkarte steht bei Kartendaten nur noch dann werden geladen, wenn wirklich etwas geladen wird.",
        "- Ist die 3D-Fahrt abgeschaltet, zeigt das 3D-Fenster jetzt die Karte von oben mit dem Auto in der Mitte.",
        "- Dasselbe gilt in der Wärmepause. Die Meldung im Fenster entfällt.",
        "- Die Wärmepause steht stattdessen in den Einstellungen unter 3D-Fahrt und Messung.",
        "- Beim Fahren fährt die Karte im Fenster mit. Bisher standen in beiden Fällen nur Himmel und Boden im Fenster.",
        "- Himmel und Boden bleiben, wenn es für den Ort noch keine Kartenausschnitte gibt oder noch nie ein Standort bekannt war.",
        "- Die Karte lädt fehlende Ausschnitte jetzt auch im Stand und in der Wärmepause, solange sie zu sehen ist.",
        "- Sie lädt weiterhin nur bei eingeschalteter 3D-Fahrt. Ist das Cockpit verdeckt, lädt sie nichts.",
        "- Das Kartenbild wird beim Nachfahren jetzt in schmalen Streifen erneuert, einer je Bild. Solange bleibt das alte stehen.",
        "- Das beseitigt die kurze Lastspitze, die 2.22.0 bei jeder Erneuerung hatte. Gemessen am Rechner.",
        "- Das Radio misst die Kosten dieser Streifen jetzt selbst mit. Die Werte stehen unter 3D-Fahrt und Messung.",
        "- Ging das Kartenbild verloren, konnte die kleine Karte im Stand leer bleiben. Jetzt entsteht es sofort neu.",
        "- Beim Öffnen und Schließen der Vollbildkarte bleibt kein Kartenrahmen mehr leer. Bisher fehlte die kleine Karte kurz.",
        "- Zurück im Cockpit steht im 3D-Fenster das letzte Weltbild, bis das neue fertig ist. Bisher kurz nur Himmel und Boden.",
        "- Auch beim Wechsel von Hell, Dunkel oder Design bleibt das letzte Weltbild stehen, bis das neue fertig ist.",
        "- Ist die 3D-Fahrt aus oder in der Wärmepause, steht die Karte im 3D-Fenster nach der Rückkehr in die App sofort wieder da.",
        "- Mussten die ersten Kartenausschnitte geladen werden, blieb das 3D-Fenster im Stand oft leer. Jetzt baut sich die Welt auf.",
        "- War ein gespeicherter Kartenausschnitt beschädigt, blieb die 3D-Welt dort leer. Jetzt wird er neu geladen.",
        "- Kommt das Netz erst später, holt die 3D-Fahrt fehlende Ausschnitte auch im Stand nach.",
        "- Die Vollbildkarte braucht im Stand 17 bis 23 statt 23 bis 29 Zeichenaufrufe je Bild. Gemessen am Rechner.",
        "- Ist ein Kartenausschnitt nicht zu bekommen, fragt das Radio nicht mehr alle vier Sekunden nach.",
        "- Die Pausen wachsen von 4 auf 64 Sekunden, bei einer Ablehnung durch den Kartendienst von 30 Sekunden auf 32 Minuten.",
        "- Ein langsamer Abruf hält das Kartenbild nicht mehr auf. Derselbe Ausschnitt wird nicht mehr doppelt geladen.",
        "- Startet die Grafik des Radios nicht, zeigt das einfache Ersatzbild jetzt auch die Werte der neuen Anzeigen.",
        "- Das sind Bordspannung, Kurs, Drehzahlverlauf, Beschleunigung sowie WLAN, VPN und GPS.",
        "- Statt Karte und 3D-Welt zeigt das Ersatzbild weiterhin nur den Kartengrund sowie Himmel und Boden.",
        "- Im Eintrag zu 2.22.0 sind das Datum und die Beschreibung der Anordnung berichtigt.",
        "- Fahrt, Fahrtenbuch und Einstellungen bleiben beim Update erhalten.",
        "- Noch nicht enthalten: genauere Straßen- und Kreuzungsformen, amtliche Gebäude und das Deutschland-Straßenpaket.",
        "- Diese Version ist am Rechner geprüft, noch nicht auf dem Radio.",
        "@ 2.22.0 | 64 | 2027-01-01 | 3D-Fahrt in der Mitte, Anzeigen ringsum, Gebäude auf der Karte",
        "- Die 3D-Fahrt steht jetzt als Fenster in der Bildmitte. Tempo und Gang stehen links, die Karte rechts.",
        "- Die Drehzahl steht in Violett-Neon und Flutlicht links, in Vektor unter dem Fenster.",
        "- Der Balken für Beschleunigen und Bremsen steht unter dem Fenster, der Drehzahlverlauf links unter dem Tempo.",
        "- Der Tank steht rechts unter der Karte. Browser, Grokbot, YouTube und Apps bleiben unten.",
        "- Das gilt für Violett-Neon, Vektor und Flutlicht, jeweils hell und dunkel.",
        "- Wieder da aus dem früheren Dashboard: Bordspannung oben rechts, Kursband oben in der Mitte, Anzeigen für WLAN, VPN und GPS.",
        "- Ebenfalls wieder da: der Drehzahlverlauf der letzten 30 Sekunden und ein Balken für Beschleunigen und Bremsen.",
        "- Der Balken wird aus dem gemessenen Fahrzeugtempo berechnet.",
        "- Verbrauch und Motorleistung stehen weiter im Fahrtenbuch, weil sie Rechenmodelle sind und keine Messwerte.",
        "- Die kleine Karte und die Vollbildkarte zeigen jetzt die Gebäude von oben, dazu Straßen, Wasser und Grünflächen.",
        "- Die Karte nutzt dafür dieselben Kartenausschnitte wie die 3D-Fahrt. Bisher brauchte sie eigene Kartendaten, die fehlen konnten.",
        "- Keine Kartendaten und GPS fehlt stehen nicht mehr in der Karte. Bisher lag der Pfeil mitten über diesem Text.",
        "- Das 3D-Fenster ist nie leer. Beim Start, im Stand und ohne Standort zeigt es keinen Hinweistext mehr.",
        "- Einzige Meldung im Fenster ist in dieser Version die Wärmepause, siehe unten.",
        "- Ab dem Start steht dort die Welt am aktuellen oder zuletzt bekannten Standort. Beim Losfahren fährt sie los.",
        "- Dafür merkt sich das Radio den letzten Standort auch über einen Neustart. Er bleibt nur auf dem Radio.",
        "- Sind für einen Ort noch keine Kartenausschnitte geladen, zeigt das Fenster Himmel und Boden ohne Gebäude, bis sie da sind.",
        "- Zwei Finger auf der Karte vergrößern, verkleinern und verschieben sie in jede Richtung. Norden bleibt oben.",
        "- Nach dem Verschieben findet die kleine Karte nach acht Sekunden von selbst zum Auto zurück.",
        "- Im Vollbild bleibt der gewählte Ausschnitt bis zum Tipp auf das Fadenkreuz oder auf Auto.",
        "- Tempolimit-Schild, Meldungen, Türsymbol und Handbremse erscheinen im 3D-Fenster, nur solange sie anstehen.",
        "- Ist die 3D-Fahrt abgeschaltet oder macht sie eine Wärmepause, zeigt das Fenster Himmel und Boden des Designs.",
        "- Die Wärmepause steht dann als Meldung im Fenster.",
        "- Die 3D-Fahrt bleibt nach dem Update an. Wer sie ausdrücklich abgeschaltet hat, behält seine Wahl.",
        "- Fehlende Kartenausschnitte lädt auch die Karte nur, solange die 3D-Fahrt eingeschaltet ist.",
        "- Ohne Internet zeigt die Karte, was schon geladen wurde.",
        "- Noch nicht enthalten: genauere Straßen- und Kreuzungsformen, amtliche Gebäude und das Deutschland-Straßenpaket.",
        "- Diese Version ist am Rechner geprüft, noch nicht auf dem Radio.",

        "@ 2.21.1 | 63 | 2026-12-31 | Standort: Karte und 3D-Welt fahren mit",
        "- Die kleine Karte fährt jetzt mit dem Auto mit. Bisher blieb sie am ersten Standort stehen.",
        "- Karte und 3D-Welt zeigen den letzten bekannten Standort. GPS fehlt und Kein GPS stehen nur noch, wenn es gar keinen Standort gibt.",
        "- Bisher verschwand die 3D-Welt, sobald der Standort älter als drei Sekunden oder ungenau war. Jetzt bleibt sie stehen, bis der nächste kommt.",
        "- Die Straßen der kleinen Karte erscheinen gleich nach dem Start. Bisher fehlten sie, bis im Fahrtenbuch eine Fahrt geöffnet wurde.",
        "- Der GPS-Empfang wird ohne Standort regelmäßig neu angefordert, auch ohne gemeldete Satelliten. Bisher konnte er nach dem Start ausbleiben.",
        "- Schweigt der GPS-Empfänger, nutzen Karte und 3D-Welt andere Standortquellen des Radios, falls es welche hat.",
        "- Fahrtenbuch und Tempolimit nutzen weiter nur den GPS-Empfänger.",
        "- Ist der Standort älter als drei Sekunden, steht in der kleinen Karte Letzter Standort und das Auto erscheint als Ring.",
        "- Wer die Vollbildkarte verschiebt, behält seinen Ausschnitt. Ein Tipp auf Auto lässt die Karte wieder mitfahren.",
        "- Die 3D-Welt braucht weiter Kartenausschnitte aus dem Internet oder dem Zwischenspeicher. Der Standort selbst braucht kein Internet.",
        "- Nach einem vollständigen Neustart kennt das Radio bis zum ersten Empfang keinen letzten Standort.",
        "- Diese Korrektur ist am Rechner geprüft, noch nicht auf dem Radio.",

        "@ 2.21.0 | 62 | 2026-12-31 | Drei neue Cockpits mit 3D-Fahrt",
        "- Violett-Neon, Vektor und Flutlicht zeigen die Fahrt in drei neuen Cockpits, jeweils hell und dunkel.",
        "- Die bestehende Designwahl und eine laufende Fahrt bleiben beim Update erhalten.",
        "- Die 3D-Fahrt zeigt echte Kartenausschnitte. Ohne Kartendaten erscheint ein Hinweis.",
        "- Die 3D-Welt folgt dem Auto mit gut einer Sekunde Abstand, weil der Standort nur einmal je Sekunde kommt.",
        "- Beim Rückwärtsfahren steht die 3D-Welt, wenn das Auto den Rückwärtsgang meldet. Ohne Meldung dreht sie sich nach einigen Metern in die Bewegungsrichtung.",
        "- Nach dem Rangieren und nach dem Einschalten dreht die 3D-Welt in den ersten Sekunden der Fahrt in die Fahrtrichtung, ohne Sprung.",
        "- Noch nicht enthalten: genauere Straßen- und Kreuzungsformen, amtliche Gebäude und das Deutschland-Straßenpaket.",
        "- Die 3D-Fahrt ist bisher nur am Rechner geprüft. Wie flüssig und wie warm sie auf dem Radio läuft, misst diese Version selbst.",
        "- Die Fahrt ist nach dem Update an; ausdrücklich gespeichertes AUS bleibt erhalten. Abschalten ist unter Datenquellen möglich.",
        "- Automatische Kachelabrufe teilen OpenFreeMap die ungefähre Gegend mit. Fahrzeugkennung und Fahrtrouten werden nicht übertragen.",
        "- Der Gang erscheint als einzelne freigegebene Zahl oder Strich, Rückwärts als R. Die Handbremse erscheint nur bei frischem aktivem Signal.",
        "- Im ersten Gang nach dem Anfahren steht ein Strich: Ohne sicheres Richtungssignal ließe er sich mit dem Rückwärtsgang verwechseln.",
        "- Die Gangzahl beruht auf der 5-Gang-Abstufung dieses Autos. Sie ist bisher nur simuliert geprüft, nicht auf dem Radio.",
        "- Die unzuverlässige Fußpedalanzeige und ihre gelbe Verzögerungsanzeige entfallen.",
        "- Die kleine Karte bleibt genordet. Zwei Finger ändern den Maßstab; das Eckensymbol öffnet Vollbild und führt zurück.",
        "- Verlässt das Auto den Ausschnitt, zeigt eine Randmarke seine Richtung. Antippen zentriert einmal neu.",
        "- Die Streckenkarte im Fahrtenbuch hat klarere Straßen, eine Tempo-Legende und dieselben Farben wie die Minimap.",
        "- Bildzeiten und Gerätewerte werden lokal ohne Positionen gemessen. Diagnose und geschützter Export machen sie zugänglich.",
        "- Der Wärmeschutz pausiert die volle 3D-Fahrt mit sichtbarem Hinweis. Seine vorläufigen Schwellen sind noch nicht am Radio kalibriert.",

        "@ 2.20.0 | 61 | 2026-12-30 | Gang und Bremse im Cockpit",
        "- Apex, Maxim und Nitro zeigen Gang und Bremse jetzt direkt im Cockpit, in Hell und Dunkel, im eigenen Stil jedes Designs.",
        "- Der Gang wird aus Drehzahl und Tempo geschätzt und ist immer als Schätzung gekennzeichnet; ist er noch nicht sicher, steht ein Fragezeichen dabei.",
        "- Im Stand steht STAND statt eines Gangs. Ohne verlässliche Daten steht UNBEKANNT, beim Rollen ohne Kraftschluss AUSGEKUPPELT.",
        "- Der Rückwärtsgang erscheint, sobald das Radio ihn meldet – auch im Stand.",
        "- Die Handbremse hat eine eigene rote Zeile und wird jetzt jede Sekunde abgefragt statt alle drei Sekunden.",
        "- Ein Signal vom Bremspedal ist noch nicht bestätigt. Bis dahin steht PEDAL – und starkes Verzögern wird gelb angezeigt.",

        "@ 2.19.0 | 60 | 2026-12-30 | Streckenkarte im Fahrtenbuch",
        "- Jede Fahrt zeigt ihre Strecke jetzt auf einer echten Straßenkarte aus dem Offline-Kartenstand, ganz ohne Internet.",
        "- Bei der laufenden Fahrt steht die Karte wie eine Minimap immer mit Norden oben; nur der Pfeil dreht sich in Fahrtrichtung, der Maßstab passt sich dem Tempo an.",
        "- Die Spur ist nach Tempo eingefärbt; Lücken ohne GPS bleiben sichtbar und werden nicht erfunden.",
        "- Antippen vergrößert die Karte, Preis und Status wandern dann in die Kopfzeile.",
        "- Regen und Schnee im Cockpit sind bei Tag und Nacht deutlicher zu sehen.",
        "- Meine Garage zeigt nur noch, was es wirklich gibt; die Spritseite ist in Maxim und Nitro aufgeräumt.",

        "@ 2.18.0 | 59 | 2026-12-29 | Was ist neu",
        "- Neue Seite Was ist neu (Einstellungen, oben rechts): die installierte Version und was sich mit jedem Update geändert hat.",
        "- Jede neue Version bringt ab jetzt ihren eigenen Eintrag mit – ohne Eintrag wird kein Update gebaut.",

        "@ 2.17.0 | 58 | 2026-12-29 | Spritkosten automatisch",
        "- Das Fahrtenbuch rechnet die Spritkosten jeder Fahrt selbst aus, ohne dass etwas eingegeben werden muss.",
        "- Ohne Zugangsschlüssel gilt der bundesweite Tagespreis; regionale Preise lassen sich später freischalten.",
        "- Die Kosten stehen getrennt für Super E5 und E10, vorläufige Preise sind gekennzeichnet.",

        "@ 2.16.0 | 57 | 2026-12-29 | Verbrauch, Fahrgefühl und Energie",
        "- Der Verbrauch jeder Fahrt wird aus den Motordaten berechnet und am Tankstand nachjustiert – kein Profil mehr nötig.",
        "- Fahrten lassen sich im Fahrtenbuch löschen (zweimal tippen); die laufende Fahrt ist geschützt.",
        "- Die Fahrbahn läuft mit dem echten Tempo, und Gas geben sieht man als Schub im Bild.",
        "- Energie-Messung je Fahrt, im Stand und im Standby.",
        "- Sparprofil: Solange das Cockpit vorne ist und kein Video läuft, taktet der Prozessor leicht herunter.",

        "@ 2.15.0 | 56 | 2026-12-28 | Neue Designs Apex, Maxim und Nitro",
        "- Drei Design-Familien Apex, Maxim und Nitro, jede in Hell und Dunkel, mit wählbarer Akzentfarbe.",
        "- Der Tank schwappt als Flüssigkeit mit den Bewegungen des Autos.",
        "- Fahrtenbuch in den Einstellungen: Liste und Details jeder Fahrt mit Verlauf, Ereignissen, Messwerten und Spritkosten.",
        "- Weniger Stromverbrauch: Unveränderte Bilder werden nicht neu gezeichnet.",

        "@ 2.14.0 | 55 | 2026-12-28 | Türanzeige und Maxim-Tank",
        "- Das große Tür-Fenster des Radios bleibt aus; das kleine Türsymbol im Cockpit bleibt.",
        "- Im Design Maxim schwappt der Tank als Flüssigkeit.",

        "@ 2.13.0 | 54 | 2026-12-28 | Wetter im Cockpit",
        "- Wettereffekte am aktuellen Ort: Regen, Schnee, Nebel, Sonne, Sterne und Gewitter hinter den Instrumenten.",
        "- Frost- und Glättehinweis auch ohne Internet aus der Außentemperatur.",
        "- Wetter lässt sich in den Einstellungen unter Datenquellen abschalten.",
        "- Die Helligkeit nach dem Kombi-Dimmer geht beim Aufwachen nicht mehr verloren.",

        "@ 2.12.0 | 53 | 2026-12-27 | Fahrten überstehen Updates",
        "- Eine Fahrt geht von Motor an bis Motor aus; Start-Stopp teilt sie nicht mehr.",
        "- Kommt während der Fahrt ein Update, wird dieselbe Fahrt danach fortgesetzt.",

        "@ 2.11.0 | 52 | 2026-12-27 | Sicherheit und Datenschutz",
        "- Updates bleiben automatisch, auch während der Fahrt; das Fahrtenbuch wird vorher sauber gesichert.",
        "- Der Zugriff von außen ist standardmäßig geschlossen.",
        "- Viele kleine Korrekturen an Türen, Gurtwarnung, Dimmer und Meine Designs.",

        "@ 2.10.0 | 51 | 2026-12-27 | Eigene Animationen je Design",
        "- Jedes Cockpit-Design hat seine eigene Startanimation und eigene Bewegungen beim Fahren.",

        "@ 2.9.0 | 50 | 2026-12-27 | Design Maxim und Meine Designs",
        "- Neues Design Maxim im Stil eines Rennspiels.",
        "- Meine Designs: bis zu sechs eigene Designs speichern, umbenennen und löschen.",
        "- Der Türstatus erscheint als kleines Symbol links vom VW-Zeichen.",

        "@ 2.8.0 | 49 | 2026-12-27 | Fahrtenbuch und Kombi-Dimmer",
        "- Privates Fahrtenbuch: Jede Fahrt wird nur auf dem Radio gespeichert.",
        "- Gurthinweis für Fahrer und Beifahrer.",
        "- Bei ausgeschalteter Elektronik steht ein Strich statt falscher Zahlen.",
        "- Die Displayhelligkeit folgt bei Licht dem Dimmer im Kombi-Instrument (abschaltbar).",

        "@ 2.7.0 | 48 | 2026-12-27 | K706 Flow und Meine Garage",
        "- Mehr Bewegung im Cockpit: Lichtspur am Tempoband, Impuls beim Beschleunigen, weiche Seitenwechsel.",
        "- Meine Garage: Flow Aus, Dezent oder Lebendig, Bewegung reduzieren und Abzeichen für die Einrichtung.",

        "@ 2.6.5 | 47 | 2026-12-27 | Korrektur nach Updates",
        "- Nach einem Update bleibt das schnelle Cockpit aktiv und fällt nicht mehr grundlos in den Ersatzmodus.",

        "@ 2.6.4 | 46 | 2026-12-27 | Dezente Tempowarnung",
        "- Bei Überschreitung bleibt die Zahl weiß, nur ein roter Ring liegt ums Schild; ein grüner Ring zeigt: Limit eingehalten.",
        "- Die angezeigte Version stimmt wieder.",

        "@ 2.6.3 | 45 | 2026-12-27 | Updates funktionieren wieder",
        "- Das Radio erkennt neue Versionen jetzt richtig als echt und installiert sie.",

        "@ 2.6.2 | 44 | 2026-12-27 | Stabilität",
        "- Stabilerer Bildaufbau; hängt die Grafik, wechselt das Cockpit sicher in den Ersatzmodus.",

        "@ 2.6.1 | 43 | 2026-12-27 | Stabilität",
        "- Kein schwarzer Startbildschirm mehr bei Grafikfehlern; das Cockpit wechselt dann in den Ersatzmodus.",

        "@ 2.6.0 | 42 | 2026-12-27 | Schnelleres Cockpit",
        "- Das Cockpit läuft mit einem eigenen, schnellen Grafikkern; bei Problemen springt der bisherige Modus ein.",

        "@ 2.5.16 | 41 | 2026-12-27 | Korrektur",
        "- Kein kurzes Flackern am Rand mehr beim Einblenden der Systemleiste.",

        "@ 2.5.15 | 40 | 2026-12-26 | Weniger Wärme",
        "- Das Cockpit zeichnet nur so oft neu, wie sich wirklich etwas bewegt – weniger Last und Wärme.",
        "- Porzellan: Die Tankanzeige wird bei ungültigem Wert abgedimmt.",

        "@ 2.5.14 | 39 | 2026-12-26 | Feinschliff der Designs",
        "- Die Tankanzeige wird bei ungültigem Wert abgedimmt (Amethyst, Clubsport), die Tempo-Zeiger sind schärfer.",

        "@ 2.5.13 | 38 | 2026-12-26 | Neue Cockpit-Designs",
        "- Drei neue Designs Amethyst, Clubsport und Porzellan, getrennt für Tag und Nacht wählbar.",

        "@ 2.5.12 | 37 | 2026-12-26 | Verlässliche Tempowarnung",
        "- Neues VW-Emblem.",
        "- Die Tempowarnung kommt nur noch bei bestätigter Überschreitung, das Tempolimit wechselt stabiler.",

        "@ 2.5.11 | 36 | 2026-12-26 | Dezente Warnung",
        "- Überschreitungen werden standardmäßig dezent gezeigt, die Zahl bleibt neutral; die deutliche Warnung ist wählbar.",

        "@ 2.5.10 | 35 | 2026-12-26 | Tempolimit-Schild",
        "- Das Tempolimit-Schild bleibt stehen, bis ein Wechsel bestätigt ist.",
        "- Eine deutliche Warnung mit Warnfarbe ist wählbar.",

        "@ 2.5.9 | 34 | 2026-12-26 | Rückfahrkamera",
        "- Die Umschaltung der Rückfahrkamera ist in der Diagnose zu sehen.",

        "@ 2.5.8 | 33 | 2026-12-26 | VW-Emblem",
        "- VW-Emblem mittig in der Statusleiste, das Herstellerlogo ist abschaltbar.",

        "@ 2.5.7 | 32 | 2026-12-26 | Tempoanzeige und Farben",
        "- Tempoanzeige 0 bis 160 mit Überlaufbereich und ein Farbwähler für eigene Farben.",

        "@ 2.5.6 | 31 | 2026-12-26 | Tempolimit und Farbseite",
        "- Das Tempolimit reagiert schneller.",
        "- Eigene Seite für Farben sowie Hell und Dunkel.",

        "@ 2.5.5 | 30 | 2026-12-26 | Ruhige Anzeige",
        "- Tempo und Drehzahl springen nicht mehr zwischen Nachbarwerten hin und her, Messfehler werden ausgefiltert.",
        "- Akzentfarben für Tag und Nacht wählbar.",

        "@ 2.5.4 | 29 | 2026-12-26 | Neue Aufteilung",
        "- Drehzahl links, Tempo in der Mitte, darunter eine Lastanzeige mit Nm und kW.",

        "@ 2.5.3 | 28 | 2026-12-26 | Tempoband",
        "- Oben läuft ein Tempoband von 0 bis 180 km/h mit Marke für das Tempolimit.",
        "- Beim Bremsen wird kein unsinniges Motormoment mehr angezeigt.",

        "@ 2.5.2 | 27 | 2026-12-26 | Flüssige Werte",
        "- Tempo und Drehzahl laufen flüssig, die Messwerte kommen etwa zehnmal pro Sekunde.",
        "- Tank als schwappende Flüssigkeit, kompaktere Kacheln; die Home-Taste führt zurück zum Cockpit.",

        "@ 2.5.1 | 26 | 2026-12-26 | Neues Cockpit",
        "- Neues Cockpit mit Drehzahl, Tempo, Tempolimit aus Offline-Karten und berechnetem Motormoment.",
        "- Startkacheln, App-Übersicht, Einstellungen und Diagnose.",

        "@ 2.5 | 25 | 2026-12-26 | Automatische Updates",
        "- Das Radio holt neue Versionen selbst und installiert sie automatisch.",
    };
    // END-CHANGELOG

    /** Zeilen für den Renderer (setLines 8): erste Zeile "# versionName | versionCode" (installiert), danach TEXT. */
    static String[] lines() {
        String[] l = new String[TEXT.length + 1];
        l[0] = "# " + BuildInfo.VERSION + " | " + BuildInfo.CODE;
        System.arraycopy(TEXT, 0, l, 1, TEXT.length);
        return l;
    }
}
