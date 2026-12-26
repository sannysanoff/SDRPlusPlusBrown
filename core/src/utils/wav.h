#pragma once
#include <string>
#include <fstream>
#include <stdint.h>
#include <mutex>
#include "riff.h"
#include "dsp/types.h"
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif


namespace wav {    
    #pragma pack(push, 1)
    struct FormatHeader {
        uint16_t codec;
        uint16_t channelCount;
        uint32_t sampleRate;
        uint32_t bytesPerSecond;
        uint16_t bytesPerSample;
        uint16_t bitDepth;
    };
    #pragma pack(pop)

    enum Format {
        FORMAT_WAV,
        FORMAT_RF64
    };

    enum SampleType {
        SAMP_TYPE_UINT8,
        SAMP_TYPE_INT16,
        SAMP_TYPE_INT32,
        SAMP_TYPE_FLOAT32
    };

    enum Codec {
        CODEC_PCM   = 1,
        CODEC_FLOAT = 3
    };

    class Writer {
    public:
        Writer(int channels = 2, uint64_t samplerate = 48000, Format format = FORMAT_WAV, SampleType type = SAMP_TYPE_INT16);
        ~Writer();

        bool open(std::string path);
        bool isOpen();
        void close();

        void setChannels(int channels);
        void setSamplerate(uint64_t samplerate);
        void setFormat(Format format);
        void setSampleType(SampleType type);

        size_t getSamplesWritten() { return samplesWritten; }

        void write(float* samples, int count);

    private:
        std::recursive_mutex mtx;
        FormatHeader hdr;
        riff::Writer rw;

        int _channels;
        uint64_t _samplerate;
        Format _format;
        SampleType _type;
        size_t bytesPerSamp;

        uint8_t* bufU8 = NULL;
        int16_t* bufI16 = NULL;
        int32_t* bufI32 = NULL;
        size_t samplesWritten = 0;
    };

    struct ComplexDumper {
        FILE *f;

        ComplexDumper(int sampleRate, const std::string &path) {
#ifdef NDEBUG
            f = nullptr;
#else
#ifdef _WIN32
            f = nullptr;
#else
            f = fopen(path.c_str(), "wb");
#endif
#endif
        }

        void dump(void* samples, int nSamples) {
            if (f) {
                fwrite(samples, sizeof(dsp::complex_t), nSamples, f);
            }
        }

        void clear() {
#ifndef NDEBUG
#ifndef _WIN32
            if (f) {
                if (ftruncate(fileno(f), 0) < 0) { // windows version?
                    // Ignore truncate errors
                }
                fseek(f, 0, SEEK_SET);
            }
#endif
#endif
        }

        ~ComplexDumper() {
            if (f) {
                fclose(f);
            }
        }
    };

    class Reader {
    public:

        std::string error;

        Reader(std::string path) {
            error = "";
            file = std::ifstream(path.c_str(), std::ios::binary);
            if (!file.is_open()) {
                error = "cannot open file";
                return;
            }
            file.seekg(0, std::ios::end);
            std::streamoff fileSize = (std::streamoff)file.tellg();
            file.seekg(0);
            char riff[12];
            file.read(riff, sizeof(riff));
            if (file.gcount() != sizeof(riff)) {
                error = "truncated RIFF header";
                return;
            }
            if (memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
                error = "signature mismatch";
                return;
            }
            uint32_t riffSize = u32(riff + 4);
            if (riffSize < 4 || (uint64_t)riffSize + 8 != (uint64_t)fileSize) {
                error = "invalid RIFF size";
                return;
            }

            FormatHeader format{};
            bool haveFormat = false;
            bool haveData = false;
            uint32_t dataSize = 0;
            std::streamoff dataOffset = 0;
            while (true) {
                char header[8];
                file.read(header, sizeof(header));
                std::streamsize got = file.gcount();
                if (got == 0) { break; }
                if (got != sizeof(header)) {
                    error = "truncated RIFF chunk header";
                    return;
                }
                uint32_t chunkSize = u32(header + 4);
                std::streamoff payload = (std::streamoff)file.tellg();
                std::streamoff remaining = fileSize - payload;
                if (payload < 0 || remaining < 0 || (uint64_t)chunkSize > (uint64_t)remaining) {
                    error = "truncated RIFF chunk";
                    return;
                }
                if (memcmp(header, "fmt ", 4) == 0) {
                    if (chunkSize < sizeof(FormatHeader)) {
                        error = "invalid format chunk";
                        return;
                    }
                    char bytes[sizeof(FormatHeader)];
                    file.read(bytes, sizeof(bytes));
                    if (file.gcount() != sizeof(bytes)) {
                        error = "truncated format chunk";
                        return;
                    }
                    format.codec = u16(bytes);
                    format.channelCount = u16(bytes + 2);
                    format.sampleRate = u32(bytes + 4);
                    format.bytesPerSecond = u32(bytes + 8);
                    format.bytesPerSample = u16(bytes + 12);
                    format.bitDepth = u16(bytes + 14);
                    haveFormat = true;
                }
                else if (memcmp(header, "data", 4) == 0 && !haveData) {
                    dataOffset = payload;
                    dataSize = chunkSize;
                    haveData = true;
                }
                std::streamoff next = payload + chunkSize + (chunkSize & 1);
                if (next > fileSize && payload + chunkSize == fileSize) {
                    next--;
                }
                file.clear();
                file.seekg(next);
                if (!file) {
                    error = "invalid RIFF chunk layout";
                    return;
                }
            }
            if (!haveFormat || !haveData) {
                error = "missing format or data chunk";
                return;
            }
            if (format.codec != CODEC_PCM && format.codec != CODEC_FLOAT) {
                error = "unsupported WAV codec";
                return;
            }
            if (format.channelCount == 0 || format.sampleRate == 0) {
                error = "invalid channel count or sample rate";
                return;
            }
            if (format.bitDepth != 8 && format.bitDepth != 16 && format.bitDepth != 32) {
                error = "unsupported WAV bit depth";
                return;
            }
            uint64_t bytesPerFrame = format.bytesPerSample;
            uint64_t expectedBytesPerFrame = (uint64_t)format.channelCount * (format.bitDepth / 8);
            if (bytesPerFrame != expectedBytesPerFrame || bytesPerFrame == 0 ||
                format.bytesPerSecond != format.sampleRate * expectedBytesPerFrame ||
                dataSize % bytesPerFrame != 0) {
                error = "invalid format layout";
                return;
            }
            if (dataSize == 0 || dataOffset < 0 || dataOffset + dataSize > fileSize) {
                error = "missing or truncated audio data";
                return;
            }
            hdr = {};
            hdr.codec = format.codec;
            hdr.channelCount = format.channelCount;
            hdr.sampleRate = format.sampleRate;
            hdr.bytesPerSecond = format.bytesPerSecond;
            hdr.bytesPerSample = format.bytesPerSample;
            hdr.bitDepth = format.bitDepth;
            this->dataSize = dataSize;
            this->dataOffset = dataOffset;
            valid = true;
            file.clear();
            file.seekg(dataOffset);
        }

        uint16_t getCodec() {
            return hdr.codec;
        }

        uint16_t getBitDepth() {
            return hdr.bitDepth;
        }

        uint16_t getChannelCount() {
            return hdr.channelCount;
        }

        uint32_t getSampleRate() {
            return hdr.sampleRate;
        }

        bool isValid() {
            return valid;
        }

        size_t readSamples(void* data, size_t size) {
            size_t done = 0;
            while (done < size) {
                if (bytesRead >= dataSize) {
                    bytesRead = 0;
                    file.clear();
                    file.seekg(dataOffset);
                }
                size_t remaining = dataSize - bytesRead;
                size_t amount = size - done < remaining ? size - done : remaining;
                file.clear();
                file.seekg(dataOffset + bytesRead);
                file.read((char*)data + done, amount);
                std::streamsize got = file.gcount();
                if (got <= 0) { break; }
                bytesRead += got;
                done += got;
            }
            return done;
        }

        size_t readSamples2(void* data, size_t size) {
            if (bytesRead >= dataSize) { return 0; }
            size_t remaining = dataSize - bytesRead;
            size_t amount = size < remaining ? size : remaining;
            file.clear();
            file.seekg(dataOffset + bytesRead);
            file.read((char*)data, amount);
            std::streamsize got = file.gcount();
            if (got > 0) { bytesRead += got; }
            return got > 0 ? got : 0;
        }

        void rewind() {
            bytesRead = 0;
            file.clear();
            file.seekg(dataOffset);
        }

        void close() {
            file.close();
        }

    private:
        static uint16_t u16(const char* p) {
            return (uint16_t)(uint8_t)p[0] | ((uint16_t)(uint8_t)p[1] << 8);
        }

        static uint32_t u32(const char* p) {
            return (uint32_t)(uint8_t)p[0] | ((uint32_t)(uint8_t)p[1] << 8) |
                   ((uint32_t)(uint8_t)p[2] << 16) | ((uint32_t)(uint8_t)p[3] << 24);
        }

        struct WavHeader_t {
            uint16_t codec;
            uint16_t channelCount;
            uint32_t sampleRate;
            uint32_t bytesPerSecond;
            uint16_t bytesPerSample;
            uint16_t bitDepth;
        };

        bool valid = false;
        std::ifstream file;
        size_t bytesRead = 0;
        uint32_t dataSize = 0;
        std::streamoff dataOffset = 0;
        WavHeader_t hdr{};
    };
}
