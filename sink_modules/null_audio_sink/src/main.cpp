#include <imgui.h>
#include <module.h>
#include <gui/gui.h>
#include <signal_path/signal_path.h>
#include <signal_path/sink.h>
#include <dsp/buffer/packer.h>
#include <dsp/sink.h>
#include <utils/flog.h>
#include <config.h>
#include <core.h>
#include <http_debug_server.h>
#include <atomic>
#include <thread>
#include <chrono>
#include <memory>
#include <map>
#include <mutex>

#define CONCAT(a, b) ((std::string(a) + b).c_str())

SDRPP_MOD_INFO{
    /* Name:            */ "null_audio_sink",
    /* Description:     */ "Null audio sink with sample counter for testing",
    /* Author:          */ "Sanny;Hermes",
    /* Version:         */ 0, 1, 0,
    /* Max instances    */ 1
};

static ConfigManager config;

struct NullAudioSinkState {
    std::atomic<int64_t> totalSamples{0};
    std::atomic<float> currentSampleRate{48000.0f};
};

class NullAudioSink : public SinkManager::Sink {
public:
    std::shared_ptr<NullAudioSinkState> state;
    std::string streamName;

    NullAudioSink(SinkManager::Stream* stream, std::string streamName)
        : state(std::make_shared<NullAudioSinkState>()), ns(&state->totalSamples) {
        _stream = stream;
        this->streamName = streamName;
        ns.init(stream->sinkOut);
        
        flog::info("NullAudioSink created for stream: {}", streamName);
    }

    ~NullAudioSink() {
        stop();
    }

    void start() {
        if (running) { return; }
        state->currentSampleRate = _stream->getSampleRate();
        state->totalSamples = 0;
        ns.start();
        running = true;
        flog::info("NullAudioSink started at {} Hz", (float)state->currentSampleRate.load());
    }

    void stop() {
        if (!running) { return; }
        ns.stop();
        running = false;
        flog::info("NullAudioSink stopped. Total samples: {}", (int64_t)state->totalSamples.load());
    }

    void menuHandler() {
        ImGui::Text("Null Audio Sink (Test)");
        ImGui::Text("Sample rate: %.0f Hz", (float)state->currentSampleRate.load());
        ImGui::Text("Total samples: %lld", (long long)state->totalSamples.load());
        if (running) {
            ImGui::Text("Status: RUNNING");
        } else {
            ImGui::Text("Status: STOPPED");
        }
    }

    SinkManager::Stream* _stream;

private:
    // Custom null sink DSP block that counts samples
    class CountingNull : public dsp::Sink<dsp::stereo_t> {
    public:
        std::atomic<int64_t>* counter;
        
        CountingNull(std::atomic<int64_t>* counter) : counter(counter) {}
        
        int run() override {
            int count = _in->read();
            if (count < 0) { return -1; }
            if (count > 0) {
                *counter += count;
            }
            _in->flush();
            return count;
        }
    };

    CountingNull ns;
    bool running = false;
};

class NullAudioSinkModule : public ModuleManager::Instance {
public:
    NullAudioSinkModule(std::string name) {
        this->name = name;
        provider.create = create_sink;
        provider.ctx = this;

        sigpath::sinkManager.registerSinkProvider("NullAudioSink", provider);
        
        // Register procfs endpoints for control and monitoring
        httpdebug::procfs::registerEndpoint("/null_audio_sink/samples", 
            [this]() -> std::string {
                auto state = getSinkState();
                if (state) {
                    return std::to_string((long long)state->totalSamples.load());
                }
                return "uninitialized";
            }, 
            nullptr, 
            httpdebug::procfs::Type::Int);
        
        httpdebug::procfs::registerEndpoint("/null_audio_sink/sample_rate",
            [this]() -> std::string {
                auto state = getSinkState();
                if (state) {
                    return std::to_string((double)state->currentSampleRate.load());
                }
                return "uninitialized";
            },
            nullptr,
            httpdebug::procfs::Type::Float);
        
        httpdebug::procfs::registerEndpoint("/null_audio_sink/status",
            [this]() -> std::string {
                auto state = getSinkState();
                if (state) {
                    return state->totalSamples.load() > 0 ? "active" : "idle";
                }
                return "uninitialized";
            },
            nullptr,
            httpdebug::procfs::Type::String);
        
        httpdebug::procfs::registerEndpoint("/null_audio_sink/select",
            [this]() -> std::string {
                // GET returns current stream info
                std::string selected = getSelectedStream();
                return "{\"stream\":\"" + selected + "\", \"selected\":" + (selected.empty() ? "false" : "true") + "}";
            },
            [this](const std::string& val) {
                // POST: set sink for the specified stream
                std::string streamName = val;
                if (streamName.empty()) {
                    // Default: use first available stream
                    auto names = sigpath::sinkManager.getStreamNames();
                    if (!names.empty()) {
                        streamName = names[0];
                    }
                }
                if (!streamName.empty()) {
                    flog::info("NullAudioSink: selecting for stream '{}'", streamName);
                    selectStream(streamName);
                }
            },
            httpdebug::procfs::Type::String);

        flog::info("NullAudioSinkModule created");
    }

    ~NullAudioSinkModule() {
        httpdebug::procfs::unregister("/null_audio_sink/samples");
        httpdebug::procfs::unregister("/null_audio_sink/sample_rate");
        httpdebug::procfs::unregister("/null_audio_sink/status");
        httpdebug::procfs::unregister("/null_audio_sink/select");
        sigpath::sinkManager.unregisterSinkProvider("NullAudioSink");
    }

    void postInit() {}

    void enable() {
        enabled = true;
    }

    void disable() {
        enabled = false;
    }

    bool isEnabled() {
        return enabled;
    }

    // Automation channel — invoked by debug HTTP server
    std::string handleDebugCommand(const std::string& cmd, const std::string& args) override {
        if (cmd == "select") {
            std::string streamName = args;
            if (streamName.empty()) {
                auto names = sigpath::sinkManager.getStreamNames();
                if (!names.empty()) streamName = names[0];
            }
            if (!streamName.empty()) {
                flog::info("NullAudioSink: selecting for stream '{}'", streamName);
                selectStream(streamName);
                return "{\"status\": \"ok\", \"stream\": \"" + streamName + "\"}";
            }
            return "{\"error\": \"no stream available\"}";
        }
        if (cmd == "get_samples") {
            auto state = getSinkState();
            if (state) {
                return "{\"samples\": " + std::to_string((long long)state->totalSamples.load()) + "}";
            }
            return "{\"error\": \"uninitialized\"}";
        }
        if (cmd == "get_status") {
            auto state = getSinkState();
            if (state) {
                std::string status = state->totalSamples.load() > 0 ? "active" : "idle";
                return "{\"status\": \"" + status + "\", \"samples\": " + std::to_string((long long)state->totalSamples.load()) + ", \"sample_rate\": " + std::to_string((double)state->currentSampleRate.load()) + "}";
            }
            return "{\"status\": \"uninitialized\"}";
        }
        return "{\"error\": \"unknown command: " + cmd + "\"}";
    }

private:
    static SinkManager::Sink* create_sink(SinkManager::Stream* stream, std::string streamName, void* ctx) {
        auto module = (NullAudioSinkModule*)ctx;
        auto sink = new NullAudioSink(stream, streamName);
        {
            std::lock_guard<std::mutex> lock(module->stateMutex);
            module->sinkStates[streamName] = sink->state;
            module->selectedStream = streamName;
        }
        return sink;
    }

    void selectStream(const std::string& streamName) {
        sigpath::sinkManager.setStreamSink(streamName, "NullAudioSink");
        std::lock_guard<std::mutex> lock(stateMutex);
        selectedStream = streamName;
    }

    std::string getSelectedStream() {
        std::lock_guard<std::mutex> lock(stateMutex);
        return selectedStream;
    }

    std::shared_ptr<NullAudioSinkState> getSinkState() {
        std::lock_guard<std::mutex> lock(stateMutex);
        if (selectedStream.empty()) { return nullptr; }
        auto state = sinkStates.find(selectedStream);
        return state == sinkStates.end() ? nullptr : state->second.lock();
    }

    std::string name;
    std::string selectedStream;
    bool enabled = true;
    SinkManager::SinkProvider provider;
    std::map<std::string, std::weak_ptr<NullAudioSinkState>> sinkStates;
    std::mutex stateMutex;
};

MOD_EXPORT void _INIT_() {
    json def = json({});
    config.setPath(core::args["root"].s() + "/null_audio_sink_config.json");
    config.load(def);
    config.enableAutoSave();
}

MOD_EXPORT ModuleManager::Instance* _CREATE_INSTANCE_(std::string name) {
    NullAudioSinkModule* instance = new NullAudioSinkModule(name);
    return instance;
}

MOD_EXPORT void _DELETE_INSTANCE_(void* instance) {
    delete (NullAudioSinkModule*)instance;
}

MOD_EXPORT void _END_() {
    config.disableAutoSave();
    config.save();
}
