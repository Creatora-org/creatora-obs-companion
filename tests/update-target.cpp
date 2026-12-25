#include "update-target.hpp"
#include <cstdio>

int main()
{
    using namespace CompanionUpdate;
    struct Case { const char *obs, *qt, *expected; };
    const Case cases[] = {
        {"32.1.0", "6.8.3", "32.1"}, {"32.1.1", "6.8.3", "32.1"}, {"32.1.2", "6.8.3", "32.1"},
        {"32.1.2", "6.11.1", ""}, {"32.2.0", "6.11.1", "32.2"}, {"32.2.2", "6.11.1", "32.2"},
        {"32.2.3", "6.8.3", ""}, {"32.3.0", "6.11.1", ""}, {"33.0.1", "6.11.1", "33.0"},
        {"33.1.0", "6.11.2", "33.0"}, {"33.1.0-beta1", "6.11.1", "33.0"}, {"33.1.0-rc1", "6.11.1", "33.0"},
        {"33.1.0-beta1", "6.12.0", ""}, {"33.1.0-dev", "6.11.1", ""}, {"34.0.0", "6.11.1", ""}
    };
    for (const auto &test : cases) {
        const auto result = target(test.obs, test.qt);
        if (result != test.expected) return 1;
        if (result.isEmpty()) continue;
        QJsonArray assets;
        const auto zip = "creatora-obs-companion-v27.01.1-obs" + result + "-win64.zip";
        for (auto suffix : {"", ".sha256", ".sig"}) {
            if (signedPackage(assets, "v27.01.1", result)) return 2;
            assets.append(QJsonObject{{"name", zip + suffix}, {"state", "uploaded"}, {"size", 384}});
        }
        if (!signedPackage(assets, "v27.01.1", result) || !signedPackage(assets, "t27.01.1", result) ||
            signedPackage(assets, "v27.01.2", result) ||
            signedPackage(assets, "v27.01.1", result == "32.1" ? "32.2" : "32.1")) return 3;
        if (selectPackage(assets, "v27.01.1", test.obs, test.qt) != result) return 4;
    }
    QJsonArray assets;
    auto add = [&](const QString &target, const QString &suffix) {
        assets.append(QJsonObject{{"name", packageName("v26.12.15", target) + suffix},
                                  {"state", "uploaded"}, {"size", 384}});
    };
    auto preview = [&] { return selectPackage(assets, "v26.12.15", "33.1.0-beta1", "6.11.1"); };
    add("33.0.1", "");
    if (preview() != "33.0.1" || signedPackage(assets, "v26.12.15", preview())) return 5;
    for (auto suffix : {"", ".sha256", ".sig"}) add("33.0", suffix);
    add("33.1.0-beta1", "");
    if (preview() != "33.0") return 6;
    add("33.1.0-beta1", ".sha256");
    add("33.1.0-beta1", ".sig");
    if (preview() != "33.1.0-beta1") return 7;
    if (selectPackage(assets, "v26.12.15", "33.1.0-beta2", "6.11.1") != "33.0" ||
        selectPackage(assets, "v26.12.15", "33.0.1", "6.11.1") != "33.0" ||
        !selectPackage(assets, "v26.12.15", "33.1.0-beta1", "6.8.3").isEmpty()) return 8;
    QJsonObject manifest{{"tag_name", "v26.12.15"}, {"draft", false}, {"prerelease", false}, {"assets", assets}};
    if (!validManifest(manifest) || validManifest({})) return 9;
    auto native = [&](const QString &platform) {
        return nativeArchive(assets, "v26.12.15", "33.0.3", "6.11.1", platform);
    };
    for (auto platform : {"macos-arm64", "linux-x86_64"}) {
        const auto archive = QString("creatora-obs-companion-v26.12.15-obs33.0-%1-experimental.tar.gz").arg(platform);
        for (auto suffix : {"", ".sha256", ".sig"}) {
            if (!native(platform).isEmpty()) return 15;
            assets.append(QJsonObject{{"name", archive + suffix}, {"state", "uploaded"}, {"size", 384}});
        }
        if (native(platform) != archive) return 16;
    }
    const QString installer = "creatora-obs-companion-v26.12.15-obs33.0-macos-arm64-experimental.pkg";
    QJsonArray installerAssets;
    for (auto suffix : {"", ".sha256", ".sig"}) {
        if (!nativeArchive(installerAssets, "v26.12.15", "33.0.3", "6.11.1", "macos-arm64").isEmpty())
            return 18;
        QJsonObject asset{{"name", installer + suffix}, {"state", "uploaded"}, {"size", 384}};
        installerAssets.append(asset);
        assets.append(asset);
    }
    if (native("macos-arm64") != installer ||
        nativeArchive(installerAssets, "v26.12.15", "33.0.3", "6.11.1", "macos-arm64") != installer ||
        !native("linux-x86_64").endsWith(".tar.gz")) return 19;
    if (!native("macos-x86_64").isEmpty() ||
        !nativeArchive(assets, "v26.12.15", "32.2.2", "6.11.1", "macos-arm64").isEmpty() ||
        !nativeArchive(assets, "v26.12.15", "33.0.3", "6.8.3", "macos-arm64").isEmpty() ||
        !nativeArchive(assets, "v26.12.16", "33.0.3", "6.11.1", "macos-arm64").isEmpty()) return 17;
    manifest["assets"] = assets;
    if (!validManifest(manifest) || preview() != "33.1.0-beta1" ||
        !signedPackage(assets, "v26.12.15", "33.0")) return 14;
    manifest["prerelease"] = true;
    if (validManifest(manifest)) return 10;
    manifest["prerelease"] = false;
    manifest["tag_name"] = "v26.12.16";
    if (validManifest(manifest)) return 11;
    if (retryTime(403, "0", "1200", {}, {}, 1000) != 1200 ||
        retryTime(403, "45", "1500", "90", {}, 1000) != 1090 ||
        retryTime(403, "45", "1500", {}, "Forbidden", 1000) != 0 ||
        retryTime(403, {}, {}, {}, "Secondary rate limit", 1000) != 1060 ||
        retryTime(429, {}, {}, {}, {}, 1000) != 1060) return 12;
    FeedCache feeds[2];
    feeds[0].age.start();
    if (!feeds[0].fresh() || feeds[1].fresh()) return 13;
    puts("OBS/Qt compatibility, packages, update manifest, cache and retry checks passed");
}
