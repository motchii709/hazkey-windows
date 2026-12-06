// swift-tools-version: 6.1
// The swift-tools-version declares the minimum version of Swift required to build this package.

import PackageDescription

#if os(Windows)
// lld-link on Windows does not understand -rpath; libllama is not used there.
let linkerSettings: [LinkerSetting] = []
#else
let linkerSettings: [LinkerSetting] = [
    .unsafeFlags(["-Xlinker", "-rpath", "-Xlinker", "$ORIGIN/libllama"])
]
#endif

let package = Package(
    name: "hazkey-server",
    products: [
        // Products define the executables and libraries a package produces, making them visible to other packages.
        .executable(
            name: "hazkey-server",
            targets: ["hazkey-server"])
    ],
    traits: [
        "ZenzaiSupport"
    ],
    dependencies: [
        // Fork of 7ka-hiira/AzooKeyKanaKanjiConverter pinned to 8b4befc with a
        // fix for the duplicate ggml_backend_load_all()/ggml_backend_dev_count()
        // declarations in llama-mock.swift (ambiguous use when the Zenzai mock
        // is compiled, e.g. on Windows where Zenzai is disabled).
        .package(
            url: "https://github.com/motchii709/AzooKeyKanaKanjiConverter",
            branch: "hazkey-windows-fix",
            traits: [.trait(name: "Zenzai", condition: .when(traits: ["ZenzaiSupport"]))]),
        .package(url: "https://github.com/apple/swift-protobuf.git", from: "1.27.0"),
    ],
    targets: [
        // Targets are the basic building blocks of a package, defining a module or a test suite.
        // Targets can depend on other targets in this package and products from dependencies.
        .executableTarget(
            name: "hazkey-server",
            dependencies: [
                .product(
                    name: "KanaKanjiConverterModule",
                    package: "AzooKeyKanaKanjiConverter"),
                .product(
                    name: "SwiftUtils",
                    package: "AzooKeyKanaKanjiConverter"),
                .product(name: "SwiftProtobuf", package: "swift-protobuf"),
            ],
            swiftSettings: [.interoperabilityMode(.Cxx)],
            linkerSettings: linkerSettings,
        ),
        .testTarget(
            name: "hazkey-server-tests",
            dependencies: [
                "hazkey-server",
                .product(name: "SwiftProtobuf", package: "swift-protobuf"),
            ],
            swiftSettings: [.interoperabilityMode(.Cxx)],
        ),
    ]
)
