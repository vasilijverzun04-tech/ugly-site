import Foundation

// То, что присылает стеллаж: GET http://svet.local/api/state
struct DeviceTime: Codable, Equatable {
    var epoch: Int64
    var y, mo, d, wd, h, m, s: Int
}

struct AlarmSettings: Codable, Equatable {
    var h: Int
    var m: Int
    var on: Int
    var days: Int          // бит 0 — воскресенье, 1 — понедельник … 6 — суббота
}

struct WeatherInfo: Codable, Equatable {
    var icon: String
    var t: Double
    var day: Int
}

struct RoomDevice: Codable, Equatable {
    var name: String
    var icon: String
    var all: Int
    var state: Int
    var busy: Int
}

struct DeviceState: Codable, Equatable {
    var time: DeviceTime?
    var wifi: Int
    var sound: Int
    var sconce: Int
    var sconceFrom: Int
    var lampMax: Int
    var snoozeMin: Int
    var mode: String       // idle, sunrise, ringing
    var sun: Int           // прогресс рассвета, %
    var snooze: Int        // секунд до повторного звонка
    var ringIn: Int        // секунд до будильника, -1 — выключен
    var activeAt: Int64
    var alarm: AlarmSettings
    var dur: Int
    var vol: Int
    var lamp: Int
    var volTest: Int
    var wx: WeatherInfo?
    var room: [RoomDevice]
}

@MainActor
final class Store: ObservableObject {
    @Published var state: DeviceState?
    @Published var receivedAt = Date()
    @Published var online = false
    @Published var lastError: String?
    @Published var host: String {
        didSet {
            UserDefaults.standard.set(host, forKey: "host")
            reset()
        }
    }
    @Published var demo: Bool {
        didSet {
            UserDefaults.standard.set(demo, forKey: "demo")
            reset()
        }
    }

    private let demoDevice: DemoDevice
    private var holds: [String: Date] = [:]
    private var fails = 0
    private var timeSent = false
    private var cmdGen = 0
    private var chain: Task<Void, Never>?
    private var pending: [String: (String, [String: Int])] = [:]
    private var timers: [String: Task<Void, Never>] = [:]

    private let session: URLSession = {
        let c = URLSessionConfiguration.ephemeral
        c.timeoutIntervalForRequest = 4
        c.timeoutIntervalForResource = 6
        c.waitsForConnectivity = false
        return URLSession(configuration: c)
    }()

    init() {
        let d = UserDefaults.standard
        host = d.string(forKey: "host") ?? "svet.local"
        demo = d.bool(forKey: "demo")
        demoDevice = DemoDevice(scene: d.string(forKey: "demoScene") ?? "idle")
    }

    private func reset() {
        state = nil
        online = false
        lastError = nil
        fails = 0
        timeSent = false
        Task { await poll() }
    }

    // ---------------------------------------------------------------- сеть
    private func url(_ path: String, _ query: [String: Int] = [:], c: String? = nil) -> URL? {
        var h = host.trimmingCharacters(in: .whitespacesAndNewlines)
        for p in ["http://", "https://"] where h.lowercased().hasPrefix(p) { h = String(h.dropFirst(p.count)) }
        while h.hasSuffix("/") { h.removeLast() }
        if h.isEmpty { return nil }
        var comps = URLComponents(string: "http://" + h)
        comps?.path = path
        var items: [URLQueryItem] = []
        if let c { items.append(URLQueryItem(name: "c", value: c)) }
        for (k, v) in query.sorted(by: { $0.key < $1.key }) { items.append(URLQueryItem(name: k, value: String(v))) }
        comps?.queryItems = items.isEmpty ? nil : items
        return comps?.url
    }

    private func fetch(_ u: URL, post: Bool) async throws -> DeviceState {
        var r = URLRequest(url: u)
        r.httpMethod = post ? "POST" : "GET"
        r.cachePolicy = .reloadIgnoringLocalCacheData
        let (data, resp) = try await session.data(for: r)
        guard let http = resp as? HTTPURLResponse, http.statusCode == 200 else {
            throw URLError(.badServerResponse)
        }
        return try JSONDecoder().decode(DeviceState.self, from: data)
    }

    func run() async {
        while !Task.isCancelled {
            await poll()
            try? await Task.sleep(nanoseconds: 1_000_000_000)
        }
    }

    func poll() async {
        if demo {
            apply(demoDevice.state(now: Date()))
            return
        }
        guard let u = url("/api/state") else { lastError = "Не указан адрес стеллажа"; online = false; return }
        let gen = cmdGen
        do {
            let s = try await fetch(u, post: false)
            if gen != cmdGen { return }                 // пока ждали, ушла команда — этот ответ уже устарел
            apply(s)
            if s.time == nil && !timeSent {             // стеллаж не знает время — подскажем с телефона
                timeSent = true
                send("time", ["t": Int(Date().timeIntervalSince1970)])
            }
        } catch {
            fails += 1
            if fails >= 2 { online = false }
            lastError = Self.describe(error)
        }
    }

    static func describe(_ e: Error) -> String {
        if let u = e as? URLError {
            switch u.code {
            case .timedOut: return "Стеллаж не отвечает"
            case .cannotFindHost, .dnsLookupFailed: return "Стеллаж не найден в сети"
            case .notConnectedToInternet: return "Нет Wi‑Fi"
            case .cannotConnectToHost: return "Стеллаж не принимает подключение"
            default: return u.localizedDescription
            }
        }
        if e is DecodingError { return "Стеллаж ответил непонятно — обнови прошивку" }
        return e.localizedDescription
    }

    private func held(_ k: String) -> Bool { (holds[k] ?? .distantPast) > Date() }
    private func hold(_ k: String) { holds[k] = Date().addingTimeInterval(2) }

    private func apply(_ new: DeviceState) {
        var n = new
        if let old = state {
            if held("lamp") { n.lamp = old.lamp }
            if held("vol") { n.vol = old.vol }
            if held("dur") { n.dur = old.dur }
            if held("alarm") { n.alarm = old.alarm; n.ringIn = old.ringIn }
        }
        state = n
        receivedAt = Date()
        online = true
        fails = 0
        lastError = nil
    }

    // ---------------------------------------------------------------- команды
    func send(_ c: String, _ p: [String: Int] = [:]) {
        cmdGen += 1
        let prev = chain
        chain = Task { [weak self] in
            await prev?.value
            await self?.sendNow(c, p)
        }
    }

    private func sendNow(_ c: String, _ p: [String: Int]) async {
        cmdGen += 1
        if demo {
            demoDevice.command(c, p, now: Date())
            apply(demoDevice.state(now: Date()))
            return
        }
        guard let u = url("/api/cmd", p, c: c) else { return }
        do {
            apply(try await fetch(u, post: true))
        } catch {
            lastError = Self.describe(error)
        }
    }

    // Для ползунков: не чаще 5 раз в секунду, последнее значение обязательно дойдёт
    private func sendThrottled(_ key: String, _ c: String, _ p: [String: Int]) {
        pending[key] = (c, p)
        if timers[key] != nil { return }
        timers[key] = Task { [weak self] in
            try? await Task.sleep(nanoseconds: 200_000_000)
            guard let self else { return }
            self.timers[key] = nil
            if let v = self.pending.removeValue(forKey: key) { self.send(v.0, v.1) }
        }
    }

    func setAlarm(h: Int? = nil, m: Int? = nil, on: Bool? = nil, days: Int? = nil) {
        guard var a = state?.alarm else { return }
        if let h { a.h = h }
        if let m { a.m = m }
        if let on { a.on = on ? 1 : 0 }
        if let days, days & 0x7F != 0 { a.days = days & 0x7F }
        state?.alarm = a
        if a.on == 0 { state?.ringIn = -1 }
        hold("alarm")
        send("alarm", ["h": a.h, "m": a.m, "on": a.on, "days": a.days])
    }

    func setDuration(_ v: Int) {
        state?.dur = v
        hold("dur")
        sendThrottled("dur", "dur", ["v": v])
    }

    func setVolume(_ v: Int) {
        state?.vol = v
        hold("vol")
        sendThrottled("vol", "vol", ["v": v])
    }

    func setLamp(_ v: Int) {
        state?.lamp = v
        hold("lamp")
        sendThrottled("lamp", "lamp", ["v": v])
    }

    func toggleTest() { send("test", ["v": (state?.volTest ?? 0) == 1 ? 0 : 1]) }
    func snooze() { send("snooze") }
    func awake() { send("awake") }
    func cancelSunrise() { send("cancel") }
    func room(_ i: Int, on: Bool) {
        if state?.room.indices.contains(i) == true { state?.room[i].state = on ? 1 : 0 }
        send("room", ["i": i, "on": on ? 1 : 0])
    }
}
