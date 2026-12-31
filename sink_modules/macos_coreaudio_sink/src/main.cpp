#include <imgui.h>
#include <module.h>
#include <gui/gui.h>
#include <signal_path/signal_path.h>
#include <signal_path/sink.h>
#include <dsp/buffer/packer.h>
#include <dsp/convert/stereo_to_mono.h>
#include <utils/flog.h>
#include <config.h>
#include <core.h>
#include <AudioToolbox/AudioToolbox.h>

// --- NATIVE MAC SYSTEM THREAD HEADERS ---
#include <mach/mach_init.h>
#include <mach/thread_act.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <sched.h>

#define CONCAT(a, b) ((std::string(a) + b).c_str())

SDRPP_MOD_INFO{
    /* Name:            */ "macos_coreaudio_sink",
    /* Description:     */ "CoreAudio sink module for macOS",
    /* Author:          */ "Sanny Sanoff and his aider",
    /* Version:         */ 0, 1, 0,
    /* Max instances    */ 1
};

static ConfigManager config;
static constexpr int CA_PACKER_FRAMES = 512;
static constexpr int CA_PREFILL_FRAMES = 2 * CA_PACKER_FRAMES;
static constexpr int CA_HIGH_WATER = 3 * CA_PACKER_FRAMES;

class CoreAudioSink : SinkManager::Sink {
public:
    struct AudioDevice {
        AudioDeviceID id;
        std::string name;
        std::vector<double> sampleRates;
        std::string sampleRatesTxt;
        bool isInput = false;
    };
    // --- PRODUCTION-GRADE LOCK-FREE DECOUPLING BUFFER ---
    static const int RING_BUFFER_SIZE = 65536;
    dsp::stereo_t ringBuffer[RING_BUFFER_SIZE];
    std::atomic<int> writeIndex{0};
    std::atomic<int> readIndex{0};
    // ----------------------------------------------------

    dsp::stream<dsp::stereo_t> microphone = "coreaudio_sink.microphone";
    AudioUnit inputUnit = nullptr;
    bool useMic = false;
    int micDevId = -1;

    CoreAudioSink(SinkManager::Stream* stream, std::string streamName) {
        // Load mic config
        config.acquire();
        _stream = stream;
        _streamName = streamName;
        // Avoid full device enumeration during startup. Some macOS virtual/proxy
        // devices can block CoreAudio property queries before the HTTP debug
        // server is ready.
        enumerateDefaultDevices();

        if (!config.conf.contains(_streamName) || !config.conf[_streamName].is_object()) {
            config.conf[_streamName] = json({});
        }
        if (config.conf[_streamName].contains("useMic")) {
            useMic = config.conf[_streamName]["useMic"];
        }
        if (config.conf[_streamName].contains("micDevice")) {
            std::string micDevice = config.conf[_streamName]["micDevice"];
            for (int i = 0; i < devices.size(); i++) {
                if (devices[i].isInput && devices[i].name == micDevice) {
                    micDevId = i;
                    break;
                }
            }
        }
        config.release(true);
        s2m.init(_stream->sinkOut);
        stereoPacker.init(_stream->sinkOut, 8192);

        playStateHandler.handler = playStateChangeHandler;
        playStateHandler.ctx = this;
        gui::mainWindow.onPlayStateChange.bindHandler(&playStateHandler);

        // Load config
        config.acquire();
        if (!config.conf.contains(_streamName) || !config.conf[_streamName].is_object()) {
            config.conf[_streamName] = json({});
        }
        if (!config.conf[_streamName].contains("device") || !config.conf[_streamName]["device"].is_string()) {
            config.conf[_streamName]["device"] = "";
        }
        if (!config.conf[_streamName].contains("devices") || !config.conf[_streamName]["devices"].is_object()) {
            config.conf[_streamName]["devices"] = json({});
        }
        std::string device = config.conf[_streamName]["device"];
        config.release(true);

        selectByName(device);
    }

    ~CoreAudioSink() {
        stop();
        gui::mainWindow.onPlayStateChange.unbindHandler(&playStateHandler);
    }

    void start() {
        if (running || !gui::mainWindow.isPlaying()) { return; }
        running = doStart();
    }

    void stop() {
        if (!running) { return; }
        doStop();
        running = false;
    }

    void selectFirst() {
        for (int i = 0; i < (int)devices.size(); i++) {
            if (!devices[i].isInput) {
                selectById(i);
                return;
            }
        }
    }

    void selectByName(std::string name) {
        for (int i = 0; i < (int)devices.size(); i++) {
            if (!devices[i].isInput && devices[i].name == name) {
                selectById(i);
                return;
            }
        }
        selectFirst();
    }

    void selectById(int id) {
        if (id < 0 || id >= (int)devices.size() || devices[id].isInput || devices[id].sampleRates.empty()) { return; }
        
        devId = id;
        auto& dev = devices[devId];

        // Load sample rate from config
        config.acquire();
        if (!config.conf.contains(_streamName) || !config.conf[_streamName].is_object()) {
            config.conf[_streamName] = json({});
        }
        if (!config.conf[_streamName].contains("devices") || !config.conf[_streamName]["devices"].is_object()) {
            config.conf[_streamName]["devices"] = json({});
        }
        if (!config.conf[_streamName]["devices"].contains(dev.name)) {
            config.conf[_streamName]["devices"][dev.name] = dev.sampleRates[0];
        }
        sampleRate = config.conf[_streamName]["devices"][dev.name];
        config.release(true);

        // Find sample rate ID
        bool found = false;
        for (int i = 0; i < dev.sampleRates.size(); i++) {
            if (dev.sampleRates[i] == sampleRate) {
                srId = i;
                found = true;
                break;
            }
        }
        if (!found) {
            sampleRate = dev.sampleRates[0];
            srId = 0;
        }

        _stream->setSampleRate(sampleRate);


        // Restart audio if running
        if (running) {
            doStop();
            doStart();
        }
    }

    void menuHandler() {
        float menuWidth = ImGui::GetContentRegionAvail().x;

        // The constructor only picks up the system default devices to keep startup safe.
        // Build the full device list once, lazily, when the menu is first opened.
        if (!fullDeviceListBuilt) {
            fullDeviceListBuilt = true;
            config.acquire();
            std::string wanted = config.conf[_streamName]["device"];
            std::string wantedMic = (config.conf[_streamName].contains("micDevice") && config.conf[_streamName]["micDevice"].is_string())
                                    ? config.conf[_streamName]["micDevice"].get<std::string>()
                                    : std::string();
            config.release();
            if (wanted.empty() && devId >= 0 && devId < (int)devices.size() && !devices[devId].isInput) {
                wanted = devices[devId].name;
            }
            if (wantedMic.empty() && micDevId >= 0 && micDevId < (int)devices.size() && devices[micDevId].isInput) {
                wantedMic = devices[micDevId].name;
            }
            AudioDeviceID prevOutId = (devId >= 0 && devId < (int)devices.size()) ? devices[devId].id : kAudioObjectUnknown;
            double prevSampleRate = sampleRate;
            bool wasRunning = running;
            // Temporarily clear running so selectByName doesn't restart if the active device didn't change
            running = false;
            enumerateDevices();
            micDevId = -1;
            if (!wantedMic.empty()) {
                for (int i = 0; i < (int)devices.size(); i++) {
                    if (devices[i].isInput && devices[i].name == wantedMic) {
                        micDevId = i;
                        break;
                    }
                }
            }
            selectByName(wanted);
            running = wasRunning;
            if (running && devId >= 0 && devId < (int)devices.size() &&
                (devices[devId].id != prevOutId || sampleRate != prevSampleRate)) {
                doStop();
                doStart();
            }
        }

        // Output device selection (exclude input-only entries used by Microphone)
        std::vector<int> outputIndices;
        int currentOutIdx = 0;
        for (int i = 0; i < (int)devices.size(); i++) {
            if (!devices[i].isInput) {
                if (i == devId) {
                    currentOutIdx = (int)outputIndices.size();
                }
                outputIndices.push_back(i);
            }
        }

        ImGui::SetNextItemWidth(menuWidth);
        if (!outputIndices.empty()) {
            struct OutputListCtx {
                std::vector<AudioDevice>* devs;
                std::vector<int>* idxs;
            } listCtx = { &devices, &outputIndices };
            if (ImGui::Combo(("##_coreaudio_sink_dev_" + _streamName).c_str(), &currentOutIdx, [](void* data, int idx, const char** out_text) {
                auto* c = (OutputListCtx*)data;
                *out_text = c->devs->at(c->idxs->at(idx)).name.c_str();
                return true;
            }, &listCtx, (int)outputIndices.size())) {
                int selectedId = outputIndices[currentOutIdx];
                selectById(selectedId);
                config.acquire();
                config.conf[_streamName]["device"] = devices[devId].name;
                config.release(true);
            }
        }

        // Sample rate selection
        if (devId >= 0 && devId < devices.size()) {
            ImGui::SetNextItemWidth(menuWidth);
            if (ImGui::Combo(("##_coreaudio_sink_sr_" + _streamName).c_str(), &srId, devices[devId].sampleRatesTxt.c_str())) {
                sampleRate = devices[devId].sampleRates[srId];
                _stream->setSampleRate(sampleRate);
                if (running) {
                    doStop();
                    doStart();
                }
                config.acquire();
                config.conf[_streamName]["devices"][devices[devId].name] = sampleRate;
                config.release(true);
            }
        }
        
        if (underflow != 0) {
            // ImGui::SameLine();
            // ImGui::Text("Underflow %d", underflow);
        }

        // Microphone section
        if (ImGui::CollapsingHeader("Microphone")) {
            // Use microphone checkbox
            if (ImGui::Checkbox("Use Microphone", &useMic)) {
                config.acquire();
                config.conf[_streamName]["useMic"] = useMic;
                config.release(true);
                if (running) {
                    doStop();
                    doStart();
                }
            }

            // Microphone device selection
            if (useMic) {
                ImGui::SetNextItemWidth(menuWidth);
                
                // Build list of input devices
                std::vector<AudioDevice> inputDevices;
                std::string inputDevList;
                for (auto& dev : devices) {
                    if (dev.isInput) {
                        inputDevices.push_back(dev);
                        inputDevList += dev.name;
                        inputDevList += '\0';
                    }
                }

                // Find current micDevId in input devices
                int currentMicDevIdx = 0;
                if (micDevId >= 0 && micDevId < devices.size()) {
                    for (int i = 0; i < inputDevices.size(); i++) {
                        if (inputDevices[i].id == devices[micDevId].id) {
                            currentMicDevIdx = i;
                            break;
                        }
                    }
                }

                if (ImGui::Combo("##_coreaudio_sink_mic_dev", &currentMicDevIdx, inputDevList.c_str())) {
                    // Find the selected device in main devices list
                    for (int i = 0; i < devices.size(); i++) {
                        if (devices[i].id == inputDevices[currentMicDevIdx].id) {
                            micDevId = i;
                            break;
                        }
                    }
                    
                    config.acquire();
                    config.conf[_streamName]["micDevice"] = devices[micDevId].name;
                    config.release(true);
                    
                    if (running) {
                        doStop();
                        doStart();
                    }
                }
            }
        }
    }

private:
    bool doStart() {
        if (devId < 0 || devId >= (int)devices.size() || devices[devId].isInput) { return false; }

        // Create output audio unit for the selected device. HALOutput is required:
        // DefaultOutput always renders to the system default device and ignores the selection.
        AudioComponentDescription desc = {
            .componentType = kAudioUnitType_Output,
            .componentSubType = kAudioUnitSubType_HALOutput,
            .componentManufacturer = kAudioUnitManufacturer_Apple,
            .componentFlags = 0,
            .componentFlagsMask = 0
        };

        AudioComponent comp = AudioComponentFindNext(NULL, &desc);
        if (!comp) {
            flog::error("Could not find audio component for device");
            return false;
        }

        // Create the audio unit first
        OSStatus status = AudioComponentInstanceNew(comp, &audioUnit);
        if (status != noErr) {
            flog::error("Could not create audio unit instance");
            return false;
        }

        // Bind the unit to the selected device, otherwise it renders to the default one
        AudioDeviceID outDev = devices[devId].id;
        status = AudioUnitSetProperty(audioUnit,
                                    kAudioOutputUnitProperty_CurrentDevice,
                                    kAudioUnitScope_Global,
                                    0,
                                    &outDev,
                                    sizeof(outDev));
        if (status != noErr) {
            flog::error("Could not set output device: {0}", (int)status);
            AudioComponentInstanceDispose(audioUnit);
            audioUnit = nullptr;
            return false;
        }

        // Set stream format with lower latency settings
        AudioStreamBasicDescription streamFormat = {
            .mSampleRate = sampleRate,
            .mFormatID = kAudioFormatLinearPCM,
            .mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved,
            .mBytesPerPacket = sizeof(float),
            .mFramesPerPacket = 1,
            .mBytesPerFrame = sizeof(float),
            .mChannelsPerFrame = 2,
            .mBitsPerChannel = sizeof(float) * 8,
            .mReserved = 0
        };

        status = AudioUnitSetProperty(audioUnit,
                                    kAudioUnitProperty_StreamFormat,
                                    kAudioUnitScope_Input,
                                    0,
                                    &streamFormat,
                                    sizeof(streamFormat));
        if (status != noErr) {
            flog::error("Could not set stream format");
            AudioComponentInstanceDispose(audioUnit);
            audioUnit = nullptr;
            return false;
        }

        // Set render callback
        AURenderCallbackStruct callback = {
            .inputProc = renderCallback,
            .inputProcRefCon = this
        };

        status = AudioUnitSetProperty(audioUnit,
                                    kAudioUnitProperty_SetRenderCallback,
                                    kAudioUnitScope_Input,
                                    0,
                                    &callback,
                                    sizeof(callback));
        if (status != noErr) {
            flog::error("Could not set render callback");
            AudioComponentInstanceDispose(audioUnit);
            audioUnit = nullptr;
            return false;
        }

        // Define global buffer frame size cushion early
        UInt32 bufferFrameSize = 4096;

        // Set maximum frames per slice BEFORE initialization
        status = AudioUnitSetProperty(audioUnit,
                                    kAudioUnitProperty_MaximumFramesPerSlice,
                                    kAudioUnitScope_Global,
                                    0,
                                    &bufferFrameSize,
                                    sizeof(bufferFrameSize));
        if (status != noErr) {
            flog::warn("Could not set MaximumFramesPerSlice on output unit");
        }

        // Initialize audio unit now that frames are allocated
        status = AudioUnitInitialize(audioUnit);
        if (status != noErr) {
            flog::error("Could not initialize audio unit");
            AudioComponentInstanceDispose(audioUnit);
            audioUnit = nullptr;
            return false;
        }

        // Start audio unit
        status = AudioOutputUnitStart(audioUnit);
        if (status != noErr) {
            flog::error("Could not start audio unit");
            AudioUnitUninitialize(audioUnit);
            AudioComponentInstanceDispose(audioUnit);
            audioUnit = nullptr;
            return false;
        }

        // Set up microphone input if enabled
        if (useMic && micDevId >= 0 && micDevId < devices.size() && devices[micDevId].isInput) {
            AudioComponentDescription desc = {
                .componentType = kAudioUnitType_Output,
                .componentSubType = kAudioUnitSubType_HALOutput,
                .componentManufacturer = kAudioUnitManufacturer_Apple,
                .componentFlags = 0,
                .componentFlagsMask = 0
            };

            AudioComponent comp = AudioComponentFindNext(NULL, &desc);
            if (!comp) {
                flog::error("Could not find audio component for microphone");
                return false;
            }

            status = AudioComponentInstanceNew(comp, &inputUnit);
            if (status != noErr) {
                flog::error("Could not create microphone audio unit");
                return false;
            }

            // Enable input on the audio unit
            UInt32 enableInput = 1;
            status = AudioUnitSetProperty(inputUnit,
                                        kAudioOutputUnitProperty_EnableIO,
                                        kAudioUnitScope_Input,
                                        1, // Input element
                                        &enableInput,
                                        sizeof(enableInput));
            if (status != noErr) {
                flog::error("Could not enable input on microphone device");
                return false;
            }

            // Disable output on the audio unit
            UInt32 disableOutput = 0;
            status = AudioUnitSetProperty(inputUnit,
                                        kAudioOutputUnitProperty_EnableIO,
                                        kAudioUnitScope_Output,
                                        0, // Output element
                                        &disableOutput,
                                        sizeof(disableOutput));
            if (status != noErr) {
                flog::error("Could not disable output on microphone device");
                return false;
            }

            // Set microphone device
            status = AudioUnitSetProperty(inputUnit,
                                        kAudioOutputUnitProperty_CurrentDevice,
                                        kAudioUnitScope_Global,
                                        0,
                                        &devices[micDevId].id,
                                        sizeof(devices[micDevId].id));
            if (status != noErr) {
                flog::error("Could not set microphone device: {}", status);
                return false;
            }

            // Set stream format
            AudioStreamBasicDescription streamFormat = {
                .mSampleRate = sampleRate,
                .mFormatID = kAudioFormatLinearPCM,
                .mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked,
                .mBytesPerPacket = sizeof(float),
                .mFramesPerPacket = 1,
                .mBytesPerFrame = sizeof(float),
                .mChannelsPerFrame = 1,
                .mBitsPerChannel = sizeof(float) * 8,
                .mReserved = 0
            };

            status = AudioUnitSetProperty(inputUnit,
                                        kAudioUnitProperty_StreamFormat,
                                        kAudioUnitScope_Output,
                                        1,
                                        &streamFormat,
                                        sizeof(streamFormat));
            if (status != noErr) {
                flog::error("Could not set microphone stream format");
                return false;
            }

            // Set input callback
            AURenderCallbackStruct callback = {
                .inputProc = inputCallback,
                .inputProcRefCon = this
            };

            status = AudioUnitSetProperty(inputUnit,
                                        kAudioOutputUnitProperty_SetInputCallback,
                                        kAudioUnitScope_Global,
                                        0,
                                        &callback,
                                        sizeof(callback));
            if (status != noErr) {
                flog::error("Could not set microphone input callback");
                return false;
            }

            // Initialize and start microphone
            status = AudioUnitInitialize(inputUnit);
            if (status != noErr) {
                flog::error("Could not initialize microphone audio unit");
                return false;
            }

            status = AudioOutputUnitStart(inputUnit);
            if (status != noErr) {
                flog::error("Could not start microphone audio unit");
                return false;
            }

            sigpath::sinkManager.defaultInputAudio.setInput(&microphone);
            sigpath::sinkManager.defaultInputAudio.start();
        }

        // Reset lock-free memory indexing positions ahead of execution
        writeIndex.store(0, std::memory_order_relaxed);
        readIndex.store(0, std::memory_order_relaxed);
        primed = 0;

        // Small packer blocks keep the jitter-buffer latency low while the
        // render callback still gets a steady supply of samples.
        stereoPacker.setSampleCount(CA_PACKER_FRAMES);
        stereoPacker.start();
        return true;
    }

    static OSStatus inputCallback(void* inRefCon,
                                AudioUnitRenderActionFlags* ioActionFlags,
                                const AudioTimeStamp* inTimeStamp,
                                UInt32 inBusNumber,
                                UInt32 inNumberFrames,
                                AudioBufferList* ioData) {
        CoreAudioSink* _this = (CoreAudioSink*)inRefCon;

        // Strict boundary check against our maximum hardware slice limit
        UInt32 safeFrames = (inNumberFrames > 4096) ? 4096 : inNumberFrames;

        // Pristine fixed-size stack allocation. Zero heap locks, zero VLA risk.
        float stackBuffer[4096]; 

        AudioBufferList bufferList;
        bufferList.mNumberBuffers = 1;
        bufferList.mBuffers[0].mDataByteSize = safeFrames * sizeof(float);
        bufferList.mBuffers[0].mData = stackBuffer;
        bufferList.mBuffers[0].mNumberChannels = 1;

        OSStatus status = AudioUnitRender(_this->inputUnit,
                                        ioActionFlags,
                                        inTimeStamp,
                                        inBusNumber,
                                        safeFrames,
                                        &bufferList);
        if (status != noErr) {
            return status;
        }

        float* input = (float*)bufferList.mBuffers[0].mData;
        auto out = (dsp::stereo_t*)_this->microphone.writeBuf;
        for (UInt32 i = 0; i < safeFrames; i++) {
            out[i].l = input[i];
            out[i].r = input[i];
        }
        _this->microphone.swap(safeFrames);

        return noErr;
    }

    static void playStateChangeHandler(bool newState, void* ctx) {
        CoreAudioSink* _this = (CoreAudioSink*)ctx;
        if (newState) {
            _this->start();
        }
        else {
            _this->stop();
        }
    }

    void doStop() {
        if (audioUnit) {
            // Stop and uninitialize in the correct order
            OSStatus status = AudioOutputUnitStop(audioUnit);
            if (status != noErr) {
                flog::warn("Failed to stop audio unit: {}", status);
            }
            
            status = AudioUnitUninitialize(audioUnit);
            if (status != noErr) {
                flog::warn("Failed to uninitialize audio unit: {}", status);
            }
            
            status = AudioComponentInstanceDispose(audioUnit);
            if (status != noErr) {
                flog::warn("Failed to dispose audio unit: {}", status);
            }
            audioUnit = nullptr;
        }
        
        if (inputUnit) {
            // Stop and uninitialize in the correct order
            OSStatus status = AudioOutputUnitStop(inputUnit);
            if (status != noErr) {
                flog::warn("Failed to stop input unit: {}", status);
            }
            
            status = AudioUnitUninitialize(inputUnit);
            if (status != noErr) {
                flog::warn("Failed to uninitialize input unit: {}", status);
            }
            
            status = AudioComponentInstanceDispose(inputUnit);
            if (status != noErr) {
                flog::warn("Failed to dispose input unit: {}", status);
            }
            inputUnit = nullptr;
        }
        
        stereoPacker.stop();
        primed = 0;
        if (useMic) {
            sigpath::sinkManager.defaultInputAudio.stop();
            sigpath::sinkManager.defaultInputAudio.setInput(nullptr);
        }
    }

    std::vector<dsp::stereo_t> stereoBuffer;

    static OSStatus renderCallback(void* inRefCon,
                                 AudioUnitRenderActionFlags* ioActionFlags,
                                 const AudioTimeStamp* inTimeStamp,
                                 UInt32 inBusNumber,
                                 UInt32 inNumberFrames,
                                 AudioBufferList* ioData) {
        CoreAudioSink* _this = (CoreAudioSink*)inRefCon;

        if (!ioData || ioData->mNumberBuffers < 1 || !ioData->mBuffers[0].mData) {
            return noErr;
        }

        // --- ONE-TIME REAL-TIME KERNEL THREAD ELEVATION ---
        static thread_local bool threadElevated = false;
        if (!threadElevated) {
            struct sched_param param;
            param.sched_priority = 99;
            pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);

            mach_timebase_info_data_t timebaseInfo;
            mach_timebase_info(&timebaseInfo);

            thread_time_constraint_policy_data_t policy;
            policy.period = (uint32_t)((1000000.0 * timebaseInfo.denom) / timebaseInfo.numer);
            policy.computation = (uint32_t)((500000.0 * timebaseInfo.denom) / timebaseInfo.numer);
            policy.constraint = (uint32_t)((800000.0 * timebaseInfo.denom) / timebaseInfo.numer);
            policy.preemptible = true;

            thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY, 
                              (thread_policy_t)&policy, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
            
            threadElevated = true;
        }
        // --------------------------------------------------

        float* left = (float*)ioData->mBuffers[0].mData;
        float* right = left;
        if (ioData->mNumberBuffers > 1 && ioData->mBuffers[1].mData) {
            right = (float*)ioData->mBuffers[1].mData;
        }

        if (!gui::mainWindow.isPlaying()) {
            memset(left, 0, inNumberFrames * sizeof(float));
            memset(right, 0, inNumberFrames * sizeof(float));
            return noErr;
        }

        // 1. NON-BLOCKING PASS: Move one blocking stereoPacker block into the
        // atomic ring buffer, but only when the ring has room. This is the
        // sink's flow control: without it an unpaced source fills the ring
        // faster than the device drains it.
        int w = _this->writeIndex.load(std::memory_order_acquire);
        int r = _this->readIndex.load(std::memory_order_relaxed);
        int avail_pre = (w >= r) ? (w - r) : (RING_BUFFER_SIZE - r + w);
        if (_this->stereoPacker.out.isDataReady() && avail_pre < CA_HIGH_WATER) {
            int count = _this->stereoPacker.out.read();
            if (count > 0 && _this->stereoPacker.out.readBuf != nullptr) {
                for (int i = 0; i < count; i++) {
                    _this->ringBuffer[w] = _this->stereoPacker.out.readBuf[i];
                    w = (w + 1) % RING_BUFFER_SIZE;
                }
                _this->writeIndex.store(w, std::memory_order_release);
                _this->stereoPacker.out.flush();
            }
        }

        // 2. ATOMIC EVALUATION: Determine how many samples are safely available to play
        int available = (w >= r) ? (w - r) : (RING_BUFFER_SIZE - r + w);

        // Wait for two packer blocks before starting playback so normal
        // production jitter never empties the ring at a block boundary.
        if (!_this->primed) {
            if (available >= CA_PREFILL_FRAMES) {
                _this->primed = 1;
            }
            else {
                _this->underflow = 1;
                memset(left, 0, inNumberFrames * sizeof(float));
                memset(right, 0, inNumberFrames * sizeof(float));
                return noErr;
            }
        }

        int limit = std::min<int>((int)inNumberFrames, available);

        // 3. ZERO-LOCK READ: Extract samples directly from atomic slots to output hardware
        for (int i = 0; i < limit; i++) {
            left[i] = _this->ringBuffer[r].l;
            right[i] = _this->ringBuffer[r].r;
            r = (r + 1) % RING_BUFFER_SIZE;
        }
        _this->readIndex.store(r, std::memory_order_release);

        // 4. UNDERFLOW RECOVERY: Fill missing audio segments with pure silence cushion
        if (limit < (int)inNumberFrames) {
            _this->underflow = 1;
            _this->primed = 0;
            int remainder = inNumberFrames - limit;
            memset(left + limit, 0, remainder * sizeof(float));
            memset(right + limit, 0, remainder * sizeof(float));
        } else {
            _this->underflow = 0;
        }

        return noErr;
    }

    void enumerateDevices() {
        devices.clear();
        AudioObjectPropertyAddress prop = {
            .mSelector = kAudioHardwarePropertyDevices,
            .mScope = kAudioObjectPropertyScopeGlobal,
            .mElement = kAudioObjectPropertyElementMain
        };

        UInt32 size = 0;
        OSStatus status = AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &prop, 0, NULL, &size);
        if (status != noErr) {
            flog::error("Could not get audio devices size");
            return;
        }

        UInt32 count = size / sizeof(AudioDeviceID);
        AudioDeviceID* deviceIDs = new AudioDeviceID[count];
        status = AudioObjectGetPropertyData(kAudioObjectSystemObject, &prop, 0, NULL, &size, deviceIDs);
        if (status != noErr) {
            flog::error("Could not get audio devices");
            delete[] deviceIDs;
            return;
        }

        for (UInt32 i = 0; i < count; i++) {
            AudioDevice device;
            device.id = deviceIDs[i];

            // Get device name. The scope must be reset: the loop leaves it set to Input
            // from the previous iteration, which makes this query fail for some devices.
            prop.mSelector = kAudioObjectPropertyName;
            prop.mScope = kAudioObjectPropertyScopeGlobal;
            CFStringRef name = NULL;
            size = sizeof(name);
            status = AudioObjectGetPropertyData(device.id, &prop, 0, NULL, &size, &name);
            if (status == noErr && name) {
                char buffer[256];
                CFStringGetCString(name, buffer, 256, kCFStringEncodingUTF8);
                device.name = buffer;
                CFRelease(name);
            }

            // Check if device has output channels
            prop.mSelector = kAudioDevicePropertyStreamConfiguration;
            prop.mScope = kAudioDevicePropertyScopeOutput;
            status = AudioObjectGetPropertyDataSize(device.id, &prop, 0, NULL, &size);
            if (status == noErr) {
                AudioBufferList* bufferList = (AudioBufferList*)malloc(size);
                status = AudioObjectGetPropertyData(device.id, &prop, 0, NULL, &size, bufferList);
                if (status == noErr && bufferList->mNumberBuffers > 0) {
                    device.isInput = false;
                    // Get supported sample rates
                    prop.mSelector = kAudioDevicePropertyAvailableNominalSampleRates;
                    status = AudioObjectGetPropertyDataSize(device.id, &prop, 0, NULL, &size);
                    if (status == noErr) {
                        AudioValueRange* ranges = (AudioValueRange*)malloc(size);
                        status = AudioObjectGetPropertyData(device.id, &prop, 0, NULL, &size, ranges);
                        if (status == noErr) {
                            UInt32 rangeCount = size / sizeof(AudioValueRange);
                            for (UInt32 j = 0; j < rangeCount; j++) {
                                double min = ranges[j].mMinimum;
                                double max = ranges[j].mMaximum;
                                // Add common rates between min and max
                                if (min <= 44100 && max >= 44100) device.sampleRates.push_back(44100);
                                if (min <= 48000 && max >= 48000) device.sampleRates.push_back(48000);
                                if (min <= 96000 && max >= 96000) device.sampleRates.push_back(96000);
                                if (min <= 192000 && max >= 192000) device.sampleRates.push_back(192000);
                            }
                            // Sort and create text list
                            std::sort(device.sampleRates.begin(), device.sampleRates.end());
                            device.sampleRates.erase(std::unique(device.sampleRates.begin(), device.sampleRates.end()), device.sampleRates.end());
                            for (auto sr : device.sampleRates) {
                                device.sampleRatesTxt += std::to_string((int)sr);
                                device.sampleRatesTxt += '\0';
                            }
                        }
                        free(ranges);
                    }

                    if (!device.sampleRates.empty()) {
                        devices.push_back(device);
                    }
                }
                free(bufferList);
            }

            // Check if device has input channels
            prop.mSelector = kAudioDevicePropertyStreamConfiguration;
            prop.mScope = kAudioDevicePropertyScopeInput;
            status = AudioObjectGetPropertyDataSize(device.id, &prop, 0, NULL, &size);
            if (status == noErr) {
                AudioBufferList* bufferList = (AudioBufferList*)malloc(size);
                status = AudioObjectGetPropertyData(device.id, &prop, 0, NULL, &size, bufferList);
                if (status == noErr && bufferList->mNumberBuffers > 0) {
                    device.isInput = true;
                    devices.push_back(device);
                }
                free(bufferList);
            }
        }

        delete[] deviceIDs;
    }

    bool addDevice(AudioDeviceID id, bool isInput) {
        if (id == kAudioObjectUnknown) { return false; }

        AudioDevice device;
        device.id = id;
        device.isInput = isInput;

        AudioObjectPropertyAddress prop = {
            .mSelector = kAudioObjectPropertyName,
            .mScope = kAudioObjectPropertyScopeGlobal,
            .mElement = kAudioObjectPropertyElementMain
        };

        CFStringRef name = NULL;
        UInt32 size = sizeof(name);
        OSStatus status = AudioObjectGetPropertyData(device.id, &prop, 0, NULL, &size, &name);
        if (status == noErr && name) {
            char buffer[256];
            CFStringGetCString(name, buffer, 256, kCFStringEncodingUTF8);
            device.name = buffer;
            CFRelease(name);
        }
        if (device.name.empty()) { return false; }

        if (!isInput) {
            prop.mSelector = kAudioDevicePropertyAvailableNominalSampleRates;
            status = AudioObjectGetPropertyDataSize(device.id, &prop, 0, NULL, &size);
            if (status == noErr && size > 0) {
                AudioValueRange* ranges = (AudioValueRange*)malloc(size);
                status = AudioObjectGetPropertyData(device.id, &prop, 0, NULL, &size, ranges);
                if (status == noErr) {
                    UInt32 rangeCount = size / sizeof(AudioValueRange);
                    for (UInt32 j = 0; j < rangeCount; j++) {
                        double min = ranges[j].mMinimum;
                        double max = ranges[j].mMaximum;
                        if (min <= 44100 && max >= 44100) device.sampleRates.push_back(44100);
                        if (min <= 48000 && max >= 48000) device.sampleRates.push_back(48000);
                        if (min <= 96000 && max >= 96000) device.sampleRates.push_back(96000);
                        if (min <= 192000 && max >= 192000) device.sampleRates.push_back(192000);
                    }
                }
                free(ranges);
            }
            if (device.sampleRates.empty()) {
                device.sampleRates.push_back(44100);
                device.sampleRates.push_back(48000);
            }
            std::sort(device.sampleRates.begin(), device.sampleRates.end());
            device.sampleRates.erase(std::unique(device.sampleRates.begin(), device.sampleRates.end()), device.sampleRates.end());
            for (auto sr : device.sampleRates) {
                device.sampleRatesTxt += std::to_string((int)sr);
                device.sampleRatesTxt += '\0';
            }
        }

        devices.push_back(device);
        return true;
    }

    void enumerateDefaultDevices() {
        devices.clear();

        AudioObjectPropertyAddress prop = {
            .mSelector = kAudioHardwarePropertyDefaultOutputDevice,
            .mScope = kAudioObjectPropertyScopeGlobal,
            .mElement = kAudioObjectPropertyElementMain
        };

        AudioDeviceID id = kAudioObjectUnknown;
        UInt32 size = sizeof(id);
        OSStatus status = AudioObjectGetPropertyData(kAudioObjectSystemObject, &prop, 0, NULL, &size, &id);
        if (status == noErr) {
            addDevice(id, false);
        }

        prop.mSelector = kAudioHardwarePropertyDefaultInputDevice;
        id = kAudioObjectUnknown;
        size = sizeof(id);
        status = AudioObjectGetPropertyData(kAudioObjectSystemObject, &prop, 0, NULL, &size, &id);
        if (status == noErr) {
            addDevice(id, true);
        }
    }

    SinkManager::Stream* _stream;
    dsp::convert::StereoToMono s2m;
    dsp::buffer::Packer<dsp::stereo_t> stereoPacker;

    std::string _streamName;

    bool fullDeviceListBuilt = false;
    int srId = 0;
    int devId = -1;
    bool running = false;
    int underflow = 0; // 1 = small underflow, 2 = full underflow
    int primed = 0;
    EventHandler<bool> playStateHandler;

    std::vector<AudioDevice> devices;
    double sampleRate = 48000;

    AudioUnit audioUnit = nullptr;
};

class CoreAudioSinkModule : public ModuleManager::Instance {
public:
    CoreAudioSinkModule(std::string name) {
        this->name = name;
        provider.create = create_sink;
        provider.ctx = this;

        sigpath::sinkManager.registerSinkProvider("CoreAudio", provider);
    }

    ~CoreAudioSinkModule() {
        sigpath::sinkManager.unregisterSinkProvider("CoreAudio");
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
        return (SinkManager::Sink*)(new CoreAudioSink(stream, streamName));
    }

    std::string name;
    bool enabled = true;
    SinkManager::SinkProvider provider;
};

MOD_EXPORT void _INIT_() {
    json def = json({});
    config.setPath(core::args["root"].s() + "/coreaudio_sink_config.json");
    config.load(def);
    config.enableAutoSave();
}

MOD_EXPORT ModuleManager::Instance* _CREATE_INSTANCE_(std::string name) {
    CoreAudioSinkModule* instance = new CoreAudioSinkModule(name);
    return instance;
}

MOD_EXPORT void _DELETE_INSTANCE_(void* instance) {
    delete (CoreAudioSinkModule*)instance;
}

MOD_EXPORT void _END_() {
    config.disableAutoSave();
    config.save();
}
