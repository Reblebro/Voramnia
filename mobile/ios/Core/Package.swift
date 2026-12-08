// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "VoramniaMobileCore",
    platforms: [.iOS(.v17)],
    products: [.library(name: "VoramniaMobileCore", targets: ["VoramniaMobileCore"])],
    targets: [
        .target(name: "VoramniaMobileCore"),
        .testTarget(name: "VoramniaMobileCoreTests", dependencies: ["VoramniaMobileCore"]),
    ]
)
