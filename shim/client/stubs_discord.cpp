// Discord RPC registration replacement for the FTLC client. The original
// discord_register_osx.m is Objective-C (AppKit/LaunchServices) and cannot be
// built by ftlc; this C++ version performs the same games/<appId>.json write.
// Registration through NSBundle is a no-op when running outside an .app bundle,
// which is always the case for the ftlc binary.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <filesystem>
#include <fstream>
#include <string>

#if defined(__APPLE__)
#endif

extern "C" void Discord_Register(const char* applicationId, const char* command) {
    if (!applicationId) return;
    if (!command) {
        fprintf(stderr, "No bundle id found\n");
        return;
    }
    const char* home = getenv("HOME");
    if (!home) return;
    std::filesystem::path dir = std::filesystem::path(home) /
        "Library" / "Application Support" / "discord" / "games";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::filesystem::path file = dir / (std::string(applicationId) + ".json");
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << "{\"command\": \"" << command << "\"}";
}

extern "C" void Discord_RegisterSteamGame(const char* applicationId, const char* steamId) {
    if (!steamId) return;
    char command[256];
    snprintf(command, sizeof(command), "steam://rungameid/%s", steamId);
    Discord_Register(applicationId, command);
}
