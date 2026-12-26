import AppIntents

// Azioni per Comandi Rapidi, Siri e Spotlight. Solo lettura: password, registrazione ed eliminazione
// delle dita si fanno soltanto dalla finestra, con la password di login.

struct StatoImpronta: AppIntent {
    static let title: LocalizedStringResource = "Stato del lettore d'impronte"
    static let description = IntentDescription("Dice se lettore, servizio, sudo e sblocco dello schermo sono attivi.")
    static let openAppWhenRun = false

    func perform() async throws -> some IntentResult & ReturnsValue<String> & ProvidesDialog {
        let s = Stato.leggi()
        let sblocco = s.sblocco && s.password && s.accessibilita
        let t = "Lettore \(s.lettore ? "pronto" : "non trovato"), servizio \(s.servizio ? "attivo" : "fermo"), "
            + "sudo con il dito \(s.sudo ? "attivo" : "spento"), sblocco schermo \(sblocco ? "attivo" : s.sblocco ? "da completare" : "spento")"
        return .result(value: t, dialog: "\(t)")
    }
}

struct ElencoDita: AppIntent {
    static let title: LocalizedStringResource = "Elenca dita registrate"
    static let description = IntentDescription("Restituisce i nomi delle dita registrate, senza alcun dato dell'impronta.")
    static let openAppWhenRun = false

    func perform() async throws -> some IntentResult & ReturnsValue<[String]> & ProvidesDialog {
        let d = ditaRegistrate().map { nomeBello($0).capitalized }
        return .result(value: d, dialog: "\(d.isEmpty ? "Nessun dito registrato" : d.joined(separator: ", "))")
    }
}

struct ComandiImpronta: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: StatoImpronta(), phrases: ["Stato di \(.applicationName)"],
                    shortTitle: "Stato del lettore", systemImageName: "touchid")
        AppShortcut(intent: ElencoDita(), phrases: ["Dita registrate in \(.applicationName)"],
                    shortTitle: "Dita registrate", systemImageName: "hand.raised.fingers.spread")
    }
}
