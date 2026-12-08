import Foundation

public enum WorkspaceError: LocalizedError {
    case fileTooLarge
    case unsupportedText

    public var errorDescription: String? {
        switch self {
        case .fileTooLarge: "The file is over the 256 KB preview limit."
        case .unsupportedText: "This file isn’t UTF‑8 text."
        }
    }
}

public enum TextFiles {
    public static let limit = 256 * 1024

    public static func read(_ url: URL) throws -> String {
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        var data = Data()
        while data.count <= limit {
            guard let chunk = try handle.read(upToCount: limit + 1 - data.count),
                  !chunk.isEmpty else { break }
            data.append(chunk)
        }
        return try decode(data)
    }

    public static func decode(_ data: Data) throws -> String {
        guard data.count <= limit else { throw WorkspaceError.fileTooLarge }
        guard let text = String(data: data, encoding: .utf8),
              !text.utf8.contains(0) else { throw WorkspaceError.unsupportedText }
        return text
    }
}

public struct Scratchpad {
    public let url: URL

    public init(url: URL) { self.url = url }

    public func load() throws -> String {
        do {
            return try TextFiles.read(url)
        } catch let error as NSError where error.domain == NSCocoaErrorDomain &&
            error.code == NSFileReadNoSuchFileError {
            return ""
        } catch let error as NSError where error.domain == NSPOSIXErrorDomain && error.code == 2 {
            return ""
        }
    }

    public func save(_ text: String) throws {
        guard text.utf8.count <= TextFiles.limit else { throw WorkspaceError.fileTooLarge }
        guard !text.utf8.contains(0) else { throw WorkspaceError.unsupportedText }
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(),
                                                withIntermediateDirectories: true)
        try Data(text.utf8).write(to: url, options: .atomic)
    }
}
