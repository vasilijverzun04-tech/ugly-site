import Foundation

// Демо-режим: стеллаж «понарошку», чтобы посмотреть приложение без железа
@MainActor
final class DemoDevice {
    private var alarm = AlarmSettings(h: 7, m: 0, on: 1, days: 0b0111110)
    private var dur = 30
    private var vol = 20
    private var lamp = 0
    private var volTest = 0
    private var mode = "idle"
    private var sunStart = Date()
    private var snoozeUntil = Date.distantPast
    private var rooms: [RoomDevice] = []

    init(scene: String) {
        switch scene {
        case "sunrise":
            mode = "sunrise"
            sunStart = Date().addingTimeInterval(-Double(dur) * 60 * 0.45)
        case "ringing":
            mode = "ringing"
        default:
            break
        }
    }

    private var calendar: Calendar {
        var c = Calendar(identifier: .gregorian)
        c.timeZone = .current
        return c
    }

    private func nextAlarm(after now: Date) -> Date? {
        guard alarm.on == 1, alarm.days & 0x7F != 0 else { return nil }
        let cal = calendar
        let start = cal.startOfDay(for: now)
        for d in 0...7 {
            guard let day = cal.date(byAdding: .day, value: d, to: start),
                  let a = cal.date(bySettingHour: alarm.h, minute: alarm.m, second: 0, of: day) else { continue }
            let wd = cal.component(.weekday, from: a) - 1
            if alarm.days & (1 << wd) != 0 && a > now { return a }
        }
        return nil
    }

    func state(now: Date) -> DeviceState {
        if mode == "sunrise" && now.timeIntervalSince(sunStart) >= Double(dur) * 60 { mode = "ringing" }
        let cal = calendar
        let c = cal.dateComponents([.year, .month, .day, .weekday, .hour, .minute, .second], from: now)
        let t = DeviceTime(epoch: Int64(now.timeIntervalSince1970), y: c.year ?? 2026, mo: c.month ?? 1, d: c.day ?? 1,
                           wd: (c.weekday ?? 1) - 1, h: c.hour ?? 0, m: c.minute ?? 0, s: c.second ?? 0)
        var ringIn = -1
        if mode == "idle", let a = nextAlarm(after: now) { ringIn = Int(a.timeIntervalSince(now)) }
        var sun = 0
        if mode == "sunrise" { sun = min(99, Int(now.timeIntervalSince(sunStart) / (Double(dur) * 60) * 100)) }
        if mode == "ringing" { sun = 100 }
        let snooze = mode == "ringing" ? max(0, Int(snoozeUntil.timeIntervalSince(now))) : 0
        return DeviceState(time: t, wifi: 1, sound: 1, sconce: 0, sconceFrom: 12, lampMax: 20, snoozeMin: 5,
                           mode: mode, sun: sun, snooze: snooze, ringIn: ringIn, activeAt: 0,
                           alarm: alarm, dur: dur, vol: vol, lamp: lamp, volTest: volTest,
                           wx: WeatherInfo(icon: "partly", t: -4.2, day: 1), room: rooms)
    }

    func command(_ c: String, _ p: [String: Int], now: Date) {
        switch c {
        case "alarm":
            alarm.h = max(0, min(23, p["h"] ?? alarm.h))
            alarm.m = max(0, min(59, p["m"] ?? alarm.m))
            alarm.on = p["on"] ?? alarm.on
            if let d = p["days"], d & 0x7F != 0 { alarm.days = d & 0x7F }
        case "dur": dur = max(5, min(60, p["v"] ?? dur))
        case "vol": vol = max(0, min(30, p["v"] ?? vol))
        case "test": volTest = p["v"] ?? 0
        case "lamp": if mode == "idle" { lamp = max(0, min(20, p["v"] ?? lamp)) }
        case "snooze": if mode == "ringing" { snoozeUntil = now.addingTimeInterval(5 * 60) }
        case "awake", "stop": if mode != "idle" { mode = "idle"; lamp = 20 }
        case "cancel": if mode == "sunrise" { mode = "idle"; lamp = 0 }
        default: break
        }
    }
}
