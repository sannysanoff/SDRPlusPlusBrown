#include <imgui.h>
#include <module.h>
#include <gui/gui.h>
#include <signal_path/signal_path.h>
#include <signal_path/sink.h>
#include <portaudio.h>
#include <dsp/buffer/packer.h>
#include <dsp/convert/stereo_to_mono.h>
#include <utils/flog.h>
#include <config.h>
#include <algorithm>
#include <core.h>

#define CONCAT(a, b) ((std::string(a) + b).c_str())

#define BLOCK_SIZE_DIVIDER 60
#define AUDIO_LATENCY      1.0 / 60.0

SDRPP_MOD_INFO{
    /* Name:            */ "new_portaudio_sink",
    /* Description:     */ "Audio sink module for SDR++",
    /* Author:          */ "Ryzerth;Maxime Biette",
    /* Version:         */ 0, 1, 0,
    /* Max instances    */ 1
};

static ConfigManager config;

class AudioSink : SinkManager::Sink {
public:
    struct AudioDevice_t {
        const PaDeviceInfo* deviceInfo;
        const PaHostApiInfo* hostApiInfo;
        PaDeviceIndex id;
        int defaultSrId;
        PaStreamParameters params;
        std::vector<double> sampleRates;
        std::string sampleRatesTxt;
    };

    struct DeviceCombo {
        std::map<std::string, AudioDevice_t> devices;
        std::vector<std::string> deviceNames;
        std::string deviceNamesTxt;

        AudioDevice_t selectedDev;
        std::string selectedDevName;

        int devId;
        int srId;

        std::string configSuffix;

        void clear() {
            devices.clear();
            deviceNames.clear();
            deviceNamesTxt.clear();
        }

        std::function<PaDeviceIndex()> getDefaultDevice;

    };

    AudioSink(SinkManager::Stream* stream, std::string streamName) {
        _stream = stream;
        _streamName = streamName;
        inputDevice.configSuffix = "_in";
        inputDevice.getDefaultDevice = Pa_GetDefaultInputDevice;
        outputDevice.getDefaultDevice = Pa_GetDefaultOutputDevice;

        // Create config if it doesn't exist
        config.acquire();
        if (!config.conf.contains(_streamName)) {
            config.conf[_streamName]["device"] = "";
            config.conf[_streamName]["device"+inputDevice.configSuffix] = "";
            config.conf[_streamName]["devices"] = json::object();
            config.conf[_streamName]["devices"+inputDevice.configSuffix] = json::object();
        }
        if (!config.conf[_streamName].contains("device"+inputDevice.configSuffix)) {
            config.conf[_streamName]["device"+inputDevice.configSuffix] = "";
            config.conf[_streamName]["devices"+inputDevice.configSuffix] = json::object();
        }
        if (config.conf[_streamName].contains("micInput")) {
            micInput = config.conf[_streamName]["micInput"];
        }
        if (config.conf[_streamName].contains("microphoneAllowAll")) {
            microphoneAllowAll = config.conf[_streamName]["microphoneAllowAll"];
        }
        std::string selected = config.conf[_streamName]["device"];
        std::string selectedIn = config.conf[_streamName]["device"+inputDevice.configSuffix];
        config.release(true);

        // Register the play state handler
        playStateHandler.handler = playStateChangeHandler;
        playStateHandler.ctx = this;
        gui::mainWindow.onPlayStateChange.bindHandler(&playStateHandler);

        // Initialize DSP blocks
        packer.init(_stream->sinkOut, 1024);
        s2m.init(&packer.out);


        // Refresh devices and select the one from the config
        refreshDevices();
        selectDevByName(outputDevice, selected);
        selectDevByName(inputDevice, selectedIn);

    }

    ~AudioSink() {
        stop();
        gui::mainWindow.onPlayStateChange.unbindHandler(&playStateHandler);
    }

    std::string inputDeviceInfo = "Idle";
    PaStream *microphonePaStream = nullptr;
    dsp::stream<dsp::stereo_t> microphone = "new_portaudio_sink.microphone";
    bool micInput = true;
    bool microphoneAllowAll = false;

    static int microphoneCallback(const void *inputBuffer, void *outputBuffer,
                                  unsigned long framesPerBuffer,
                                  const PaStreamCallbackTimeInfo *timeInfo,
                                  PaStreamCallbackFlags statusFlags,
                                  void *userData) {
        AudioSink *_this = (AudioSink*)userData;
        for(int q=0; q<framesPerBuffer; q++) {
            _this->microphone.writeBuf[q].l = _this->microphone.writeBuf[q].r = ((const float*)inputBuffer)[q];
        }
        _this->microphone.swap(framesPerBuffer);
        return paContinue;
    }

    void start() {
        if (running || outputDevice.selectedDevName.empty()) { return; }

        // Get device and samplerate
        AudioDevice_t& dev = outputDevice.devices[outputDevice.deviceNames[outputDevice.devId]];
        double sampleRate = dev.sampleRates[outputDevice.srId];
        int blockSize = sampleRate / BLOCK_SIZE_DIVIDER;

        // Set the SDR++ stream sample rate
        _stream->setSampleRate(sampleRate);

        // Update the block size on the packer
        packer.setSampleCount(blockSize);

        // Clear read stop signals
        packer.out.clearReadStop();
        s2m.out.clearReadStop();

        // Open the stream
        PaError err;
        if (dev.deviceInfo->maxOutputChannels == 1) {
            packer.start();
            s2m.start();
            stereo = false;
            err = Pa_OpenStream(&devStream, NULL, &dev.params, sampleRate, blockSize, paNoFlag, _mono_cb, this);
        }
        else {
            packer.start();
            stereo = true;
            err = Pa_OpenStream(&devStream, NULL, &dev.params, sampleRate, blockSize, paNoFlag, _stereo_cb, this);
        }

        // In case of error, abort
        if (err) {
            flog::error("PortAudio error {0}: {1}", err, Pa_GetErrorText(err));
            devStream = nullptr;
            packer.out.stopReader();
            s2m.out.stopReader();
            packer.stop();
            s2m.stop();
            packer.out.clearReadStop();
            s2m.out.clearReadStop();
            return;
        }

        flog::info("Starting PortAudio stream at {0} S/s", sampleRate);

        // Start stream
        err = Pa_StartStream(devStream);
        if (err) {
            flog::error("PortAudio error {0}: {1}", err, Pa_GetErrorText(err));
            Pa_CloseStream(devStream);
            devStream = nullptr;
            packer.out.stopReader();
            s2m.out.stopReader();
            packer.stop();
            s2m.stop();
            packer.out.clearReadStop();
            s2m.out.clearReadStop();
            return;
        }


        if (micInput && inputDevice.deviceNames.size() > 0) {
            // microphone is here.
            auto inputIndex = inputDevice.devices[inputDevice.deviceNames[inputDevice.devId]].id;
            if (inputIndex == paNoDevice) {
                // no device
            } else {

                auto mdev = Pa_GetDeviceInfo(inputIndex);

                inputDeviceInfo = "Input: " + std::string(mdev->name);
                unsigned int bufferFrames = 48000 / 200;
                err = Pa_OpenDefaultStream(&microphonePaStream, 1, 0, paFloat32, 48000, bufferFrames, microphoneCallback, this);
                if (err != paNoError) {
                    const char *errtxt = Pa_GetErrorText(err);
                    inputDeviceInfo = std::string("Open: ") + errtxt;
                    microphonePaStream = nullptr;
                } else {
                    err = Pa_StartStream(microphonePaStream);
                    if (err != paNoError) {
                        const char *errtxt = Pa_GetErrorText(err);
                        inputDeviceInfo = std::string("Start: ") + errtxt;
                        Pa_CloseStream(microphonePaStream);
                        microphonePaStream = nullptr;
                    } else {
                        inputDeviceInfo = "Running: " + std::string(mdev->name);
                    }
                }
            }
        }
        if (microphonePaStream) {
            flog::info("sigpath::sinkManager.defaultInputAudio.init(microphone)");
            sigpath::sinkManager.defaultInputAudio.setInput(&microphone);
            sigpath::sinkManager.defaultInputAudio.start();
        } else {
            sigpath::sinkManager.defaultInputAudio.setInput(nullptr);
        }

        running = true;
    }

    void stop() {
        if (!running || outputDevice.selectedDevName.empty()) { return; }

        if (microphonePaStream) {
            Pa_AbortStream(microphonePaStream);
            Pa_CloseStream(microphonePaStream);
            sigpath::sinkManager.defaultInputAudio.stop();
            sigpath::sinkManager.defaultInputAudio.setInput(nullptr);
            microphonePaStream = nullptr;
        }

        // Unblock any active reader and abort PortAudio before stopping upstream DSP
        packer.out.stopReader();
        s2m.out.stopReader();

        if (devStream) {
            // Stop stream
            Pa_AbortStream(devStream);

            // Close the stream
            Pa_CloseStream(devStream);
            devStream = nullptr;
        }

        // Stop DSP
        packer.stop();
        s2m.stop();


        inputDeviceInfo = "Stopped";
        running = false;
    }

    void menuHandler() {
        float menuWidth = ImGui::GetContentRegionAvail().x;

        // Select device

        auto renderDevCombo = [&](DeviceCombo &dev) {
            ImGui::SetNextItemWidth(menuWidth);
            if (ImGui::Combo(CONCAT("##audio_sink_dev_sel", dev.configSuffix), &dev.devId, dev.deviceNamesTxt.c_str())) {
                selectDevByName(dev, dev.deviceNames[dev.devId]);
                stop();
                start();
                if (dev.selectedDevName != "") {
                    config.acquire();
                    config.conf[_streamName]["device"+dev.configSuffix] = dev.selectedDevName;
                    config.release(true);
                }
            }
        };

        auto &dev = outputDevice;
        renderDevCombo(dev);


        // Select sample rate
        ImGui::SetNextItemWidth(menuWidth);
        if (ImGui::Combo("##audio_sink_sr_sel", &dev.srId, dev.selectedDev.sampleRatesTxt.c_str())) {
            stop();
            start();
            if (dev.selectedDevName != "") {
                config.acquire();
                config.conf[_streamName]["devices"+dev.configSuffix][dev.selectedDevName] = dev.selectedDev.sampleRates[dev.srId];
                config.release(true);
            }
        }

        if (ImGui::Checkbox("Mic input (restart needed)", &micInput)) {
            config.acquire();
            config.conf[_streamName]["micInput"] = micInput;
            config.release(true);
        }
        if (micInput) {
            /*
            if (ImGui::Checkbox("List all devices (restart)", &microphoneAllowAll)) {
                config.acquire();
                config.conf[_streamName]["microphoneAllowAll"] = microphoneAllowAll;
                config.release(true);
            }
             */
            renderDevCombo(inputDevice);
        }
        ImGui::Text("Mic Status: %s", inputDeviceInfo.c_str());
    }

    bool stereo = false;

private:
    static void playStateChangeHandler(bool newState, void* ctx) {
        AudioSink* _this = (AudioSink*)ctx;

        // Wake up reader to send nulls instead of data in preparation for shutoff
        if (newState) {
            if (_this->stereo) {
                _this->packer.out.stopReader();
            }
            else {
                _this->s2m.out.stopReader();
            }
        }
        else {
            if (_this->stereo) {
                _this->packer.out.clearReadStop();
            }
            else {
                _this->s2m.out.clearReadStop();
            }
        }
    }

    void refreshDevices() {
        // Clear current list
        inputDevice.clear();
        outputDevice.clear();

        // Get number of devices
        int devCount = Pa_GetDeviceCount();
        char buffer[128];

        auto populateDevices = [&](auto &d, const std::string &inout, bool isMicrophone, bool microphoneAllowAll) {
            for (int i = 0; i < devCount; i++) {
                AudioDevice_t dev;

                // Get device info
                dev.deviceInfo = Pa_GetDeviceInfo(i);
                dev.hostApiInfo = Pa_GetHostApiInfo(dev.deviceInfo->hostApi);
                dev.id = i;

                // Check if device is usable
                if (isMicrophone) {
                    if (!microphoneAllowAll) {
                        if (dev.deviceInfo->maxInputChannels == 0) { continue; }
                    }
                } else {
                    if (dev.deviceInfo->maxOutputChannels == 0) { continue; }
                }
#ifdef _WIN32
                // On Windows, use only WASAPI
            if (dev.hostApiInfo->type == paMME || dev.hostApiInfo->type == paWDMKS) { continue; }
#endif
                // Zero out output params
                dev.params.device = i;
                dev.params.sampleFormat = paFloat32;
                auto inputParams = &dev.params;
                auto outputParams = &dev.params;
                if (isMicrophone) {
                    dev.params.suggestedLatency = std::min<PaTime>(AUDIO_LATENCY, dev.deviceInfo->defaultLowInputLatency);
                    dev.params.channelCount = 1;
                    outputParams = nullptr;
                } else {
                    dev.params.suggestedLatency = std::min<PaTime>(AUDIO_LATENCY, dev.deviceInfo->defaultLowOutputLatency);
                    dev.params.channelCount = std::min<int>(dev.deviceInfo->maxOutputChannels, 2);
                    inputParams = nullptr;
                }
                dev.params.hostApiSpecificStreamInfo = NULL;

                // List available sample rates
                for (int sr = 12000; sr < 200000; sr += 12000) {
                    if (Pa_IsFormatSupported(inputParams, outputParams, sr) != paFormatIsSupported) { continue; }
                    dev.sampleRates.push_back(sr);
                }
                for (int sr = 11025; sr < 192000; sr += 11025) {
                    if (Pa_IsFormatSupported(inputParams, outputParams, sr) != paFormatIsSupported) { continue; }
                    dev.sampleRates.push_back(sr);
                }

                // If no sample rates are supported, cancel adding device
                if (dev.sampleRates.empty()) {
                    continue;
                }

                // Sort sample rate list
                std::sort(dev.sampleRates.begin(), dev.sampleRates.end(), [](double a, double b) { return (a < b); });

                // Generate text list for UI
                int srId = 0;
                int _48kId = -1;
                for (auto sr : dev.sampleRates) {
                    snprintf(buffer, sizeof buffer, "%d", (int)sr);
                    dev.sampleRatesTxt += buffer;
                    dev.sampleRatesTxt += '\0';

                    // Save ID of the default sample rate and 48KHz
                    if (sr == dev.deviceInfo->defaultSampleRate) { dev.defaultSrId = srId; }
                    if (sr == 48000.0) { _48kId = srId; }
                    srId++;
                }

                // If a 48KHz option was found, use it instead of the default
                if (_48kId >= 0) { dev.defaultSrId = _48kId; }

                std::string apiName = dev.hostApiInfo->name;

#ifdef _WIN32
                // Shorten the names on windows
            if (apiName.rfind("Windows ", 0) == 0) {
                apiName = apiName.substr(8);
            }
#endif
                // Create device name and save to list
                snprintf(buffer, sizeof buffer, "%d. %s: [%s] %s", i, inout.c_str(), apiName.c_str(), dev.deviceInfo->name);
                d.devices[buffer] = dev;
                d.deviceNames.push_back(buffer);
                d.deviceNamesTxt += buffer;
                d.deviceNamesTxt += '\0';
            }
        };

        populateDevices(outputDevice, "Play", false, false);
        populateDevices(inputDevice, "Rec", true, microphoneAllowAll);

    }

    void selectDefault(DeviceCombo &dev) {
        if (dev.devices.empty()) {
            dev.selectedDevName = "";
            return;
        }

        // Search for the default device
        PaDeviceIndex defId = dev.getDefaultDevice();
        for (auto const& [name, d] : dev.devices) {
            if (d.id != defId) { continue; }
            selectDevByName(dev, name);
            return;
        }

        // If default not found, select first
        selectDevByName(dev, dev.deviceNames[0]);
    }



    void selectDevByName(DeviceCombo &dev, std::string name) {
        auto devIt = std::find(dev.deviceNames.begin(), dev.deviceNames.end(), name);
        if (devIt == dev.deviceNames.end()) {
            selectDefault(dev);
            return;
        }

        // Load the device name, device descriptor and device ID
        dev.selectedDevName = name;
        dev.selectedDev = dev.devices[name];
        dev.devId = std::distance(dev.deviceNames.begin(), devIt);

        // Load config
        config.acquire();
        if (!config.conf[_streamName]["devices"+dev.configSuffix].contains(name)) {
            config.conf[_streamName]["devices"+dev.configSuffix][name] = dev.selectedDev.sampleRates[dev.selectedDev.defaultSrId];
        }
        config.release(true);

        // Find the sample rate ID, if not use default
        bool found = false;
        double selectedSr = config.conf[_streamName]["devices"+dev.configSuffix][name];
        for (int i = 0; i < dev.selectedDev.sampleRates.size(); i++) {
            if (dev.selectedDev.sampleRates[i] != selectedSr) { continue; }
            dev.srId = i;
            found = true;
            break;
        }
        if (!found) {
            dev.srId = dev.selectedDev.defaultSrId;
        }
    }

    template <typename SampleT>
    static int nonBlockingStreamCallback(dsp::stream<SampleT>& outStream, void* output, unsigned long frameCount) {
        memset(output, 0, frameCount * sizeof(SampleT));

        if (!outStream.isDataReady()) {
            return 0;
        }

        int count = outStream.read();
        if (count > 0 && gui::mainWindow.isPlaying()) {
            int toCopy = (std::min<int>)(count, frameCount);
            memcpy(output, outStream.readBuf, toCopy * sizeof(SampleT));
        }
        outStream.flush();
        return 0;
    }

    static int _mono_cb(const void* input, void* output, unsigned long frameCount,
                        const PaStreamCallbackTimeInfo* timeInfo, PaStreamCallbackFlags statusFlags, void* userData) {
        return nonBlockingStreamCallback(((AudioSink*)userData)->s2m.out, output, frameCount);
    }

    static int _stereo_cb(const void* input, void* output, unsigned long frameCount,
                          const PaStreamCallbackTimeInfo* timeInfo, PaStreamCallbackFlags statusFlags, void* userData) {
        return nonBlockingStreamCallback(((AudioSink*)userData)->packer.out, output, frameCount);
    }

    std::string _streamName;

    bool running = false;

    DeviceCombo outputDevice;
    DeviceCombo inputDevice;

    SinkManager::Stream* _stream;
    dsp::buffer::Packer<dsp::stereo_t> packer;
    dsp::convert::StereoToMono s2m;

    PaStream* devStream = nullptr;

    EventHandler<bool> playStateHandler;
};

class AudioSinkModule : public ModuleManager::Instance {
public:
    AudioSinkModule(std::string name) {
        this->name = name;
        provider.create = create_sink;
        provider.ctx = this;

        Pa_Initialize();

        sigpath::sinkManager.registerSinkProvider("New Audio", provider);
    }

    ~AudioSinkModule() {
        sigpath::sinkManager.unregisterSinkProvider("New Audio");
        Pa_Terminate();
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

private:
    static SinkManager::Sink* create_sink(SinkManager::Stream* stream, std::string streamName, void* ctx) {
        return (SinkManager::Sink*)(new AudioSink(stream, streamName));
    }

    std::string name;
    bool enabled = true;
    SinkManager::SinkProvider provider;
};

MOD_EXPORT void _INIT_() {
    config.setPath(std::string(core::getRoot()) + "/new_audio_sink_config.json");
    config.load(json::object());
    config.enableAutoSave();
}

MOD_EXPORT ModuleManager::Instance* _CREATE_INSTANCE_(std::string name) {
    AudioSinkModule* instance = new AudioSinkModule(name);
    return instance;
}

MOD_EXPORT void _DELETE_INSTANCE_(void* instance) {
    delete (AudioSinkModule*)instance;
}

MOD_EXPORT void _END_() {
    config.disableAutoSave();
    config.save();
}