import SwiftUI
import UniformTypeIdentifiers
import VoramniaMobileCore

@main
struct VoramniaMobileApp: App {
    var body: some Scene {
        WindowGroup { WorkspaceView().preferredColorScheme(.dark) }
    }
}

private enum Surface: String, Identifiable, CaseIterable {
    case notes = "Notes", files = "Files", settings = "Settings"
    var id: Self { self }
    var symbol: String {
        switch self {
        case .notes: "note.text"
        case .files: "folder"
        case .settings: "gearshape"
        }
    }
}

private struct WorkspaceView: View {
    @AppStorage("stardust") private var stardust = true
    @State private var surface: Surface?
    var body: some View {
        ZStack {
            DeepField(stardust: stardust).ignoresSafeArea()
            ScrollView {
                VStack(alignment: .leading, spacing: 26) {
                    VStack(alignment: .leading, spacing: 8) {
                        Label("OMNIVARETH", systemImage: "sparkle")
                            .font(.caption.monospaced().weight(.semibold))
                            .tracking(4).foregroundStyle(Color.indigo.gradient)
                        Text("Voramnia").font(.largeTitle.weight(.semibold))
                        Text("Mobile workspace • \(buildVersion)")
                            .font(.subheadline).foregroundStyle(.secondary)
                    }
                    VStack(spacing: 10) {
                        ForEach(Surface.allCases) { item in
                            Button { surface = item } label: {
                                HStack(spacing: 16) {
                                    Image(systemName: item.symbol).font(.title3)
                                        .foregroundStyle(.indigo)
                                        .frame(width: 32)
                                    Text(item.rawValue).font(.headline)
                                    Spacer()
                                    Image(systemName: "chevron.right").font(.footnote)
                                        .foregroundStyle(.secondary)
                                }.padding(17).frame(maxWidth: .infinity)
                                .background(.thinMaterial, in: RoundedRectangle(cornerRadius: 17))
                            }.buttonStyle(.plain)
                            .accessibilityIdentifier("open-" + item.rawValue.lowercased())
                        }
                    }
                    Text("Personal preview. Runs on iOS, not in place of it.")
                        .font(.footnote).foregroundStyle(.secondary)
                }.padding(24).padding(.top, 35).frame(maxWidth: 500)
                .frame(maxWidth: .infinity)
            }
        }
        .sheet(item: $surface) { panel in
            NavigationStack {
                Group {
                    switch panel {
                    case .notes: NotesView()
                    case .files: FilesView()
                    case .settings: SettingsView(stardust: $stardust)
                    }
                }
                .navigationTitle(panel.rawValue)
                .toolbar {
                    ToolbarItem(placement: .cancellationAction) {
                        Button("Done") { surface = nil }.accessibilityIdentifier("close-panel")
                    }
                }
            }
        }
    }
}

private var buildVersion: String {
    Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0.1.0"
}

private struct DeepField: View {
    let stardust: Bool

    var body: some View {
        Canvas { context, size in
            context.fill(Path(CGRect(origin: .zero, size: size)),
                         with: .color(Color(red: 0.017, green: 0.020, blue: 0.060)))
            var seed: UInt32 = 0x62a4d133
            func fraction() -> Double {
                seed = (seed &* 1_664_525) &+ 1_013_904_223
                return Double(seed >> 8) / 16_777_216
            }
            if stardust {
                for _ in 0..<240 {
                    let x = fraction()
                    let y = 0.77 - 0.49 * x + (fraction() + fraction() - 1) * 0.16
                    let diameter = 2 + 6 * fraction()
                    let rect = CGRect(x: x * size.width, y: y * size.height,
                                      width: diameter, height: diameter)
                    context.fill(Path(ellipseIn: rect), with: .color(.indigo.opacity(0.065)))
                }
            }
            for _ in 0..<138 {
                let x = fraction(), y = fraction(), strength = fraction()
                let diameter = strength > 0.94 ? 1.8 : 0.85
                let rect = CGRect(x: x * size.width, y: y * size.height,
                                  width: diameter, height: diameter)
                context.fill(Path(ellipseIn: rect), with: .color(.white.opacity(0.14 + 0.56 * strength)))
            }
        }.accessibilityHidden(true).allowsHitTesting(false)
    }
}

private struct NotesView: View {
    @FocusState private var editorFocused: Bool
    @State private var contents = ""
    @State private var lastSaved = ""
    @State private var ready = false
    @State private var status = ""
    private var scratchpad: Scratchpad {
        Scratchpad(url: URL.applicationSupportDirectory
            .appendingPathComponent("VoramniaMobile", isDirectory: true)
            .appendingPathComponent("scratchpad.txt"))
    }

    var body: some View {
        Form {
            Section {
                TextEditor(text: $contents)
                    .frame(minHeight: 230).disabled(!ready).focused($editorFocused)
                    .accessibilityLabel("Scratchpad")
                    .accessibilityIdentifier("note-editor")
                Button("Save note") {
                    do {
                        try scratchpad.save(contents)
                        lastSaved = contents
                        status = "Saved on this device."
                    } catch { status = error.localizedDescription }
                }.disabled(!ready || contents == lastSaved)
                    .accessibilityIdentifier("save-note")
                if !status.isEmpty { Text(status).font(.footnote) }
            } header: {
                Text("Private scratchpad")
            } footer: {
                Text("The note is stored in the app. Tap Save note to keep your changes.")
            }
        }.toolbar {
            ToolbarItemGroup(placement: .keyboard) {
                Spacer()
                Button("Hide keyboard") { editorFocused = false }
                    .accessibilityIdentifier("hide-note-keyboard")
            }
        }.task {
            guard !ready else { return }
            do {
                let restored = try scratchpad.load()
                contents = restored
                lastSaved = restored
                ready = true
            } catch { status = "Couldn’t open the saved note. " + error.localizedDescription }
        }
    }
}

private struct FilesView: View {
    @State private var selecting = false
    @State private var busy = false
    @State private var selection: (name: String, text: String)?
    @State private var status = ""

    var body: some View {
        Form {
            Section {
                Button("Open text file") { selecting = true }
                    .disabled(busy).accessibilityIdentifier("open-document")
                if busy { ProgressView("Opening…") }
                if !status.isEmpty { Text(status).font(.footnote) }
            } header: {
                Text("Read-only viewer")
            } footer: {
                Text("Open UTF-8 text or JSON up to 256 KB. Voramnia doesn’t modify the original file.")
            }
            if let selection {
                Section(selection.name) {
                    Text(selection.text.isEmpty ? "(Empty file)" : selection.text)
                        .font(.system(.footnote, design: .monospaced)).textSelection(.enabled)
                }
            }
        }
        .fileImporter(isPresented: $selecting, allowedContentTypes: [.plainText, .json]) { result in
            switch result {
            case .failure(let error):
                status = error.localizedDescription
            case .success(let url):
                busy = true
                status = ""
                Task {
                    defer { busy = false }
                    do {
                        let text = try await Task.detached(priority: .userInitiated) {
                            try readDocument(url)
                        }.value
                        selection = (url.lastPathComponent, text)
                    } catch { status = error.localizedDescription }
                }
            }
        }
    }
}

private func readDocument(_ url: URL) throws -> String {
    let scoped = url.startAccessingSecurityScopedResource()
    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
    var coordinatorError: NSError?
    var returned: Result<String, Error>?
    NSFileCoordinator().coordinate(readingItemAt: url, options: [],
                                   error: &coordinatorError) { coordinatedURL in
        returned = Result { try TextFiles.read(coordinatedURL) }
    }
    if let coordinatorError { throw coordinatorError }
    guard let returned else { throw CocoaError(.fileReadUnknown) }
    return try returned.get()
}

private struct SettingsView: View {
    @Binding var stardust: Bool
    @State private var busy = false
    @State private var release: MobileRelease?
    @State private var status = "Tap to look for a newer mobile preview."
    var body: some View {
        Form {
            Section("Appearance") {
                Toggle("Stardust", isOn: $stardust).accessibilityIdentifier("stardust-toggle")
            }
            Section {
                LabeledContent("Installed", value: buildVersion)
                Button("Check for Updates") {
                    busy = true
                    release = nil
                    status = "Checking…"
                    Task {
                        defer { busy = false }
                        do {
                            release = try await MobileUpdates.check(installed: buildVersion)
                            status = release == nil ? "No newer mobile preview was found."
                                : "A newer mobile preview is available."
                        } catch {
                            status = "Couldn’t check for updates. Try again later."
                        }
                    }
                }.disabled(busy).accessibilityIdentifier("check-updates")
                Text(status).font(.footnote)
                if let release { Link("View version " + release.version, destination: release.url) }
            } header: {
                Text("Software Update")
            } footer: {
                Text("Manual only. Nothing is downloaded or installed automatically. Installing a new build still requires an Apple-supported signing and installation route.")
            }
        }
    }
}
