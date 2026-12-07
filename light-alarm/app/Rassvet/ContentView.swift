import SwiftUI

// ---------------------------------------------------------------- время стеллажа
// Стеллаж присылает своё местное время. Храним его как Date в «UTC-виде»
// и форматируем тоже в UTC — так часовой пояс телефона не путает.
enum DeviceClock {
    static let ru = Locale(identifier: "ru_RU")
    static let utcZone = TimeZone(identifier: "UTC")!
    static let cal: Calendar = {
        var c = Calendar(identifier: .gregorian)
        c.timeZone = utcZone
        c.locale = ru
        return c
    }()
    static func base(_ t: DeviceTime) -> Date {
        cal.date(from: DateComponents(year: t.y, month: t.mo, day: t.d, hour: t.h, minute: t.m, second: t.s)) ?? Date()
    }
    static func formatter(_ f: String) -> DateFormatter {
        let d = DateFormatter()
        d.locale = ru
        d.timeZone = utcZone
        d.dateFormat = f
        return d
    }
    static let hmFmt = formatter("H:mm")
    static let dayMonth = formatter("EEEE, d MMMM")
    static let onDays = ["в воскресенье", "в понедельник", "во вторник", "в среду", "в четверг", "в пятницу", "в субботу"]

    static func hm(_ h: Int, _ m: Int) -> String { String(format: "%d:%02d", h, m) }

    static func left(_ sec: Int) -> String {
        if sec < 60 { return "меньше чем через минуту" }
        let mins = (sec + 59) / 60
        if mins < 60 { return "через \(mins) мин" }
        let h = mins / 60, m = mins % 60
        return m == 0 ? "через \(h) ч" : "через \(h) ч \(m) мин"
    }
}

extension String {
    var capitalizedFirst: String { prefix(1).uppercased() + dropFirst() }
}

// ---------------------------------------------------------------- главный экран
struct ContentView: View {
    @EnvironmentObject var store: Store
    @State private var showSettings = false

    var body: some View {
        ScrollView {
            VStack(spacing: 16) {
                topBar
                if let s = store.state {
                    if !store.online { offlineBanner }
                    HeaderView(state: s, receivedAt: store.receivedAt)
                    if s.mode != "idle" { WakeCard(state: s, receivedAt: store.receivedAt) }
                    LazyVGrid(columns: [GridItem(.adaptive(minimum: 300), spacing: 16, alignment: .top)], spacing: 16) {
                        AlarmCard(state: s)
                        LightCard(state: s)
                        SoundCard(state: s)
                        if !s.room.isEmpty { RoomCard(state: s) }
                    }
                } else {
                    ConnectingView(showSettings: $showSettings)
                }
            }
            .padding(16)
            .frame(maxWidth: 820)
            .frame(maxWidth: .infinity)
        }
        .background(Theme.bg.ignoresSafeArea())
        .sheet(isPresented: $showSettings) { SettingsView().environmentObject(store) }
        .task { await store.run() }
    }

    private var topBar: some View {
        HStack {
            Image(systemName: "sunrise.fill").foregroundStyle(Theme.accent)
            Text("Рассвет").font(.headline)
            if store.demo {
                Text("ДЕМО").font(.caption2.bold()).padding(.horizontal, 6).padding(.vertical, 2)
                    .background(Capsule().fill(Theme.card2))
            }
            Spacer()
            Circle().fill(store.online ? Color.green : Color.red).frame(width: 8, height: 8)
            Button { showSettings = true } label: {
                Image(systemName: "gearshape.fill").font(.title3).foregroundStyle(Theme.dim)
            }
            .buttonStyle(.plain)
            .accessibilityLabel("Настройки")
        }
    }

    private var offlineBanner: some View {
        HStack(spacing: 10) {
            Image(systemName: "wifi.exclamationmark")
            VStack(alignment: .leading, spacing: 2) {
                Text("Нет связи со стеллажом").font(.subheadline.bold())
                Text(store.lastError ?? "Пробую снова…").font(.caption).foregroundStyle(Theme.dim)
            }
            Spacer()
        }
        .padding(14)
        .background(RoundedRectangle(cornerRadius: 16, style: .continuous).fill(Color.red.opacity(0.18)))
    }
}

// ---------------------------------------------------------------- шапка: время, дата, погода
struct HeaderView: View {
    let state: DeviceState
    let receivedAt: Date

    var body: some View {
        TimelineView(.periodic(from: .now, by: 1)) { ctx in
            let elapsed = max(0, ctx.date.timeIntervalSince(receivedAt))
            VStack(alignment: .leading, spacing: 4) {
                HStack(alignment: .top) {
                    if let t = state.time {
                        let now = DeviceClock.base(t).addingTimeInterval(elapsed)
                        VStack(alignment: .leading, spacing: 0) {
                            Text(DeviceClock.hmFmt.string(from: now))
                                .font(.system(size: 76, weight: .thin, design: .rounded))
                                .monospacedDigit()
                            Text(DeviceClock.dayMonth.string(from: now).capitalizedFirst)
                                .font(.title3).foregroundStyle(Theme.dim)
                        }
                    } else {
                        VStack(alignment: .leading) {
                            Text("--:--").font(.system(size: 76, weight: .thin, design: .rounded))
                            Text("Стеллаж ещё не знает время").font(.title3).foregroundStyle(Theme.dim)
                        }
                    }
                    Spacer()
                    if let wx = state.wx { WeatherBadge(wx: wx) }
                }
                Text(alarmLine(elapsed: elapsed))
                    .font(.callout)
                    .foregroundStyle(state.alarm.on == 1 ? Theme.accent : Theme.dim)
                    .padding(.top, 6)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.horizontal, 4)
        }
    }

    private func alarmLine(elapsed: Double) -> String {
        let a = state.alarm
        if a.on == 0 { return "Будильник выключен" }
        if state.mode != "idle" { return "Будильник на \(DeviceClock.hm(a.h, a.m))" }
        guard state.ringIn >= 0, let t = state.time else { return "Будильник на \(DeviceClock.hm(a.h, a.m))" }
        let base = DeviceClock.base(t)
        let now = base.addingTimeInterval(elapsed)
        let at = base.addingTimeInterval(Double(state.ringIn))
        let cal = DeviceClock.cal
        let days = cal.dateComponents([.day], from: cal.startOfDay(for: now), to: cal.startOfDay(for: at)).day ?? 0
        let wd = cal.component(.weekday, from: at) - 1
        let day = days <= 0 ? "сегодня" : days == 1 ? "завтра" : DeviceClock.onDays[wd]
        let left = max(0, Int(at.timeIntervalSince(now)))
        return "Будильник \(day) в \(DeviceClock.hm(a.h, a.m)) · \(DeviceClock.left(left))"
    }
}

struct WeatherBadge: View {
    let wx: WeatherInfo

    var symbol: String {
        let day = wx.day == 1
        switch wx.icon {
        case "clear": return day ? "sun.max.fill" : "moon.stars.fill"
        case "partly": return day ? "cloud.sun.fill" : "cloud.moon.fill"
        case "cloudy": return "cloud.fill"
        case "fog": return "cloud.fog.fill"
        case "snow": return "cloud.snow.fill"
        case "storm": return "cloud.bolt.rain.fill"
        default: return "cloud.rain.fill"
        }
    }

    var temp: String {
        let v = Int(wx.t.rounded())
        return (v < 0 ? "−\(-v)" : "\(v)") + "°"
    }

    var body: some View {
        VStack(spacing: 2) {
            Image(systemName: symbol).symbolRenderingMode(.multicolor).font(.system(size: 30))
            Text(temp).font(.system(size: 26, weight: .light, design: .rounded))
        }
        .padding(.top, 14)
    }
}

// ---------------------------------------------------------------- рассвет идёт / звонит
struct WakeCard: View {
    @EnvironmentObject var store: Store
    let state: DeviceState
    let receivedAt: Date

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            if state.mode == "sunrise" { sunrise } else { ringing }
        }
        .padding(18)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(
            RoundedRectangle(cornerRadius: 22, style: .continuous)
                .fill(LinearGradient(colors: [Theme.accent2.opacity(0.35), Theme.card],
                                     startPoint: .topLeading, endPoint: .bottomTrailing))
        )
    }

    private var sunrise: some View {
        Group {
            HStack {
                Image(systemName: "sunrise.fill").foregroundStyle(Theme.accent)
                Text("Идёт рассвет").font(.title3.bold())
                Spacer()
                Text("\(state.sun)%").font(.title3).monospacedDigit().foregroundStyle(Theme.dim)
            }
            GeometryReader { g in
                ZStack(alignment: .leading) {
                    Capsule().fill(Theme.card2)
                    Capsule().fill(Theme.sunrise).frame(width: max(10, g.size.width * CGFloat(state.sun) / 100))
                }
            }
            .frame(height: 10)
            Text("Будильник в \(DeviceClock.hm(state.alarm.h, state.alarm.m))").foregroundStyle(Theme.dim)
            HStack(spacing: 10) {
                Button { haptic(); store.awake() } label: { Text("Я уже встал").frame(maxWidth: .infinity) }
                    .buttonStyle(.borderedProminent).controlSize(.large)
                Button { haptic(); store.cancelSunrise() } label: { Text("Отменить").frame(maxWidth: .infinity) }
                    .buttonStyle(.bordered).controlSize(.large)
            }
        }
    }

    private var ringing: some View {
        TimelineView(.periodic(from: .now, by: 1)) { ctx in
            let left = max(0, state.snooze - Int(ctx.date.timeIntervalSince(receivedAt)))
            VStack(alignment: .leading, spacing: 14) {
                HStack {
                    Image(systemName: "sun.max.fill").symbolRenderingMode(.multicolor).font(.title)
                    Text("Доброе утро!").font(.title.bold())
                }
                Text(left > 0 ? "Снова зазвонит через \(left / 60):\(String(format: "%02d", left % 60))" : "Звонит будильник")
                    .foregroundStyle(Theme.dim).monospacedDigit()
                Button { haptic(); store.awake() } label: {
                    Text("Выключить будильник").font(.headline).frame(maxWidth: .infinity)
                }
                .buttonStyle(.borderedProminent).controlSize(.large)
                Button { haptic(); store.snooze() } label: {
                    Text("Ещё \(state.snoozeMin) минут").frame(maxWidth: .infinity)
                }
                .buttonStyle(.bordered).controlSize(.large)
                .disabled(left > 0)
                Text("Или нажми кнопку на стеллаже").font(.caption).foregroundStyle(Theme.dim)
            }
        }
    }
}

// ---------------------------------------------------------------- будильник
struct AlarmCard: View {
    @EnvironmentObject var store: Store
    let state: DeviceState
    @State private var editing = false
    @State private var picked = Date()

    // Пн … Вс -> бит дня (0 — воскресенье)
    private let dayBits = [1, 2, 3, 4, 5, 6, 0]
    private let dayNames = ["Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"]
    private let presets: [(String, Int)] = [("Будни", 0b0111110), ("Выходные", 0b1000001), ("Каждый день", 0b1111111)]

    var body: some View {
        let a = state.alarm
        let on = a.on == 1
        Card("Будильник", trailing: AnyView(
            Toggle("", isOn: Binding(get: { on }, set: { haptic(); store.setAlarm(on: $0) }))
                .labelsHidden().toggleStyle(.switch)
        )) {
            Button {
                picked = Calendar.current.date(bySettingHour: a.h, minute: a.m, second: 0, of: Date()) ?? Date()
                editing = true
            } label: {
                Text(DeviceClock.hm(a.h, a.m))
                    .font(.system(size: 64, weight: .light, design: .rounded))
                    .monospacedDigit()
                    .foregroundStyle(on ? Color.primary : Theme.dim)
                    .frame(maxWidth: .infinity)
            }
            .buttonStyle(.plain)
            .accessibilityHint("Изменить время будильника")

            HStack(spacing: 6) {
                ForEach(0..<7, id: \.self) { i in
                    let bit = 1 << dayBits[i]
                    let sel = a.days & bit != 0
                    Button {
                        haptic()
                        store.setAlarm(days: a.days ^ bit)
                    } label: {
                        Text(dayNames[i])
                            .font(.subheadline.weight(sel ? .bold : .regular))
                            .frame(maxWidth: .infinity, minHeight: 38)
                            .background(Circle().fill(sel ? Theme.accent.opacity(on ? 1 : 0.4) : Theme.card2))
                            .foregroundStyle(sel ? Color.black : Theme.dim)
                    }
                    .buttonStyle(.plain)
                }
            }
            HStack(spacing: 8) {
                ForEach(presets.indices, id: \.self) { i in
                    let p = presets[i]
                    Button { haptic(); store.setAlarm(days: p.1) } label: {
                        Text(p.0).font(.caption)
                            .padding(.horizontal, 10).padding(.vertical, 6)
                            .background(Capsule().fill(a.days == p.1 ? Theme.card2 : Color.clear))
                            .overlay(Capsule().stroke(Theme.card2))
                            .foregroundStyle(a.days == p.1 ? Color.primary : Theme.dim)
                    }
                    .buttonStyle(.plain)
                }
            }

            Divider().overlay(Theme.card2)

            HStack {
                Text("Рассвет")
                Spacer()
                Text("\(state.dur) мин").monospacedDigit().foregroundStyle(Theme.accent)
            }
            Slider(value: Binding(get: { Double(state.dur) }, set: { store.setDuration(Int($0.rounded())) }),
                   in: 5...60, step: 5)
            Text(startHint).font(.caption).foregroundStyle(Theme.dim)
        }
        .sheet(isPresented: $editing) { timeSheet }
    }

    private var startHint: String {
        let total = (state.alarm.h * 60 + state.alarm.m - state.dur + 1440) % 1440
        return "Свет начнёт разгораться в \(DeviceClock.hm(total / 60, total % 60)) и к будильнику станет полным."
    }

    private var timeSheet: some View {
        VStack(spacing: 16) {
            Text("Время будильника").font(.headline)
            DatePicker("", selection: $picked, displayedComponents: .hourAndMinute)
                .labelsHidden()
                .environment(\.locale, Locale(identifier: "ru_RU"))
                #if os(iOS)
                .datePickerStyle(.wheel)
                #else
                .datePickerStyle(.stepperField)
                .font(.system(size: 28))
                #endif
            Button {
                let c = Calendar.current.dateComponents([.hour, .minute], from: picked)
                haptic()
                store.setAlarm(h: c.hour ?? 7, m: c.minute ?? 0, on: true)
                editing = false
            } label: {
                Text("Готово").font(.headline).frame(maxWidth: .infinity)
            }
            .buttonStyle(.borderedProminent).controlSize(.large)
        }
        .padding(24)
        #if os(iOS)
        .presentationDetents([.height(360)])
        #else
        .frame(width: 320)
        #endif
    }
}

// ---------------------------------------------------------------- свет стеллажа
struct LightCard: View {
    @EnvironmentObject var store: Store
    let state: DeviceState
    private let presets: [(String, Int)] = [("Выкл", 0), ("Ночник", 2), ("Мягкий", 8), ("Ярко", 20)]

    var body: some View {
        let busy = state.mode != "idle"
        let maxV = max(1, state.lampMax)
        Card("Свет стеллажа", trailing: AnyView(
            Text(state.lamp == 0 ? "Выкл" : "\(state.lamp * 100 / maxV)%")
                .monospacedDigit().foregroundStyle(state.lamp == 0 ? Theme.dim : Theme.accent)
        )) {
            HStack(spacing: 10) {
                Image(systemName: "sun.min").foregroundStyle(Theme.dim)
                Slider(value: Binding(get: { Double(state.lamp) }, set: { store.setLamp(Int($0.rounded())) }),
                       in: 0...Double(maxV), step: 1)
                Image(systemName: "sun.max.fill").foregroundStyle(Theme.accent)
            }
            .disabled(busy)
            HStack(spacing: 8) {
                ForEach(presets.indices, id: \.self) { i in
                    let p = presets[i]
                    Button { haptic(); store.setLamp(p.1) } label: {
                        Text(p.0).font(.subheadline)
                            .frame(maxWidth: .infinity, minHeight: 34)
                            .background(RoundedRectangle(cornerRadius: 10, style: .continuous)
                                .fill(state.lamp == p.1 ? Theme.accent.opacity(0.25) : Theme.card2))
                    }
                    .buttonStyle(.plain)
                }
            }
            .disabled(busy)
            Text(busy ? "Пока идёт будильник, светом управляет он." :
                    state.sconce == 1 ? "С \(state.sconceFrom * 100 / maxV)% включается и бра." :
                    "Кнопка на стеллаже тоже гасит свет.")
                .font(.caption).foregroundStyle(Theme.dim)
        }
    }
}

// ---------------------------------------------------------------- звук
struct SoundCard: View {
    @EnvironmentObject var store: Store
    let state: DeviceState

    var body: some View {
        Card("Громкость", trailing: AnyView(
            Text(state.vol == 0 ? "Без звука" : "\(state.vol)").monospacedDigit().foregroundStyle(Theme.accent)
        )) {
            HStack(spacing: 10) {
                Image(systemName: "speaker.fill").foregroundStyle(Theme.dim)
                Slider(value: Binding(get: { Double(state.vol) }, set: { store.setVolume(Int($0.rounded())) }),
                       in: 0...30, step: 1)
                Image(systemName: "speaker.wave.3.fill").foregroundStyle(Theme.accent)
            }
            Button { haptic(); store.toggleTest() } label: {
                Label(state.volTest == 1 ? "Стоп" : "Проба звука",
                      systemImage: state.volTest == 1 ? "stop.fill" : "play.fill")
                    .frame(maxWidth: .infinity)
            }
            .buttonStyle(.bordered)
            .disabled(state.sound == 0 || state.mode != "idle" || (state.vol == 0 && state.volTest == 0))
            Text(state.sound == 0 ? "Плеер не найден: проверь провода к DFPlayer и карту памяти." :
                    "Мелодия будильника начинается тихо и за минуту доходит до этой громкости.")
                .font(.caption).foregroundStyle(Theme.dim)
        }
    }
}

// ---------------------------------------------------------------- устройства комнаты (если настроены в прошивке)
struct RoomCard: View {
    @EnvironmentObject var store: Store
    let state: DeviceState

    static func symbol(_ icon: String) -> String {
        switch icon {
        case "lamp": return "lamp.table.fill"
        case "chandelier": return "lamp.ceiling.fill"
        case "socket": return "powerplug.fill"
        case "fan": return "fan.fill"
        case "tv": return "tv.fill"
        case "speaker": return "hifispeaker.fill"
        case "power": return "power"
        case "star": return "star.fill"
        default: return "lightbulb.fill"
        }
    }

    var body: some View {
        Card("Комната") {
            LazyVGrid(columns: [GridItem(.adaptive(minimum: 96), spacing: 10)], spacing: 10) {
                ForEach(Array(state.room.enumerated()), id: \.offset) { i, d in
                    let on = d.state == 1
                    Button {
                        haptic()
                        store.room(i, on: d.all == 1 ? false : !on)
                    } label: {
                        VStack(spacing: 6) {
                            Image(systemName: Self.symbol(d.icon)).font(.title2)
                            Text(d.name).font(.caption).lineLimit(1)
                            Text(d.all == 1 ? " " : d.state < 0 ? "нет связи" : on ? "вкл" : "выкл")
                                .font(.caption2).foregroundStyle(Theme.dim)
                        }
                        .frame(maxWidth: .infinity, minHeight: 84)
                        .foregroundStyle(on ? Color.black : Color.primary)
                        .background(RoundedRectangle(cornerRadius: 14, style: .continuous)
                            .fill(on ? Theme.accent : Theme.card2))
                        .opacity(d.busy == 1 ? 0.6 : 1)
                    }
                    .buttonStyle(.plain)
                }
            }
        }
    }
}

// ---------------------------------------------------------------- стеллаж ещё не найден
struct ConnectingView: View {
    @EnvironmentObject var store: Store
    @Binding var showSettings: Bool

    var body: some View {
        VStack(spacing: 16) {
            Image(systemName: "sunrise").font(.system(size: 54)).foregroundStyle(Theme.accent)
            Text("Ищу стеллаж…").font(.title2.bold())
            Text("Адрес: \(store.host)").foregroundStyle(Theme.dim)
            if let e = store.lastError {
                Text(e).font(.callout).foregroundStyle(.red).multilineTextAlignment(.center)
            }
            ProgressView()
            Text("Телефон и стеллаж должны быть в одной сети Wi‑Fi. При первом запуске разреши приложению доступ к локальной сети.")
                .font(.footnote).foregroundStyle(Theme.dim).multilineTextAlignment(.center)
            HStack(spacing: 10) {
                Button("Настройки") { showSettings = true }.buttonStyle(.bordered)
                Button("Демо-режим") { store.demo = true }.buttonStyle(.bordered)
            }
        }
        .padding(28)
        .frame(maxWidth: .infinity)
        .background(RoundedRectangle(cornerRadius: 22, style: .continuous).fill(Theme.card))
        .padding(.top, 40)
    }
}

// ---------------------------------------------------------------- настройки
struct SettingsView: View {
    @EnvironmentObject var store: Store
    @Environment(\.dismiss) private var dismiss
    @State private var host = ""

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField("svet.local", text: $host)
                        .autocorrectionDisabled()
                        #if os(iOS)
                        .textInputAutocapitalization(.never)
                        .keyboardType(.URL)
                        #endif
                        .onSubmit(save)
                    HStack {
                        Circle().fill(store.online ? Color.green : Color.red).frame(width: 8, height: 8)
                        Text(store.online ? "На связи" : (store.lastError ?? "Нет связи"))
                            .foregroundStyle(Theme.dim)
                    }
                } header: {
                    Text("Адрес стеллажа")
                } footer: {
                    Text("Обычно svet.local. Если не находится — впиши IP-адрес: его пишет монитор порта Arduino при включении, или посмотри в роутере.")
                }
                Section {
                    Toggle("Демо-режим", isOn: $store.demo)
                } footer: {
                    Text("Показывает приложение без стеллажа: всё понарошку, на стеллаж ничего не уходит.")
                }
                Section("Как это работает") {
                    Label("Будильник, рассвет и звук живут в стеллаже — телефон можно выключить.", systemImage: "sunrise")
                    Label("Кнопка на стеллаже выключает будильник, а если он молчит — гасит свет.", systemImage: "button.programmable")
                }
            }
            .formStyle(.grouped)
            .navigationTitle("Настройки")
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Готово") { save(); dismiss() }
                }
            }
        }
        .onAppear { host = store.host }
        #if os(macOS)
        .frame(minWidth: 460, minHeight: 460)
        #endif
    }

    private func save() {
        let h = host.trimmingCharacters(in: .whitespacesAndNewlines)
        if !h.isEmpty && h != store.host { store.host = h }
    }
}
