// Impronta.app — stato del lettore GXFP5130 e aggiornamento della password di sblocco, senza Terminale.
import SwiftUI
import IOKit
import OpenDirectory

let gxfpTool = "/usr/local/bin/gxfp_fp"
let user = NSUserName()

struct Stato {
    var lettore = false, servizio = false, sudo = false, sblocco = false, password = false, accessibilita = true
    var ultima = ""
    var tocco: String?          // sempre, alimentatore, mai; nil = servizio vecchio o occupato
    var driverTocco = false, accesso = false, accessoPronto = false, sospesa = false

    static func leggi() -> Stato {
        var s = Stato()
        let svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("GXFP5130"))
        s.lettore = svc != 0
        if svc != 0 { IOObjectRelease(svc) }
        let fm = FileManager.default
        s.servizio = fm.fileExists(atPath: "/var/run/gxfpd.sock")
        s.sudo = (try? String(contentsOfFile: "/etc/pam.d/sudo_local", encoding: .utf8))?.contains("pam_gxfp.so") ?? false
        if s.servizio { s.leggiServizio() }
        s.accessoPronto = fm.fileExists(atPath: "/Library/LaunchAgents/local.gxfp-login.plist")
        s.sblocco = fm.fileExists(atPath: "/Library/LaunchAgents/local.gxfp-agent.plist")
        s.password = esegui("/usr/bin/security", ["find-generic-password", "-s", "gxfp-unlock", "-a", user,
                                                 "/Library/Keychains/System.keychain"]) == 0
        if let log = try? String(contentsOfFile: "/tmp/gxfp-agent.log", encoding: .utf8) {
            let righe = log.split(separator: "\n")
            if let i = righe.lastIndex(where: { $0.contains("manca il permesso") }) {
                s.accessibilita = righe[(i + 1)...].contains { $0.contains("sbloccato") }
            }
        }
        if let log = try? String(contentsOfFile: "/var/log/gxfpd.log", encoding: .utf8),
           let r = log.split(separator: "\n").last(where: { $0.hasPrefix("20") && ($0.contains("punteggio") || $0.contains("chiave")) }) {
            s.ultima = descrivi(String(r))
        }
        return s
    }

    // "STATO tocco=sempre driver=1 accesso=0 sospesa=0"
    mutating func leggiServizio() {
        guard let r = chiediServizio("STATUS\n"), r.hasPrefix("STATO ") else { return }
        for c in r.split(separator: " ").dropFirst() {
            let kv = c.split(separator: "=", maxSplits: 1).map(String.init)
            guard kv.count == 2 else { continue }
            switch kv[0] {
            case "tocco": tocco = kv[1]
            case "driver": driverTocco = kv[1] == "1"
            case "accesso": accesso = kv[1] == "1"
            case "sospesa": sospesa = kv[1] == "1"
            default: break
            }
        }
    }

    // "20261221-182644 sblocco utente: punteggio 25" -> "21/12 18:26 · sblocco · punteggio 25"
    static func descrivi(_ r: String) -> String {
        let p = r.split(separator: " ", maxSplits: 1)
        guard p.count == 2, p[0].count == 15 else { return r }
        let t = Array(p[0])
        let quando = "\(String(t[6...7]))/\(String(t[4...5])) \(String(t[9...10])):\(String(t[11...12]))"
        var cosa = String(p[1])
        cosa = cosa.replacingOccurrences(of: "verify \(user): ", with: "sudo · ")
        cosa = cosa.replacingOccurrences(of: "accesso \(user): ", with: "accesso · ")
        cosa = cosa.replacingOccurrences(of: "sblocco \(user): ", with: "sblocco · ")
        return "\(quando) · \(cosa)"
    }
}

/// Una domanda al servizio; nil se non risponde entro mezzo secondo (per esempio sta leggendo un dito).
func chiediServizio(_ domanda: String) -> String? {
    let s = socket(AF_UNIX, SOCK_STREAM, 0)
    guard s >= 0 else { return nil }
    defer { close(s) }
    var a = sockaddr_un()
    a.sun_family = sa_family_t(AF_UNIX)
    let percorso = Array("/var/run/gxfpd-agent.sock".utf8)
    withUnsafeMutableBytes(of: &a.sun_path) { $0.copyBytes(from: percorso) }
    var on: Int32 = 1, t = timeval(tv_sec: 0, tv_usec: 500_000)
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, socklen_t(MemoryLayout<Int32>.size))
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, socklen_t(MemoryLayout<timeval>.size))
    let ok = withUnsafePointer(to: &a) {
        $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(s, $0, socklen_t(MemoryLayout<sockaddr_un>.size)) }
    }
    guard ok == 0, send(s, domanda, domanda.utf8.count, 0) == domanda.utf8.count else { return nil }
    var b = [UInt8](repeating: 0, count: 256)
    let n = recv(s, &b, b.count, 0)
    return n > 0 ? String(decoding: b[0..<n], as: UTF8.self).trimmingCharacters(in: .newlines) : nil
}

/// Cambia un'opzione del servizio. L'autorizzazione la chiede macOS: impronta o password. nil = riuscito.
func cambiaOpzione(_ cosa: String, _ valore: String) -> String? {
    var err: NSDictionary?
    let r = NSAppleScript(source: "do shell script \(asStr("'\(gxfpTool)' \(cosa) \(valore)")) with administrator privileges")?
        .executeAndReturnError(&err)
    if r != nil { return nil }
    if (err?[NSAppleScript.errorNumber] as? Int) == -128 { return "annullato" }
    return (err?[NSAppleScript.errorMessage] as? String) ?? "errore"
}

@discardableResult
func esegui(_ path: String, _ args: [String]) -> Int32 {
    let p = Process()
    p.executableURL = URL(fileURLWithPath: path)
    p.arguments = args
    p.standardOutput = FileHandle.nullDevice
    p.standardError = FileHandle.nullDevice
    do { try p.run() } catch { return -1 }
    p.waitUntilExit()
    return p.terminationStatus
}

func passwordGiusta(_ pw: String) -> Bool {
    guard let node = try? ODNode(session: ODSession.default(), type: ODNodeType(kODNodeTypeLocalNodes)),
          let rec = try? node.record(withRecordType: kODRecordTypeUsers, name: user, attributes: nil)
    else { return false }
    return (try? rec.verifyPassword(pw)) != nil
}

func asStr(_ s: String) -> String {
    "\"" + s.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"") + "\""
}

/// Esegue un comando come root: la password di login (sei amministratore) lo autorizza, senza altre richieste.
func comeRoot(_ cmd: String, _ pw: String, _ err: inout NSDictionary?) -> NSAppleEventDescriptor? {
    NSAppleScript(source: "do shell script \(asStr(cmd)) with administrator privileges password \(asStr(pw))")?
        .executeAndReturnError(&err)
}

func ditaRegistrate() -> [String] {
    guard let t = try? String(contentsOfFile: "/Library/Application Support/Impronta/dita.txt", encoding: .utf8)
    else { return [] }
    return t.split(separator: "\n").map(String.init).filter { $0 == user || $0.hasPrefix(user + "-") }.sorted()
}

func nomeBello(_ n: String) -> String {
    n == user ? "dito principale" : String(n.dropFirst(user.count + 1)).replacingOccurrences(of: "-", with: " ")
}

/// Salva la password per lo sblocco: un'unica richiesta. La stessa password (sei amministratore) autorizza
/// il comando root; la password viaggia in una FIFO privata, mai sulla riga di comando né su disco.
func salvaPassword(_ pw: String) -> String? {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("impronta-\(getpid())")
    try? FileManager.default.removeItem(at: dir)
    guard (try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false,
                                                    attributes: [.posixPermissions: 0o700])) != nil
    else { return "cartella temporanea non creata" }
    defer { try? FileManager.default.removeItem(at: dir) }
    let fifo = dir.appendingPathComponent("p").path
    guard mkfifo(fifo, 0o600) == 0 else { return "FIFO non creata" }

    // scrittore: aspetta (max 60 s) che il comando root apra la FIFO
    let scritto = DispatchSemaphore(value: 0)
    DispatchQueue.global().async {
        let fine = Date().addingTimeInterval(60)
        var fd: Int32 = -1
        while fd < 0 && Date() < fine {
            fd = open(fifo, O_WRONLY | O_NONBLOCK)
            if fd < 0 { usleep(50_000) }
        }
        if fd >= 0 {
            _ = fcntl(fd, F_SETFL, 0)
            var dati = Array((pw + "\n").utf8)
            _ = dati.withUnsafeBytes { write(fd, $0.baseAddress, $0.count) }
            for i in dati.indices { dati[i] = 0 }
            close(fd)
        }
        scritto.signal()
    }
    var err: NSDictionary?
    let out = comeRoot("'\(gxfpTool)' setpw-stdin '\(user)' < '\(fifo)'", pw, &err)
    if out == nil {
        // sblocca lo scrittore se il comando non ha mai aperto la FIFO
        let fd = open(fifo, O_RDONLY | O_NONBLOCK); if fd >= 0 { close(fd) }
        _ = scritto.wait(timeout: .now() + 2)
        let msg = (err?[NSAppleScript.errorMessage] as? String) ?? "errore sconosciuto"
        return msg.contains("Password sbagliata") ? "password sbagliata" : msg
    }
    _ = scritto.wait(timeout: .now() + 2)
    return (out?.stringValue ?? "").contains("salvata") ? nil : (out?.stringValue ?? "risposta inattesa")
}

/// Registrazione di un dito: gxfp_fp enroll-app gira come root (servizio fermo nel frattempo) e scrive
/// l'avanzamento in una FIFO privata che l'app legge riga per riga.
final class Registrazione: ObservableObject {
    enum Fase { case pronto, appoggia, alza, finita, errore }
    @Published var fase = Fase.pronto
    @Published var passo = 0
    @Published var totale = 30
    @Published var zona = ""
    @Published var nota = ""
    @Published var esito = ""
    private var fdLettura: Int32 = -1

    func avvia(nome: String, pw: String) {
        fase = .appoggia; passo = 0; nota = "Avvio del sensore…"; zona = ""; esito = ""
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("impronta-reg-\(getpid())")
        try? FileManager.default.removeItem(at: dir)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false,
                                                 attributes: [.posixPermissions: 0o700])
        let fifo = dir.appendingPathComponent("p").path
        guard mkfifo(fifo, 0o600) == 0 else { fine(false, "FIFO non creata"); return }

        DispatchQueue.global().async { [weak self] in        // lettore
            let fd = open(fifo, O_RDONLY)
            guard let self, fd >= 0 else { return }
            self.fdLettura = fd
            let fh = FileHandle(fileDescriptor: fd, closeOnDealloc: false)
            var resto = Data()
            while true {
                let d = fh.availableData
                if d.isEmpty { break }
                resto.append(d)
                while let i = resto.firstIndex(of: 10) {
                    let riga = String(decoding: resto[resto.startIndex..<i], as: UTF8.self)
                    resto.removeSubrange(resto.startIndex...i)
                    DispatchQueue.main.async { self.interpreta(riga) }
                }
            }
            close(fd); self.fdLettura = -1
        }
        DispatchQueue.global().async { [weak self] in        // comando root
            let plist = "/Library/LaunchDaemons/local.gxfpd.plist"
            let cmd = "launchctl bootout system \(plist) 2>/dev/null; sleep 1; " +
                      "'\(gxfpTool)' enroll-app '\(nome)' > '\(fifo)' 2>&1; rc=$?; " +
                      "launchctl bootstrap system \(plist); exit $rc"
            var err: NSDictionary?
            let out = comeRoot(cmd, pw, &err)
            // se il comando non ha mai aperto la FIFO, sblocca il lettore
            let w = open(fifo, O_WRONLY | O_NONBLOCK); if w >= 0 { close(w) }
            DispatchQueue.main.async {
                guard let self else { return }
                if self.fase == .finita || self.fase == .errore { return }
                if out == nil {
                    let m = (err?[NSAppleScript.errorMessage] as? String) ?? "errore"
                    self.fine(false, m.contains("incorrect") || m.contains("errat") ? "password sbagliata" : m)
                } else {
                    self.fine(false, "registrazione interrotta")
                }
            }
            try? FileManager.default.removeItem(at: dir)
        }
    }

    func annulla() {
        if fdLettura >= 0 { close(fdLettura); fdLettura = -1 }   // il comando root si ferma alla prossima riga
        fine(false, "annullata: il sensore torna libero entro un minuto")
    }

    private func fine(_ ok: Bool, _ msg: String) { fase = ok ? .finita : .errore; esito = msg }

    private func interpreta(_ r: String) {
        if r.hasPrefix("["), let ch = r.firstIndex(of: "]") {
            let nums = r[r.index(after: r.startIndex)..<ch].split(separator: "/")
            if nums.count == 2 {
                passo = Int(nums[0].trimmingCharacters(in: .whitespaces)) ?? passo
                totale = Int(nums[1]) ?? totale
            }
            if let z = r.range(of: "appoggia il dito: ") { zona = String(r[z.upperBound...]) }
            fase = .appoggia
        } else if r.contains("alza il dito") {
            fase = .alza; nota = ""
        } else if r.contains("ok:") {
            nota = "Presa"
        } else if r.contains("immagine povera") || r.contains("cattura non riuscita") {
            nota = "Immagine poco chiara, riappoggia"
        } else if r.hasPrefix("Registrato") {
            fine(true, "Dito registrato")
        } else if r.contains("incompleta") || r.contains("Tempo scaduto") || r.contains("non riuscito")
                    || r.contains("mancante") || r.contains("apertura sensore") || r.contains("attivazione") {
            fine(false, r.trimmingCharacters(in: .whitespaces))
        }
    }
}

struct FoglioRegistra: View {
    @Environment(\.dismiss) private var chiudi
    @StateObject private var reg = Registrazione()
    @State private var mano = "destro"
    @State private var dito = "pollice"
    @State private var pw = ""
    let esistenti: [String]
    let fatto: () -> Void
    private let dita = ["pollice", "indice", "medio", "anulare", "mignolo"]

    var nome: String { "\(user)-\(dito)-\(mano)" }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Registra un dito").font(.headline)
            switch reg.fase {
            case .pronto: scelta
            case .appoggia, .alza: avanzamento
            case .finita, .errore: risultato
            }
        }
        .padding(20).frame(width: 400)
    }

    var scelta: some View {
        VStack(alignment: .leading, spacing: 12) {
            Picker("Dito", selection: $dito) { ForEach(dita, id: \.self) { Text($0.capitalized) } }
            Picker("Mano", selection: $mano) {
                Text("Destra").tag("destro"); Text("Sinistra").tag("sinistro")
            }.pickerStyle(.segmented)
            if esistenti.contains(nome) {
                Label("Questo dito è già registrato: verrà sostituito.", systemImage: "exclamationmark.triangle")
                    .foregroundStyle(.orange).font(.callout)
            }
            Text("Servono 30 pressioni sul tasto di accensione, circa 2 minuti. Appoggia senza premere e segui la zona indicata.")
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            SecureField("Password di login", text: $pw).onSubmit(inizia)
            HStack {
                Spacer()
                Button("Annulla") { chiudi() }.keyboardShortcut(.cancelAction).glassButton()
                Button("Inizia", action: inizia).keyboardShortcut(.defaultAction).glassProminentButton().disabled(pw.isEmpty)
            }
        }
    }

    var avanzamento: some View {
        VStack(spacing: 14) {
            Image(systemName: "touchid")
                .font(.system(size: 64))
                .foregroundStyle(reg.fase == .alza ? Color.green : Color.accentColor)
                .symbolEffect(.pulse, isActive: reg.fase == .appoggia)
            Text(reg.fase == .alza ? "Alza il dito" : (reg.passo == 0 ? "Preparazione…" : "Appoggia il dito"))
                .font(.title3.bold())
            if !reg.zona.isEmpty && reg.fase == .appoggia {
                Text("Zona: \(reg.zona)").foregroundStyle(.secondary)
            }
            ProgressView(value: Double(max(reg.passo - 1, 0)), total: Double(reg.totale))
            Text("Pressione \(max(reg.passo, 1)) di \(reg.totale)").font(.callout).foregroundStyle(.secondary)
            if !reg.nota.isEmpty { Text(reg.nota).font(.callout).foregroundStyle(.secondary) }
            HStack { Spacer(); Button("Annulla") { reg.annulla() }.keyboardShortcut(.cancelAction).glassButton() }
        }.frame(maxWidth: .infinity)
    }

    var risultato: some View {
        VStack(spacing: 12) {
            Image(systemName: reg.fase == .finita ? "checkmark.circle.fill" : "xmark.octagon.fill")
                .font(.system(size: 48)).foregroundStyle(reg.fase == .finita ? .green : .red)
            Text(reg.fase == .finita ? "\(nomeBello(nome).capitalized) registrato" : "Registrazione non riuscita")
                .font(.title3.bold())
            if reg.fase == .errore { Text(reg.esito).foregroundStyle(.secondary).multilineTextAlignment(.center) }
            HStack { Spacer(); Button("Chiudi") { fatto(); chiudi() }.keyboardShortcut(.defaultAction).glassProminentButton() }
        }.frame(maxWidth: .infinity)
    }

    func inizia() {
        guard !pw.isEmpty else { return }
        let p = pw; pw = ""
        reg.avvia(nome: nome, pw: p)
    }
}

struct FoglioElimina: View {
    @Environment(\.dismiss) private var chiudi
    let nome: String
    let fatto: (String?) -> Void
    @State private var pw = ""
    @State private var lavoro = false

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Eliminare \(nomeBello(nome))?").font(.headline)
            Text("Vengono cancellate la sua registrazione e le sue immagini. Le altre dita restano.")
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            SecureField("Password di login", text: $pw).onSubmit(elimina)
            HStack {
                if lavoro { ProgressView().controlSize(.small) }
                Spacer()
                Button("Annulla") { chiudi() }.keyboardShortcut(.cancelAction).glassButton()
                Button("Elimina", role: .destructive, action: elimina).glassButton().disabled(pw.isEmpty || lavoro)
            }
        }.padding(20).frame(width: 360)
    }

    func elimina() {
        guard !pw.isEmpty, !lavoro else { return }
        lavoro = true
        let p = pw, n = nome
        DispatchQueue.global().async {
            var err: NSDictionary?
            let out = comeRoot("'\(gxfpTool)' delete '\(n)'", p, &err)
            let m = out == nil ? ((err?[NSAppleScript.errorMessage] as? String) ?? "errore") : nil
            DispatchQueue.main.async { lavoro = false; pw = ""; fatto(m); chiudi() }
        }
    }
}

struct Nome: Identifiable { let id: String }

struct Riga: View {
    let titolo: String, ok: Bool, dettaglio: String
    var body: some View {
        HStack(alignment: .firstTextBaseline) {
            Image(systemName: ok ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
                .foregroundStyle(ok ? .green : .orange)
            Text(titolo)
            Spacer()
            Text(dettaglio).foregroundStyle(.secondary)
        }
    }
}

struct Vista: View {
    @State private var s = Stato.leggi()
    @State private var foglio = false
    @State private var pw = ""
    @State private var lavoro = false
    @State private var messaggio: String?
    @State private var errore = false
    @State private var dita = ditaRegistrate()
    @State private var registra = false
    @State private var daEliminare: String?
    let timer = Timer.publish(every: 5, on: .main, in: .common).autoconnect()

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack(spacing: 12) {
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 48, height: 48)
                VStack(alignment: .leading) {
                    Text("Impronta").font(.title2.bold())
                    Text("Lettore Goodix nel tasto di accensione").foregroundStyle(.secondary)
                }
            }
            VStack(spacing: 10) {
                    Riga(titolo: "Lettore", ok: s.lettore, dettaglio: s.lettore ? "pronto" : "kext non caricato")
                    Riga(titolo: "Servizio", ok: s.servizio, dettaglio: s.servizio ? "attivo" : "fermo")
                    Riga(titolo: "sudo con il dito", ok: s.sudo, dettaglio: s.sudo ? "attivo" : "spento")
                    Riga(titolo: "Sblocco schermo", ok: s.sblocco && s.password && s.accessibilita,
                         dettaglio: !s.sblocco ? "spento" : !s.password ? "manca la password"
                            : !s.accessibilita ? "manca il permesso Accessibilità" : "attivo")
                    if s.sospesa {
                        Label("Impronta sospesa per troppi errori: blocca lo schermo (⌃⌘Q) e sbloccalo con la password.",
                              systemImage: "lock.trianglebadge.exclamationmark")
                            .foregroundStyle(.orange).font(.callout)
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }
            }.padding(14).glassCard()
            if let t = s.tocco { opzioni(t) }
            VStack(alignment: .leading, spacing: 8) {
                Text("Dita registrate").font(.headline)
                VStack(alignment: .leading, spacing: 8) {
                    if dita.isEmpty {
                        Text("Nessun dito nell'elenco").foregroundStyle(.secondary)
                    }
                    ForEach(dita, id: \.self) { d in
                        HStack {
                            Image(systemName: "touchid").foregroundStyle(.secondary)
                            Text(nomeBello(d).capitalized)
                            Spacer()
                            Button { daEliminare = d } label: { Image(systemName: "minus.circle") }
                                .buttonStyle(.borderless).help("Elimina questo dito")
                                .disabled(dita.count == 1)
                        }
                    }
                    Button("Registra un dito…", systemImage: "plus") { registra = true }.glassButton().padding(.top, 4)
                }.frame(maxWidth: .infinity, alignment: .leading)
            }.padding(14).glassCard()
            if !s.ultima.isEmpty {
                Text("Ultimo uso: \(s.ultima)").font(.callout).foregroundStyle(.secondary)
            }
            if let m = messaggio {
                Label(m, systemImage: errore ? "xmark.octagon.fill" : "checkmark.seal.fill")
                    .foregroundStyle(errore ? .red : .green)
            }
            HStack {
                Button("Registro…") {
                    NSWorkspace.shared.open(URL(fileURLWithPath: "/var/log/gxfpd.log"))
                }.glassButton()
                Spacer()
                Button("Aggiorna password di sblocco…") { pw = ""; foglio = true }
                    .keyboardShortcut(.defaultAction).glassProminentButton()
                    .disabled(!s.sblocco)
            }
        }
        .padding(.horizontal, 20).padding(.bottom, 20).padding(.top, 8)
        .frame(width: 440)
        .background(WindowGlass().ignoresSafeArea())
        .onReceive(timer) { _ in s = Stato.leggi(); dita = ditaRegistrate() }
        .sheet(isPresented: $foglio) { foglioPassword }
        .sheet(isPresented: $registra) {
            FoglioRegistra(esistenti: dita) { dita = ditaRegistrate(); s = Stato.leggi() }
        }
        .sheet(item: Binding(get: { daEliminare.map { Nome(id: $0) } }, set: { daEliminare = $0?.id })) { n in
            FoglioElimina(nome: n.id) { e in
                dita = ditaRegistrate()
                errore = e != nil
                messaggio = e.map { "Non eliminato: \($0)" } ?? "\(nomeBello(n.id).capitalized) eliminato"
            }
        }
    }

    func opzioni(_ tocco: String) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            Picker("Risveglia con il tocco", selection: Binding(get: { tocco }, set: { cambia("tocco", $0) })) {
                Text("Sempre").tag("sempre")
                Text("Con l'alimentatore").tag("alimentatore")
                Text("Mai").tag("mai")
            }.disabled(!s.driverTocco || lavoro)
            if !s.driverTocco {
                Text("Serve il driver 0.2.0 o successivo.").font(.callout).foregroundStyle(.secondary)
            }
            if s.accessoPronto {
                Toggle("Impronta alla schermata di accesso",
                       isOn: Binding(get: { s.accesso }, set: { cambia("accesso", $0 ? "si" : "no") }))
                    .toggleStyle(.switch).disabled(!s.password || lavoro)
            }
        }.padding(14).frame(maxWidth: .infinity, alignment: .leading).glassCard()
    }

    func cambia(_ cosa: String, _ valore: String) {
        guard !lavoro else { return }
        lavoro = true
        DispatchQueue.global().async {
            let e = cambiaOpzione(cosa, valore)
            let nuovo = Stato.leggi()
            DispatchQueue.main.async {
                lavoro = false
                s = nuovo
                errore = e != nil
                messaggio = e == "annullato" ? nil : e.map { "Non cambiato: \($0)" }
            }
        }
    }

    var foglioPassword: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Password di login").font(.headline)
            Text("Scrivi la password con cui entri nel Mac. Serve allo sblocco con l'impronta e resta nel portachiavi di Sistema (solo root).")
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            SecureField("Password", text: $pw).onSubmit(salva)
            HStack {
                if lavoro { ProgressView().controlSize(.small) }
                Spacer()
                Button("Annulla") { pw = ""; foglio = false }.keyboardShortcut(.cancelAction).glassButton()
                Button("Salva", action: salva).keyboardShortcut(.defaultAction).glassProminentButton().disabled(pw.isEmpty || lavoro)
            }
        }
        .padding(20).frame(width: 380)
    }

    func salva() {
        guard !pw.isEmpty, !lavoro else { return }
        lavoro = true
        let p = pw
        DispatchQueue.global().async {
            let esito: String? = passwordGiusta(p) ? salvaPassword(p) : "password sbagliata"
            DispatchQueue.main.async {
                lavoro = false; pw = ""
                errore = esito != nil
                messaggio = esito.map { "Non salvata: \($0)" } ?? "Password di sblocco aggiornata"
                foglio = false
                s = Stato.leggi()
            }
        }
    }
}

@main
struct ImprontaApp: App {
    var body: some Scene {
        WindowGroup("Impronta") { Vista() }
            .windowStyle(.hiddenTitleBar)
            .windowResizability(.contentSize)
    }
}
