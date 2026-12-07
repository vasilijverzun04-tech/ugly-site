import SwiftUI
#if os(iOS)
import UIKit
#endif

@main
struct RassvetApp: App {
    @StateObject private var store = Store()

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(store)
                .preferredColorScheme(.dark)
                .tint(Theme.accent)
        }
        #if os(macOS)
        .defaultSize(width: 760, height: 860)
        #endif
    }
}

enum Theme {
    static let accent = Color(red: 1.0, green: 0.62, blue: 0.26)
    static let accent2 = Color(red: 1.0, green: 0.42, blue: 0.24)
    static let bg = Color(red: 0.04, green: 0.04, blue: 0.06)
    static let card = Color(white: 0.11)
    static let card2 = Color(white: 0.17)
    static let dim = Color(white: 0.56)
    static let sunrise = LinearGradient(colors: [Color(red: 0.55, green: 0.08, blue: 0.05), accent2, accent,
                                                 Color(red: 1.0, green: 0.86, blue: 0.6)],
                                        startPoint: .leading, endPoint: .trailing)
}

struct Card<Content: View>: View {
    var title: String?
    var trailing: AnyView?
    let content: Content

    init(_ title: String? = nil, trailing: AnyView? = nil, @ViewBuilder content: () -> Content) {
        self.title = title
        self.trailing = trailing
        self.content = content()
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            if title != nil || trailing != nil {
                HStack {
                    if let title { Text(title).font(.headline) }
                    Spacer()
                    trailing
                }
            }
            content
        }
        .padding(18)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(RoundedRectangle(cornerRadius: 22, style: .continuous).fill(Theme.card))
    }
}

func haptic() {
    #if os(iOS)
    UIImpactFeedbackGenerator(style: .light).impactOccurred()
    #endif
}
