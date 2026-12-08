import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

public struct MobileVersion: Comparable, Sendable {
    let major: UInt
    let minor: UInt
    let patch: UInt

    public init?(_ text: String) {
        let parts = text.split(separator: ".", omittingEmptySubsequences: false)
        guard parts.count == 3 else { return nil }
        let numbers = parts.compactMap { part -> UInt? in
            guard let value = UInt(part), String(value) == part else { return nil }
            return value
        }
        guard numbers.count == 3 else { return nil }
        (major, minor, patch) = (numbers[0], numbers[1], numbers[2])
    }

    public static func < (lhs: Self, rhs: Self) -> Bool {
        (lhs.major, lhs.minor, lhs.patch) < (rhs.major, rhs.minor, rhs.patch)
    }
}

public struct MobileRelease: Equatable, Sendable {
    public let version: String
    public var url: URL {
        URL(string: "https://github.com/Reblebro/Voramnia/releases/tag/mobile-v\(version)")!
    }
}

public enum MobileUpdates {
    private struct Release: Decodable {
        let tag_name: String
        let draft: Bool
    }

    public static func newest(in json: Data, installed: String) throws -> MobileRelease? {
        guard let installedVersion = MobileVersion(installed) else {
            throw URLError(.cannotParseResponse)
        }
        let releases = try JSONDecoder().decode([Release].self, from: json)
        return releases.compactMap { entry -> (MobileVersion, MobileRelease)? in
            guard !entry.draft, entry.tag_name.hasPrefix("mobile-v") else { return nil }
            let text = String(entry.tag_name.dropFirst("mobile-v".count))
            guard let version = MobileVersion(text), version > installedVersion else { return nil }
            return (version, MobileRelease(version: text))
        }.max(by: { $0.0 < $1.0 })?.1
    }

    // Call only from a user-initiated check. No downloading or installing app code.
    public static func check(installed: String) async throws -> MobileRelease? {
        let endpoint = URL(string:
            "https://api.github.com/repos/Reblebro/Voramnia/releases?per_page=100")!
        var request = URLRequest(url: endpoint, cachePolicy: .reloadIgnoringLocalCacheData,
                                 timeoutInterval: 12)
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        let (data, response) = try await URLSession.shared.data(for: request)
        guard let response = response as? HTTPURLResponse, response.url == endpoint,
              response.statusCode == 200 else { throw URLError(.badServerResponse) }
        return try newest(in: data, installed: installed)
    }
}
