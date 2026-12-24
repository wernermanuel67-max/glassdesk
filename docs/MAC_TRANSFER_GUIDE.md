# MacBook Air M2 – Kurzanleitung (ca. 5–10 Minuten)

Alle Swift-Dateien und das Xcode-Projekt wurden bereits komplett auf deinem CachyOS-PC erstellt. Auf dem MacBook Air sind nur diese 4 Schritte nötig:

1. **Übertragen:** Erstelle am PC mit `./scripts/export_for_mac.sh` die ZIP-Datei `ManuSecondScreen-iPad.zip` und kopiere sie per USB-Stick/AirDrop/Git auf das MacBook Air.
2. **Öffnen:** ZIP entpacken und `ManuSecondScreen.xcodeproj` per Doppelklick in **Xcode** öffnen.
3. **Signieren:**
   - Links oben auf **ManuSecondScreen** (blaues Projekt-Icon) klicken → Tab **Signing & Capabilities**.
   - Bei **Team** deine Apple-ID (Personal Team) auswählen.
   - Falls Bundle-ID vergeben ist, `dev.manu.secondscreen` z. B. in `dev.manu.secondscreen.ipad` ändern.
4. **Installieren:**
   - iPad 8 per Lightning-Kabel anschließen und oben in Xcode als Ziel auswählen.
   - **Run (⌘R)** drücken.
   - Auf dem iPad einmalig unter *Einstellungen → Allgemein → VPN & Geräteverwaltung* dem Entwicklerprofil vertrauen.

> **Hinweis:** Mit einer kostenlosen Apple-ID gilt die Signierung 7 Tage. Danach einfach kurz per Lightning anschließen und erneut **⌘R** drücken.
