import Foundation
import XCTest
@testable import VoramniaMobileCore

final class WorkspaceTests: XCTestCase {
    func testNewNoteAndReopenUnicodeNote() throws {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
            .appendingPathComponent("note.txt")
        defer { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
        let pad = Scratchpad(url: url)
        XCTAssertEqual(try pad.load(), "")
        try pad.save("Voramnia\nNight sky ✨")
        XCTAssertEqual(try Scratchpad(url: url).load(), "Voramnia\nNight sky ✨")
        try pad.save("")
        XCTAssertEqual(try Scratchpad(url: url).load(), "")
    }

    func testOversizeSaveKeepsPreviousNote() throws {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: url) }
        let pad = Scratchpad(url: url)
        try pad.save("keep me")
        XCTAssertThrowsError(try pad.save(String(repeating: "é", count: TextFiles.limit)))
        XCTAssertThrowsError(try pad.save("binary\u{0}"))
        XCTAssertEqual(try pad.load(), "keep me")
    }

    func testPortableBackupRoundTripAndValidation() throws {
        let note = "  Andromeda ✨\nA second line.\n"
        let data = Data(note.utf8)
        XCTAssertEqual(try TextFiles.decode(data), note)
        XCTAssertThrowsError(try TextFiles.decode(Data(repeating: 0x61, count: TextFiles.limit + 1)))
        XCTAssertThrowsError(try TextFiles.decode(Data([0x61, 0x00, 0x62])))
        XCTAssertThrowsError(try TextFiles.decode(Data([0xff])))
    }

    func testTextAtLimitAndOneByteOver() throws {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: url) }
        try Data(repeating: 65, count: TextFiles.limit).write(to: url)
        XCTAssertEqual(try TextFiles.read(url).utf8.count, TextFiles.limit)
        try Data(repeating: 65, count: TextFiles.limit + 1).write(to: url)
        XCTAssertThrowsError(try TextFiles.read(url))
    }

    func testInvalidUTF8OrNULIsNotTreatedAsText() throws {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: url) }
        for bytes: [UInt8] in [[0xff, 0xfe], [0x41, 0x00, 0x42]] {
            try Data(bytes).write(to: url)
            XCTAssertThrowsError(try TextFiles.read(url))
        }
    }

    func testPickHighestNumericMobileVersionIgnoreDraftAndDesktop() throws {
        let response = Data("""
        [{"tag_name":"v99.0.0","draft":false},
         {"tag_name":"mobile-v9.0.0","draft":true},
         {"tag_name":"mobile-v0.5.2","draft":false},
         {"tag_name":"mobile-v0.5.12","draft":false},
         {"tag_name":"mobile-v0.5.3","draft":false},
         {"tag_name":"mobile-v0.01.0","draft":false}]
        """.utf8)
        let release = try MobileUpdates.newest(in: response, installed: "0.5.2")
        XCTAssertEqual(release?.version, "0.5.12")
        XCTAssertEqual(release?.url.absoluteString,
            "https://github.com/Reblebro/Voramnia/releases/tag/mobile-v0.5.12")
        XCTAssertNil(try MobileUpdates.newest(in: response, installed: "0.5.12"))
        XCTAssertNil(try MobileUpdates.newest(in: response, installed: "0.5.13"))
    }

    func testMalformedUpdateDataFailsClosed() throws {
        XCTAssertThrowsError(try MobileUpdates.newest(in: Data("{}".utf8), installed: "0.1.0"))
        XCTAssertThrowsError(try MobileUpdates.newest(in: Data("[]".utf8), installed: "invalid"))
        for invalid in ["", "v1.2.3", "1.2.3.4", "1..3", "1.2.+3", "1.2.-3", "1.2.3/evil",
                        "1.2.9999999999999999999999999999"] {
            XCTAssertNil(MobileVersion(invalid), invalid)
        }
    }
}
