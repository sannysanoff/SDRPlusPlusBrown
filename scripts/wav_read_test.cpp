#include <utils/wav.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <iostream>

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) { return 2; }
    const bool expectInvalid = argc == 3 && std::string(argv[2]) == "--expect-invalid";
    const std::string path = argv[1];
    wav::Reader reader(path);
    if (!reader.isValid()) {
        std::cerr << reader.error << "\n";
        return expectInvalid ? 0 : 3;
    }
    if (expectInvalid) { return 10; }

    constexpr std::array<unsigned char, 8> expected{1, 0, 255, 255, 2, 0, 254, 255};
    std::array<unsigned char, 8> buffer{};
    size_t got = reader.readSamples(buffer.data(), buffer.size());
    if (got != buffer.size() || buffer != expected) {
        std::cerr << "full read failed: " << got << "\n";
        return 4;
    }

    const auto originalSize = std::filesystem::file_size(path);
    std::filesystem::resize_file(path, originalSize - 4);
    reader.rewind();
    buffer.fill(0xA5);
    got = reader.readSamples(buffer.data(), buffer.size());
    if (got != 4) {
        std::cerr << "short read count was " << got << ", expected 4\n";
        return 5;
    }
    for (size_t i = 0; i < 4; ++i) {
        if (buffer[i] != expected[i]) {
            std::cerr << "short read changed valid bytes\n";
            return 6;
        }
    }
    for (size_t i = 4; i < buffer.size(); ++i) {
        if (buffer[i] != 0xA5) {
            std::cerr << "short read overwrote unread bytes\n";
            return 7;
        }
    }

    reader.close();
    buffer.fill(0xA5);
    got = reader.readSamples(buffer.data(), buffer.size());
    if (got != 0) {
        std::cerr << "closed read count was " << got << ", expected 0\n";
        return 8;
    }
    for (auto byte : buffer) {
        if (byte != 0xA5) {
            std::cerr << "closed read overwrote the destination\n";
            return 9;
        }
    }
    return 0;
}
