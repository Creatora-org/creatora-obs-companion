#include "update-target.hpp"
#include <cstdio>

int main()
{
    using namespace CompanionUpdate;
    struct Case { const char *obs, *qt, *expected; };
    const Case cases[] = {
        {"32.1.2", "6.8.3", "32.1.2"}, {"32.1.2", "6.11.1", ""}, {"32.1.1", "6.8.3", ""},
        {"32.2.0", "6.11.1", "32.2.2"}, {"32.2.2", "6.11.1", "32.2.2"}, {"32.2.3", "6.8.3", ""},
        {"32.3.0", "6.11.1", ""}, {"33.0.1", "6.11.1", "33.0.1"}, {"33.1.0", "6.11.2", "33.0.1"},
        {"33.0.1-beta1", "6.11.1", ""}, {"33.1.0", "6.12.0", ""}, {"34.0.0", "6.11.1", ""}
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
            signedPackage(assets, "v27.01.1", result == "32.1.2" ? "32.2.2" : "32.1.2")) return 3;
    }
    puts("OBS/Qt compatibility and package selection passed");
}
