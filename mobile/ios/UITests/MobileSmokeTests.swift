import XCTest

final class MobileSmokeTests: XCTestCase {
    @MainActor
    func testOpensUpgradedScratchpad() throws {
        let app = XCUIApplication()
        app.launch()
        let expected = "Voramnia upgrade fixture: Andromeda"
        app.buttons["open-notes"].tap()
        let editor = app.textViews["note-editor"]
        XCTAssertTrue(editor.waitForExistence(timeout: 5))
        let restored = XCTNSPredicateExpectation(
            predicate: NSPredicate(format: "value CONTAINS %@", expected), object: editor)
        XCTAssertEqual(XCTWaiter.wait(for: [restored], timeout: 5), .completed)
        // Neither backup control writes anything until the owner chooses a file location.
        XCTAssertTrue(app.buttons["export-note"].exists)
        XCTAssertTrue(app.buttons["restore-note"].exists)
    }

    @MainActor
    func testNotesSurviveRelaunchAndSettingsAreBuiltIn() {
        let app = XCUIApplication()
        app.launch()
        app.buttons["open-notes"].tap()
        let editor = app.textViews["note-editor"]
        XCTAssertTrue(editor.waitForExistence(timeout: 5))
        editor.tap()
        let marker = " Voramnia " + UUID().uuidString
        editor.typeText(marker)
        let hideKeyboard = app.buttons["hide-note-keyboard"]
        if hideKeyboard.waitForExistence(timeout: 2) { hideKeyboard.tap() }
        app.buttons["save-note"].tap()
        XCTAssertTrue(app.staticTexts["Saved on this device."].waitForExistence(timeout: 5))
        app.terminate()
        app.launch()
        app.buttons["open-notes"].tap()
        XCTAssertTrue(editor.waitForExistence(timeout: 5))
        XCTAssertTrue((editor.value as? String)?.contains(marker) == true)
        app.buttons["close-panel"].tap()
        app.buttons["open-settings"].tap()
        let stardust = app.switches["stardust-toggle"]
        XCTAssertTrue(stardust.waitForExistence(timeout: 5))
        let original = stardust.value as? String
        stardust.tap()
        XCTAssertNotEqual(stardust.value as? String, original)
        XCTAssertTrue(app.buttons["check-updates"].exists)
        app.buttons["close-panel"].tap()
        app.buttons["open-files"].tap()
        XCTAssertTrue(app.buttons["open-document"].waitForExistence(timeout: 5))
    }
}
