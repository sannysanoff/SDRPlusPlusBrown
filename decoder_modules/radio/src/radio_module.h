#pragma once
#include <imgui.h>
#include <module.h>
#include <gui/gui.h>
#include <gui/style.h>
#include <signal_path/signal_path.h>
#include <config.h>
#include <dsp/chain.h>
#include <dsp/types.h>
#include <dsp/noise_reduction/noise_blanker.h>
#include <dsp/noise_reduction/fm_if.h>
#include <dsp/noise_reduction/squelch.h>
#include <dsp/noise_reduction/vowel_squelch.h>
#include <dsp/multirate/rational_resampler.h>
#include <dsp/filter/deephasis.h>
#include <core.h>
#include <stdint.h>
#include <utils/optionlist.h>
#include <http_debug_server.h>
#include <cmath>
#include <fftw3.h>
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <thread>
#include <ctime>
#include <cctype>
#include "radio_interface.h"
#include "demod.h"
#include "radio_module_interface.h"

extern ConfigManager radio_config;

#define CONCAT(a, b) ((std::string(a) + b).c_str())

extern std::map<DeemphasisMode, double> deempTaus;

extern std::map<IFNRPreset, double> ifnrTaps;


class RadioModule : public ModuleManager::Instance, public RadioModuleInterface  {
public:


    RadioModule(std::string name) : RadioModuleInterface() {
        this->name = name;

        // Initialize option lists
        deempModes.define("None", DEEMP_MODE_NONE);
        deempModes.define("22us", DEEMP_MODE_22US);
        deempModes.define("50us", DEEMP_MODE_50US);
        deempModes.define("75us", DEEMP_MODE_75US);

        ifnrPresets.define("NOAA APT", IFNR_PRESET_NOAA_APT);
        ifnrPresets.define("Voice", IFNR_PRESET_VOICE);
        ifnrPresets.define("Narrow Band", IFNR_PRESET_NARROW_BAND);

        // Initialize the radio_config if it doesn't exist
        bool created = false;
        radio_config.acquire();
        if (!radio_config.conf.contains(name)) {
            radio_config.conf[name]["selectedDemodId"] = 1;
            created = true;
        }
        selectedDemodID = radio_config.conf[name]["selectedDemodId"];
        radio_config.release(created);

        // Initialize the VFO
        vfo = sigpath::vfoManager.createVFO(name, ImGui::WaterfallVFO::REF_CENTER, 0, 200000, 200000, 50000, 200000, false);
        onUserChangedBandwidthHandler.handler = vfoUserChangedBandwidthHandler;
        onUserChangedBandwidthHandler.ctx = this;
        vfo->wtfVFO->onUserChangedBandwidth.bindHandler(&onUserChangedBandwidthHandler);

        onUserChangedDemodulatorHandler.handler = vfoUserChangedDemodulatorHandler;
        onUserChangedDemodulatorHandler.ctx = this;
        vfo->wtfVFO->onUserChangedDemodulator.bindHandler(&onUserChangedDemodulatorHandler);

        // Initialize IF DSP chain
        ifChainOutputChanged.ctx = this;
        ifChainOutputChanged.handler = ifChainOutputChangeHandler;
        
        // Insert spectrum capture splitter before IF chain
        ifSplitter.init(vfo->output);
        ifSplitter.bindStream(&ifChainInputStream);
        ifSplitter.setHook([this](dsp::complex_t* data, int count) {
            std::lock_guard<std::mutex> lock(spectrumMtx);
            int toCopy = (std::min)(count, SPECTRUM_BUF_SIZE);
            if (spectrumBufPos + toCopy > SPECTRUM_BUF_SIZE) {
                int first = SPECTRUM_BUF_SIZE - spectrumBufPos;
                memcpy(&spectrumBuf[spectrumBufPos], data, first * sizeof(dsp::complex_t));
                memcpy(spectrumBuf, &data[first], (toCopy - first) * sizeof(dsp::complex_t));
            } else {
                memcpy(&spectrumBuf[spectrumBufPos], data, toCopy * sizeof(dsp::complex_t));
            }
            spectrumBufPos = (spectrumBufPos + toCopy) % SPECTRUM_BUF_SIZE;
        });
        ifChain.init(&ifChainInputStream);

        nb.init(NULL, 500.0 / 24000.0, 10.0);
        fmnr.init(NULL, 32);
        squelch.init(NULL, MIN_SQUELCH);

        ifChain.addBlock(&nb, false);
        ifChain.addBlock(&squelch, false);
        ifChain.addBlock(&fmnr, false);

        // Initialize audio DSP chain
        afChain.init(&dummyAudioStream);

        resamp.init(NULL, 250000.0, 48000.0);
        deemp.init(NULL, 50e-6, 48000.0);
        vowelSquelch.init(NULL, 48000.0);
        vowelSquelch.setDecay(vowelSquelchDecay);
        vowelSquelch.setSensitivity(vowelSquelchSensitivity);

        afChain.addBlock(&resamp, true);
        afChain.addBlock(&deemp, false);
        afChain.addBlock(&vowelSquelch, false);

        // Initialize the sink
        srChangeHandler.ctx = this;
        srChangeHandler.handler = sampleRateChangeHandler;

        // multi-sinks setup
        afsplitter.init(afChain.out);
        afsplitter.origin = "RadioModule.afsplitter";
        streams.emplace_back(std::make_shared<SinkManager::Stream>());
        streamNames.emplace_back(name);
        afsplitter.bindStream(streams.back()->getInput());
        afsplitter.setHook([=](dsp::stereo_t *ptr, int len) {
            auto data = std::make_shared<std::vector<dsp::stereo_t>>(ptr, ptr + len);
            auto event = std::make_shared<SinkManager::StreamHook>(name, SinkManager::StreamHook::SOURCE_DEMOD_OUTPUT, 0, audioSampleRate, data, std::shared_ptr<std::vector<dsp::complex_t>>());
            sigpath::sinkManager.onStream.emit(event);
        });
        streams.back()->init(&srChangeHandler, audioSampleRate);
        sigpath::sinkManager.registerStream(name, streams.back().get());

        sigpath::sinkManager.onAddSubstream.bindHandler(&onAddSubstreamHandler);
        sigpath::sinkManager.onRemoveSubstream.bindHandler(&onRemoveSubstreamHandler);
        onAddSubstreamHandler.handler = &addSubstreamHandler;
        onAddSubstreamHandler.ctx = this;
        onRemoveSubstreamHandler.handler = &removeSubstreamHandler;
        onRemoveSubstreamHandler.ctx = this;

        // read radio_config for substreams
        for(int i=1; i<10; i++) {
            auto secondaryName = SinkManager::makeSecondaryStreamName(name, i);
            if (sigpath::sinkManager.configContains(secondaryName)) {
                addSecondaryStream(secondaryName);
            }
        }

        // Start IF chain
        ifSplitter.start();
        ifChain.start();

        // Start AF chain
        afChain.start();

        afsplitter.start();

        for (auto& s : streams) {
            s->start();
        }

        // Register the menu
        gui::menu.registerEntry(name, menuHandler, this, this);

        // for the e2e test: whether the squelch is passing audio, and what it sees
        const std::string vsPath = "/radio/" + name;
        httpdebug::procfs::registerEndpoint(vsPath + "/vowel_squelch_open", [this]() { return vowelSquelch.isOpen() ? "true" : "false"; },
                                            nullptr, httpdebug::procfs::Type::Bool);
        httpdebug::procfs::registerEndpoint(vsPath + "/vowel_squelch_score", [this]() { return std::to_string(vowelSquelch.lastScore()); },
                                            nullptr, httpdebug::procfs::Type::Float);
        httpdebug::procfs::registerEndpoint(vsPath + "/vowel_squelch_detection", [this]() { return vowelSquelch.detectedRecently() ? "true" : "false"; },
                                            nullptr, httpdebug::procfs::Type::Bool);
        httpdebug::procfs::registerEndpoint(vsPath + "/vowel_squelch_features", [this]() {
            char b[192];
            snprintf(b, sizeof b, "score=%.3f threshold=%.3f pitch=%.0f motion=%.2f snr=%.1f partials=%d span=%.0f detections=%d",
                     vowelSquelch.lastScore(), vowelSquelch.getThreshold(), vowelSquelch.lastPitchHz(),
                     vowelSquelch.lastPitchMotionHz(), vowelSquelch.lastMotionSnr(), vowelSquelch.lastPartials(),
                     vowelSquelch.lastSpanHz(), vowelSquelch.detectionCount());
            return std::string(b);
        }, nullptr, httpdebug::procfs::Type::String);

        // Register the module interface
        core::modComManager.registerInterface("radio", name, moduleInterfaceHandler, this);

        txHandler.ctx = this;
        txHandler.handler = [](bool txActive, void *ctx){
            auto _this = (RadioModule*)ctx;
            _this->selectedDemod->setFrozen(txActive);
        };
        sigpath::txState.bindHandler(&txHandler);
        startVowelDiagnosticsLog();
    }

    // Automation channel — invoked by debug HTTP server
    float getExtraMenuWidth() override {
        return selectedDemod ? selectedDemod->getExtraMenuWidth() : 0.0f;
    }

    std::string handleDebugCommand(const std::string& cmd, const std::string& args) override {
        if (cmd == "set_demod" || cmd == "set_demodulator") {
            // Try matching by name first (accept "FM", "NFM", "WFM", "AM", etc.)
            std::string modeName = args;
            for (auto& mode : radioModes) {
                if (mode.first == modeName) {
                    flog::info("Radio[{}]: selecting demod '{}' (ID={})", name, mode.first, mode.second);
                    selectDemodByID((DemodID)mode.second);
                    return "{\"status\": \"ok\", \"demod\": \"" + mode.first + "\", \"id\": " + std::to_string(mode.second) + "}";
                }
            }
            try {
                int id = std::stoi(args);
                flog::info("Radio[{}]: selecting demod by ID={}", name, id);
                selectDemodByID((DemodID)id);
                // Get the name back
                for (auto& mode : radioModes) {
                    if (mode.second == id) {
                        return "{\"status\": \"ok\", \"demod\": \"" + mode.first + "\", \"id\": " + args + "}";
                    }
                }
                return "{\"status\": \"ok\", \"id\": " + args + "}";
            } catch (...) {
                return "{\"error\": \"unknown demod '" + args + "'\"}";
            }
        }
        if (cmd == "get_demod") {
            // The extra width is what the selected mode asks the module column
            // for, which is the space the waterfall and oscilloscope give up.
            const std::string extra = ", \"extra_menu_width\": " + std::to_string(getExtraMenuWidth());
            for (auto& mode : radioModes) {
                if (mode.second == selectedDemodID) {
                    return "{\"demod\": \"" + mode.first + "\", \"id\": " + std::to_string(selectedDemodID) + extra + "}";
                }
            }
            return "{\"demod\": \"unknown\", \"id\": " + std::to_string(selectedDemodID) + extra + "}";
        }
        if (cmd == "get_vfo_bandwidth") {
            if (!vfo) {
                return "{\"error\": \"VFO not initialized\"}";
            }
            double wtfBw = vfo->wtfVFO->bandwidth;
            double lowerOffset = vfo->wtfVFO->lowerOffset;
            double upperOffset = vfo->wtfVFO->upperOffset;
            return "{\"vfo_bandwidth\": " + std::to_string(wtfBw) +
                   ", \"lower_offset\": " + std::to_string(lowerOffset) +
                   ", \"upper_offset\": " + std::to_string(upperOffset) +
                   ", \"module_bandwidth\": " + std::to_string(bandwidth) +
                   ", \"min_bandwidth\": " + std::to_string(minBandwidth) +
                   ", \"max_bandwidth\": " + std::to_string(maxBandwidth) + "}";
        }
        if (cmd == "list_demods") {
            std::string json = "{\"radio\": \"" + name + "\", \"demods\": [";
            bool first = true;
            for (auto& mode : radioModes) {
                if (!first) json += ", ";
                first = false;
                json += "{\"name\": \"" + mode.first + "\", \"id\": " + std::to_string(mode.second) + "}";
            }
            json += "]}";
            return json;
        }
        if (cmd == "set_freq") {
            try {
                double freq = std::stod(args);
                sigpath::sourceManager.tune(freq);
                return "{\"status\": \"ok\", \"frequency\": " + std::to_string(freq) + "}";
            } catch (...) {
                return "{\"error\": \"invalid frequency: '" + args + "'\"}";
            }
        }
        if (selectedDemod) {
            // Mode specific commands (e.g. the DAB station list and selection).
            std::string response = selectedDemod->handleDebugCommand(cmd, args);
            if (!response.empty()) { return response; }
        }
        if (cmd == "get_spectrum") {
            // Parse: bandwidth_hz,num_buckets (optional)
            int numBuckets = 256;
            try {
                auto commaPos = args.find(',');
                if (commaPos != std::string::npos) {
                    numBuckets = std::stoi(args.substr(commaPos + 1));
                }
            } catch (...) {}
            if (numBuckets < 8) numBuckets = 8;
            if (numBuckets > 2048) numBuckets = 2048;
            
            // Capture a snapshot of the spectrum buffer
            std::vector<dsp::complex_t> snap;
            {
                std::lock_guard<std::mutex> lock(spectrumMtx);
                snap.resize(SPECTRUM_BUF_SIZE);
                memcpy(snap.data(), spectrumBuf, SPECTRUM_BUF_SIZE * sizeof(dsp::complex_t));
            }
            
            // Compute FFT on the captured data
            int fftSize = SPECTRUM_BUF_SIZE;
            std::vector<float> window(fftSize);
            for (int i = 0; i < fftSize; i++) {
                window[i] = 0.5f * (1.0f - cosf(2.0f * M_PI * i / (fftSize - 1))); // Hann
            }
            
            // FFT via simple DFT for buckets (faster: average FFT bins into buckets)
            // Use FFTW if available, otherwise do a simple calculation
            // For bucket averaging: compute FFT, then average into buckets
            float* fftIn = (float*)fftwf_malloc(sizeof(fftwf_complex) * fftSize);
            fftwf_complex* fftOut = (fftwf_complex*)fftwf_malloc(sizeof(fftwf_complex) * fftSize);
            auto plan = fftwf_plan_dft_1d(fftSize, (fftwf_complex*)fftIn, fftOut, FFTW_FORWARD, FFTW_ESTIMATE);
            
            for (int i = 0; i < fftSize; i++) {
                fftIn[2*i] = snap[i].re * window[i];
                fftIn[2*i+1] = snap[i].im * window[i];
            }
            fftwf_execute(plan);
            
            // Power spectrum
            std::vector<float> power(fftSize);
            float maxPower = 1e-30f;
            for (int i = 0; i < fftSize; i++) {
                float re = fftOut[i][0];
                float im = fftOut[i][1];
                power[i] = re*re + im*im;
                if (power[i] > maxPower) maxPower = power[i];
            }
            
            // Average into buckets
            int binsPerBucket = fftSize / numBuckets;
            std::string json = "{\"spectrum\": [";
            for (int b = 0; b < numBuckets; b++) {
                float sum = 0;
                for (int j = 0; j < binsPerBucket; j++) {
                    sum += power[b * binsPerBucket + j];
                }
                float avg = sum / binsPerBucket;
                float db = 10.0f * log10f(avg / maxPower + 1e-10f);
                if (b > 0) json += ", ";
                json += std::to_string(db);
            }
            json += "], \"num_buckets\": " + std::to_string(numBuckets);
            json += ", \"fft_size\": " + std::to_string(fftSize);
            json += ", \"max_bin\": " + std::to_string(maxPower);
            json += "}";
            
            fftwf_destroy_plan(plan);
            fftwf_free(fftIn);
            fftwf_free(fftOut);
            
            return json;
        }
        return "{\"error\": \"unknown command: " + cmd + "\"}";
    }





    void *getInterface(const char *name) override {
        if (!strcmp(name,"RadioModule")) {
            return (RadioModule*)this;
        }
        if (!strcmp(name,"RadioModuleInterface")) {
            return (RadioModuleInterface*)this;
        }
        return nullptr;
    }

    std::shared_ptr<SinkManager::Stream> addSecondaryStream(std::string secondaryName = "") {
        if (secondaryName.empty()) {
            secondaryName = SinkManager::makeSecondaryStreamName(name, streams.size());
        }
        streams.emplace_back(std::make_shared<SinkManager::Stream>());
        afsplitter.bindStream(streams.back()->getInput());
        streams.back()->init(&srChangeHandler, (float)audioSampleRate);
        sigpath::sinkManager.registerStream(secondaryName, &*streams.back());
        streamNames.emplace_back(secondaryName);

        return streams.back();

    }




    ~RadioModule() {
        vowelLogStop.store(true);
        if (vowelLogThread.joinable()) { vowelLogThread.join(); }
        sigpath::txState.unbindHandler(&txHandler);
        core::modComManager.unregisterInterface(name);
        gui::menu.removeEntry(name);
        httpdebug::procfs::unregister("/radio/" + name + "/vowel_squelch_open");
        httpdebug::procfs::unregister("/radio/" + name + "/vowel_squelch_score");
        httpdebug::procfs::unregister("/radio/" + name + "/vowel_squelch_detection");
        httpdebug::procfs::unregister("/radio/" + name + "/vowel_squelch_features");
        afsplitter.stop();
        for(auto &s: streams) {
            s->stop();
        }
        if (enabled) {
            disable();
        }

        for(int i=0; i<streams.size(); i++) {
            sigpath::sinkManager.unregisterStream(SinkManager::makeSecondaryStreamName(name, i));
        }
        sigpath::sinkManager.onAddSubstream.unbindHandler(&onAddSubstreamHandler);
        sigpath::sinkManager.onRemoveSubstream.unbindHandler(&onRemoveSubstreamHandler);

    }

    static void addSubstreamHandler(std::string name, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        if (name == _this->name) {
            auto stream = _this->addSecondaryStream();
            if (_this->enabled) {
                stream->start();
            }
        }
    }

    static void removeSubstreamHandler(std::string name, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        auto pos = std::find(_this->streamNames.begin(), _this->streamNames.end(), name);
        if (pos == _this->streamNames.end() || pos == _this->streamNames.begin()) // disable first stream removal as well
            return;
        auto index = pos - _this->streamNames.begin();
        auto stream = _this->streams[index];
        // if (_this->enabled) {
        //     stream->stop();
        // }
        _this->afsplitter.unbindStream(stream->getInput());
        //        stream->init(&srChangeHandler, audioSampleRate);
        _this->streams.erase(_this->streams.begin()+index);
        _this->streamNames.erase(_this->streamNames.begin()+index);
        sigpath::sinkManager.unregisterStream(name);
        core::configManager.acquire();
        auto &streamz = core::configManager.conf["streams"];
        auto iter = streamz.find(name);
        if (iter != streamz.end()) {
            streamz.erase(iter);
        }
        core::configManager.release(true);
    }



    void postInit() override {
        // Select the demodulator
        if (enabled) {
            if (!selectDemodByID((DemodID) selectedDemodID)) {
                // can happen if module not loaded.
                selectedDemodID = 1;
                selectDemodByID((DemodID) selectedDemodID);
            }
        }


    }

    void enable() override {
        enabled = true;
        if (!vfo) {
            vfo = sigpath::vfoManager.createVFO(name, ImGui::WaterfallVFO::REF_CENTER, 0, 200000, 200000, 50000, 200000, false);
            vfo->wtfVFO->onUserChangedBandwidth.bindHandler(&onUserChangedBandwidthHandler);
            vfo->wtfVFO->onUserChangedDemodulator.bindHandler(&onUserChangedDemodulatorHandler);
        }
        if (!ifSplitter.hasInput()) {
            ifSplitter.init(vfo->output);
            ifSplitter.bindStream(&ifChainInputStream);
        } else {
            ifSplitter.setInput(vfo->output);
        }
        ifSplitter.start();
        ifChain.setInput(&ifChainInputStream, [=](dsp::stream<dsp::complex_t>* out){ ifChainOutputChangeHandler(out, this); });
        ifChain.start();
        selectDemodByID((DemodID)selectedDemodID);
        afChain.start();
    }

    void disable() override {
        enabled = false;
        ifChain.stop();
        ifSplitter.stop();
        if (selectedDemod) { selectedDemod->stop(); }
        afChain.stop();
        if (vfo) { sigpath::vfoManager.deleteVFO(vfo); }
        vfo = NULL;
    }

    bool isEnabled() override {
        return enabled;
    }

    dsp::chain<dsp::complex_t> *getIfChain() {
        return &ifChain;
    }

    std::string name;

    int getSelectedDemodId() override  {
        return selectedDemodID;
    }

    bool selectDemodByID(DemodID id) override {
        auto startTime = std::chrono::high_resolution_clock::now();
        demod::Demodulator* demod = instantiateDemod(id);
        if (!demod) {
            flog::error("Demodulator {0} not implemented", (int)id);
            return false;
        }
        selectedDemodID = id;
        selectDemod(demod);

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name]["selectedDemodId"] = id;
        radio_config.release(true);
        auto endTime = std::chrono::high_resolution_clock::now();
        flog::warn("Demod switch took {0} us", (int64_t)((std::chrono::duration_cast<std::chrono::microseconds>(endTime - startTime)).count()));
        return true;
    }

private:
    using VowelDiagnostics = dsp::noise_reduction::VowelSquelch::Diagnostics;

    static std::string vowelTimestamp(int64_t utcMs) {
        const time_t seconds = (time_t)(utcMs / 1000);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &seconds);
#else
        gmtime_r(&seconds, &utc);
#endif
        char date[32], text[48];
        std::strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", &utc);
        snprintf(text, sizeof text, "%s.%03dZ", date, (int)(utcMs % 1000));
        return text;
    }

    void startVowelDiagnosticsLog() {
        std::string safeName = name;
        for (char& c : safeName) { if (!std::isalnum((unsigned char)c) && c != '-') { c = '_'; } }
        const auto now = std::chrono::system_clock::now();
        const auto epochMs = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        const auto directory = std::filesystem::path(core::getRoot()) / "vowel_squelch_logs";
        vowelLogPath = (directory / (safeName + "_" + std::to_string(epochMs) + ".csv")).string();
        vowelLogThread = std::thread([this, directory]() {
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            std::ofstream file(vowelLogPath);
            if (error || !file) { vowelLogError.store(true); return; }
            file << "utc,utc_ms,sequence,hop,tuned_hz,demod_id,input_peak_dbfs,input_rms_dbfs,analysis_gain_db,sample_rate,analysis_rate,threshold,selected_band_hz,detected,gate_open,hold_left_s,last_detection_age_s,detections";
            for (const char* band : { "high", "low" }) {
                for (const char* field : { "score", "raw_score", "support", "reason", "peaks", "tracks", "complete", "partials", "span_hz", "pitch_hz", "motion_hz", "motion_snr", "lattice_error_hz", "motion_error_hz", "translation_error_hz", "roughness_hz", "contrast", "window_ms", "tracking_ms", "ssb_offset_hz", "first_harmonic", "last_harmonic" }) {
                    file << ',' << band << '_' << field;
                }
            }
            file << ",skipped_hops\n" << std::setprecision(9);
            uint64_t cursor = 0;
            auto lastFlush = std::chrono::steady_clock::now();
            auto drain = [&]() {
                const auto samples = vowelSquelch.diagnosticsSince(cursor);
                for (const auto& d : samples) {
                    const uint64_t skipped = d.sequence - cursor - 1;
                    file << vowelTimestamp(d.utcMs) << ',' << d.utcMs << ',' << d.sequence << ',' << d.hop << ',' << d.tunedHz << ',' << d.demodId << ','
                         << d.inputPeakDb << ',' << d.inputRmsDb << ',' << d.analysisGainDb << ',' << d.sampleRate << ','
                         << d.analysisRate << ',' << d.threshold << ',' << (d.selectedBand ? 70 : 150) << ',' << d.detected << ','
                         << d.open << ',' << d.holdLeft << ',' << d.detectionAge << ',' << d.detections;
                    for (const auto& b : d.bands) {
                        file << ',' << b.score << ',' << b.rawScore << ',' << b.support << ','
                             << dsp::noise_reduction::VowelSquelch::rejectionReason(b.stage) << ',' << b.peaks << ',' << b.tracks << ','
                             << b.complete << ',' << b.partials << ',' << b.span << ',' << b.pitch << ',' << b.motion << ',' << b.snr << ','
                             << b.latticeError << ',' << b.motionError << ',' << b.translationError << ',' << b.roughness << ',' << b.strength << ',' << b.windowMs << ',' << b.trackingMs << ',' << b.offsetHz << ',' << b.firstHarmonic << ',' << b.lastHarmonic;
                    }
                    file << ',' << skipped << '\n';
                    cursor = d.sequence;
                }
            };
            while (!vowelLogStop.load()) {
                drain();
                if (std::chrono::steady_clock::now() - lastFlush >= std::chrono::seconds(1)) {
                    file.flush();
                    if (!file) { vowelLogError.store(true); return; }
                    lastFlush = std::chrono::steady_clock::now();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            drain();
        });
    }

    void drawVowelDiagnostics() {
        ImGui::PushID(this);
        ImGui::TextUnformatted("VSQ diagnostics v3");
        ImGui::Checkbox("Details / charts", &vowelDiagnosticsWindow);
        ImGui::SameLine();
        ImGui::Checkbox("Freeze", &vowelDiagnosticsFrozen);
        if (!vowelDiagnosticsFrozen) {
            const auto fresh = vowelSquelch.diagnosticsSince(vowelUiSequence);
            for (const auto& d : fresh) {
                if (!vowelUiHistory.empty() && d.hop <= vowelUiHistory.back().hop) { vowelUiHistory.clear(); }
                vowelUiHistory.push_back(d);
                vowelUiSequence = d.sequence;
                if (vowelUiHistory.size() > 1000) { vowelUiHistory.pop_front(); }
            }
        }
        ImGui::Text("AF %s | IF squelch %s", (enabled && postProcEnabled) ? "active" : "BYPASSED", squelchEnabled ? "ON" : "off");
        if (vowelUiHistory.empty()) {
            ImGui::TextWrapped("Waiting for analysis audio (no hops yet).");
        }
        else {
            const auto& d = vowelUiHistory.back();
            const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            ImGui::TextUnformatted(vowelTimestamp(d.utcMs).c_str());
            ImGui::Text("#%llu hop %d | data age %.1fs", (unsigned long long)d.sequence, d.hop, (nowMs - d.utcMs) / 1000.0);
            ImGui::Text("Gate %s | hits %d | last %.2fs", d.open ? "OPEN" : "closed", d.detections, d.detectionAge);
            ImGui::Text("Score %.3f / %.3f", d.bands[d.selectedBand].score, d.threshold);
        }
        ImGui::TextWrapped("CSV: %s", std::filesystem::path(vowelLogPath).filename().string().c_str());
        if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", vowelLogPath.c_str()); }
        if (vowelLogError.load()) { ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.2f, 1.0f), "CSV WRITE FAILED"); }
        if (!vowelDiagnosticsWindow) { ImGui::PopID(); return; }
        ImGui::SetNextWindowSize(ImVec2(660.0f, 660.0f), ImGuiCond_FirstUseEver);
        const std::string title = "Vowel squelch diagnostics - " + name;
        if (!ImGui::Begin(title.c_str(), &vowelDiagnosticsWindow)) { ImGui::End(); ImGui::PopID(); return; }
        ImGui::TextUnformatted("VSQ diagnostics v3 - 3 analysis paths");
        ImGui::Checkbox("Freeze display (CSV keeps recording)", &vowelDiagnosticsFrozen);
        if (!vowelUiHistory.empty()) {
            const auto& d = vowelUiHistory.back();
            ImGui::Text("%s  #%llu  hop %d", vowelTimestamp(d.utcMs).c_str(), (unsigned long long)d.sequence, d.hop);
            ImGui::Text("Gate %s | hits %d | last %.2fs | hold %.2fs | buffer %.2fs", d.open ? "OPEN" : "closed", d.detections, d.detectionAge, d.holdLeft, vowelSquelch.kPrerollSec);
            ImGui::Text("Input rms %.1f peak %.1f dBFS", d.inputRmsDb, d.inputPeakDb);
            ImGui::Text("Analysis gain %+.1f dB", d.analysisGainDb);
            ImGui::Text("Rate %.0f -> %.0f Hz", d.sampleRate, d.analysisRate);
            ImGui::Text("Tuned %.0f Hz | demod %d", d.tunedHz, d.demodId);
            ImGui::Text("Threshold %.3f | errors -1 = unavailable", d.threshold);
            ImGui::Columns(2, "vsq_bands", false);
            for (int i = 0; i < 2; i++) {
                const auto& b = d.bands[i];
                ImGui::Separator();
                ImGui::Text("%d Hz band: %.3f (raw %.3f)", i ? 70 : 150, b.score, b.rawScore);
                ImGui::Text("Window %d / tracking %d ms", b.windowMs, b.trackingMs);
                ImGui::TextWrapped("%s", dsp::noise_reduction::VowelSquelch::rejectionReason(b.stage));
                ImGui::Text("Peaks %d tracks %d ready %d", b.peaks, b.tracks, b.complete);
                ImGui::Text("Comb %d span %.0f F0 %.1f Hz", b.partials, b.span, b.pitch);
                ImGui::Text("Harmonics %d..%d offset %+.0f Hz", b.firstHarmonic, b.lastHarmonic, b.offsetHz);
                ImGui::Text("Motion %.2f Hz SNR %.2f", b.motion, b.snr);
                ImGui::Text("Fit %.2f move %.2f drift %.2f", b.latticeError, b.motionError, b.translationError);
                ImGui::Text("Rough %.2f contrast %.2f", b.roughness, b.strength);
                ImGui::Text("Prior score support %.3f", b.support);
                ImGui::NextColumn();
            }
            ImGui::Columns(1);
            ImGui::Separator();
            std::vector<float> scores, gates;
            float peakRatio = 0.0f;
            int hits = 0;
            for (const auto& item : vowelUiHistory) {
                const float ratio = (float)((std::max)(item.bands[0].score, item.bands[1].score) / item.threshold);
                scores.push_back(ratio);
                gates.push_back(item.open ? 1.0f : 0.0f);
                peakRatio = (std::max)(peakRatio, ratio);
                hits += item.detected;
            }
            ImGui::Text("History %.2fs | %d hits", (vowelUiHistory.size() - 1) * vowelSquelch.kHopSec, hits);
            ImGui::Text("Peak score/threshold %.2f", peakRatio);
            const float plotWidth = ImGui::GetContentRegionAvail().x;
            const ImVec2 size(plotWidth, ImGui::GetTextLineHeight() * 4.0f);
            ImGui::PlotLines("##vsq_score", scores.data(), (int)scores.size(), 0, "Score / threshold (1 = opens)", 0.0f, 3.0f, size);
            // Draw the trigger threshold on the same fixed scale as the score trace.
            const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
            const ImVec2 pad = ImGui::GetStyle().FramePadding;
            const float y = hi.y - pad.y - (hi.y - lo.y - 2.0f * pad.y) / 3.0f;
            ImGui::GetWindowDrawList()->AddLine(ImVec2(lo.x + pad.x, y), ImVec2(hi.x - pad.x, y), IM_COL32(240, 160, 50, 180));
            ImGui::PlotLines("##vsq_gate", gates.data(), (int)gates.size(), 0, "Gate open (includes hold)", -0.1f, 1.1f, ImVec2(plotWidth, ImGui::GetTextLineHeight() * 2.5f));
        }
        ImGui::TextWrapped("CSV: %s", vowelLogPath.c_str());
        if (vowelLogError.load()) { ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.2f, 1.0f), "CSV WRITE FAILED"); }
        ImGui::End();
        ImGui::PopID();
    }

    static void menuHandler(void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        if (_this->vfo) { _this->vowelSquelch.setDiagnosticTuning(gui::waterfall.getCenterFrequency() + _this->vfo->getOffset(), _this->selectedDemodID); }

        if (!_this->enabled) { style::beginDisabled(); }

        float menuWidth = ImGui::GetContentRegionAvail().x;
        ImGui::BeginGroup();

        // Dynamically render radio buttons from radioModes vector
        // Layout: 4 per row, order by id ascending (row-by-row)
        int numModes = (int)_this->radioModes.size();
        int numCols = 4;

        // Sort modes by id for consistent display order
        std::vector<std::pair<std::string, int>> sortedModes = _this->radioModes;
        std::sort(sortedModes.begin(), sortedModes.end(),
                  [](const auto& a, const auto& b) { return a.second < b.second; });

        std::string columnsId = "RadioModeColumns##_" + _this->name;
        ImGui::Columns(numCols, columnsId.c_str(), false);

        for (int i = 0; i < numModes; i++) {
            const auto& mode = sortedModes[i];
            int modeId = mode.second;
            std::string label = mode.first + "##_radio_mode_" + _this->name + "_" + std::to_string(modeId);
            if (ImGui::RadioButton(label.c_str(), _this->selectedDemodID == modeId) && _this->selectedDemodID != modeId) {
                _this->selectDemodByID((DemodID)modeId);
            }
            if (i < numModes - 1) {
                ImGui::NextColumn();
            }
        }

        ImGui::Columns(1);

        ImGui::EndGroup();

        if (!_this->bandwidthLocked) {
            ImGui::LeftLabel("Bandwidth");
            const ImVec2 width = ImGui::CalcTextSize("123456    +    -    ");
            ImGui::SetNextItemWidth(width.x);
            if (ImGui::InputFloat(("##_radio_bw_" + _this->name).c_str(), &_this->bandwidth, 1, 100, "%.0f")) {
                _this->bandwidth = std::clamp<float>(_this->bandwidth, _this->minBandwidth, _this->maxBandwidth);
                _this->setBandwidth(_this->bandwidth);
            }
            int limit = 12000;
            switch(_this->selectedDemodID) {        // convenience to fully utilize slider, edit with above field for outside values
            case RADIO_DEMOD_LSB:
            case RADIO_DEMOD_USB:
                limit = 3500;
                break;
            case RADIO_DEMOD_CW:
                limit = 1000;
                break;
            case RADIO_DEMOD_NFM:
                limit = 15000;
                break;
            case RADIO_DEMOD_WFM:
                limit = 200000;
                break;                
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
            if (ImGui::SliderFloat(("##_radio_bw_slider_" + _this->name).c_str(), &_this->bandwidth, 50, limit, "")) {
                _this->bandwidth = std::clamp<float>(_this->bandwidth, _this->minBandwidth, _this->maxBandwidth);
                _this->setBandwidth(_this->bandwidth);
            }
        }

        // VFO snap interval
        ImGui::LeftLabel("Snap Interval");
        ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
        if (ImGui::InputInt(("##_radio_snap_" + _this->name).c_str(), &_this->snapInterval, 1, 100)) {
            if (_this->snapInterval < 1) { _this->snapInterval = 1; }
            _this->vfo->setSnapInterval(_this->snapInterval);
            radio_config.acquire();
            radio_config.conf[_this->name][_this->selectedDemod->getName()]["snapInterval"] = _this->snapInterval;
            radio_config.release(true);
        }

        // Deemphasis mode
        if (_this->deempAllowed) {
            ImGui::LeftLabel("De-emphasis");
            ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
            if (ImGui::Combo(("##_radio_wfm_deemp_" + _this->name).c_str(), &_this->deempId, _this->deempModes.txt)) {
                _this->setDeemphasisMode(_this->deempModes[_this->deempId]);
            }
        }

        // Noise blanker
        if (_this->nbAllowed) {
            if (ImGui::Checkbox(("Noise blanker (W.I.P.)##_radio_nb_ena_" + _this->name).c_str(), &_this->nbEnabled)) {
                _this->setNBEnabled(_this->nbEnabled);
            }
            if (!_this->nbEnabled && _this->enabled) { style::beginDisabled(); }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
            if (ImGui::SliderFloat(("##_radio_nb_lvl_" + _this->name).c_str(), &_this->nbLevel, _this->MIN_NB, _this->MAX_NB, "%.3fdB")) {
                _this->setNBLevel(_this->nbLevel);
            }
            if (!_this->nbEnabled && _this->enabled) { style::endDisabled(); }
        }
        

        // Squelch
        if (ImGui::Checkbox(("Squelch##_radio_sqelch_ena_" + _this->name).c_str(), &_this->squelchEnabled)) {
            _this->setSquelchEnabled(_this->squelchEnabled);
        }
        if (!_this->squelchEnabled && _this->enabled) { style::beginDisabled(); }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
        if (ImGui::SliderFloat(("##_radio_sqelch_lvl_" + _this->name).c_str(), &_this->squelchLevel, _this->MIN_SQUELCH, _this->MAX_SQUELCH, "%.3fdB")) {
            _this->setSquelchLevel(_this->squelchLevel);
        }
        if (!_this->squelchEnabled && _this->enabled) { style::endDisabled(); }

        // Vowel squelch: opens on the harmonics of a voice, not on noise or a carrier
        if (ImGui::Checkbox(("Vowel Squelch##_radio_vsqelch_ena_" + _this->name).c_str(), &_this->vowelSquelchEnabled)) {
            _this->setVowelSquelchEnabled(_this->vowelSquelchEnabled);
        }
        // The lamp shows recent input detections; the separate gate status below includes the hold time.
        {
            const bool lit = _this->vowelSquelchEnabled && _this->vowelSquelch.detectedRecently(120.0);
            ImGui::SameLine();
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const float r = ImGui::GetTextLineHeight() * 0.32f;
            const ImVec2 centre(p0.x + 10.0f, p0.y + ImGui::GetTextLineHeight() * 0.5f);
            ImGui::Dummy(ImVec2(24.0f, ImGui::GetTextLineHeight()));
            ImGui::GetWindowDrawList()->AddCircleFilled(centre, r, lit ? IM_COL32(60, 235, 120, 255) : IM_COL32(70, 78, 90, 255));
            if (lit) {
                ImGui::GetWindowDrawList()->AddCircleFilled(centre, r * 2.0f, IM_COL32(60, 235, 120, 70));
            }
        }
        if (!_this->vowelSquelchEnabled && _this->enabled) { style::beginDisabled(); }

        ImGui::Text("Decay");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
        if (ImGui::SliderFloat(("##_radio_vsqelch_decay_" + _this->name).c_str(), &_this->vowelSquelchDecay, _this->MIN_VOWEL_DECAY, _this->MAX_VOWEL_DECAY, "%.2f s")) {
            _this->setVowelSquelchDecay(_this->vowelSquelchDecay);
        }

        ImGui::Text("Sensitivity");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
        if (ImGui::SliderFloat(("##_radio_vsqelch_sens_" + _this->name).c_str(), &_this->vowelSquelchSensitivity, 0.0f, 1.0f, "%.2f")) {
            _this->setVowelSquelchSensitivity(_this->vowelSquelchSensitivity);
        }

        if (!_this->vowelSquelchEnabled && _this->enabled) { style::endDisabled(); }
        if (_this->vowelSquelchEnabled) { _this->drawVowelDiagnostics(); }

        // FM IF Noise Reduction
        if (_this->FMIFNRAllowed) {
            if (ImGui::Checkbox(("IF Noise Reduction##_radio_fmifnr_ena_" + _this->name).c_str(), &_this->FMIFNREnabled)) {
                _this->setFMIFNREnabled(_this->FMIFNREnabled);
            }
            if (_this->selectedDemodID == RADIO_DEMOD_NFM) {
                if (!_this->FMIFNREnabled && _this->enabled) { style::beginDisabled(); }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
                if (ImGui::Combo(("##_radio_fmifnr_ena_" + _this->name).c_str(), &_this->fmIFPresetId, _this->ifnrPresets.txt)) {
                    _this->setIFNRPreset(_this->ifnrPresets[_this->fmIFPresetId]);
                }
                if (!_this->FMIFNREnabled && _this->enabled) { style::endDisabled(); }
            }
        }

        // Demodulator specific menu
        if (_this->selectedDemod) {
            _this->selectedDemod->showMenu();
        }

        if (!_this->enabled) { style::endDisabled(); }
    }

    demod::Demodulator* instantiateDemod(DemodID id) {
        demod::Demodulator* demod = NULL;
        switch (id) {
            case DemodID::RADIO_DEMOD_NFM:  demod = new demod::NFM(); break;
            case DemodID::RADIO_DEMOD_WFM:  demod = new demod::WFM(); break;
            case DemodID::RADIO_DEMOD_AM:   demod = new demod::AM(); break;
            case DemodID::RADIO_DEMOD_DSB:  demod = new demod::DSB(); break;
            case DemodID::RADIO_DEMOD_USB:  demod = new demod::USB(); break;
            case DemodID::RADIO_DEMOD_CW:   demod = new demod::CW(); break;
            case DemodID::RADIO_DEMOD_LSB:  demod = new demod::LSB(); break;
            case DemodID::RADIO_DEMOD_RAW:  demod = new demod::RAW(); break;
            default:                        demod = NULL; break;
        }
        if (!demod) {
            for (int i = 0; i < demodulatorProviders.size(); i++) {
                demod = demodulatorProviders[i](id);
                if (demod) { break; }
            }
        }
        if (!demod) { return NULL; }

        // Default radio_config
        double bw = demod->getDefaultBandwidth();
        radio_config.acquire();
        if (!radio_config.conf[name].contains(demod->getName())) {
            radio_config.conf[name][demod->getName()]["bandwidth"] = bw;
            radio_config.conf[name][demod->getName()]["snapInterval"] = demod->getDefaultSnapInterval();
            radio_config.conf[name][demod->getName()]["squelchLevel"] = MIN_SQUELCH;
            radio_config.conf[name][demod->getName()]["squelchEnabled"] = false;
            radio_config.release(true);
        }
        else {
            radio_config.release();
        }
        bw = std::clamp<double>(bw, demod->getMinBandwidth(), demod->getMaxBandwidth());

        // Initialize
        demod->init(name, &radio_config, ifChain.out, bw, streams.front()->getSampleRate());

        return demod;
    }

    void selectDemod(demod::Demodulator* demod) {
        // Stop currently selected demodulator and select new
        afChain.setInput(&dummyAudioStream, [=](dsp::stream<dsp::stereo_t>* out){ afsplitter.setInput(out); });
        if (selectedDemod) {
            selectedDemod->stop();
            delete selectedDemod;
        }
        selectedDemod = demod;

        // Give the demodulator the most recent audio SR
        selectedDemod->AFSampRateChanged(audioSampleRate);

        // Set the demodulator's input
        selectedDemod->setInput(ifChain.out);

        // Set AF chain's input
        afChain.setInput(selectedDemod->getOutput(), [=](dsp::stream<dsp::stereo_t>* out){ afsplitter.setInput(out); });

        // Load radio_config
        bandwidth = selectedDemod->getDefaultBandwidth();
        minBandwidth = selectedDemod->getMinBandwidth();
        maxBandwidth = selectedDemod->getMaxBandwidth();
        bandwidthLocked = selectedDemod->getBandwidthLocked();
        snapInterval = selectedDemod->getDefaultSnapInterval();
        squelchLevel = MIN_SQUELCH;
        vowelSquelchEnabled = false;
        vowelSquelchDecay = 1.0f;
        vowelSquelchSensitivity = 0.6f;
        deempAllowed = selectedDemod->getDeempAllowed();
        deempId = deempModes.valueId((DeemphasisMode)selectedDemod->getDefaultDeemphasisMode());
        squelchEnabled = false;
        postProcEnabled = selectedDemod->getPostProcEnabled();
        FMIFNRAllowed = selectedDemod->getFMIFNRAllowed();
        FMIFNREnabled = false;
        fmIFPresetId = ifnrPresets.valueId(IFNR_PRESET_VOICE);
        nbAllowed = selectedDemod->getNBAllowed();
        nbEnabled = false;
        nbLevel = 0.0f;
        double ifSamplerate = selectedDemod->getIFSampleRate();
        radio_config.acquire();
        if (radio_config.conf[name][selectedDemod->getName()].contains("bandwidth")) {
            bandwidth = radio_config.conf[name][selectedDemod->getName()]["bandwidth"];
            bandwidth = std::clamp<double>(bandwidth, minBandwidth, maxBandwidth);
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("snapInterval")) {
            snapInterval = radio_config.conf[name][selectedDemod->getName()]["snapInterval"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("squelchLevel")) {
            squelchLevel = radio_config.conf[name][selectedDemod->getName()]["squelchLevel"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("squelchEnabled")) {
            squelchEnabled = radio_config.conf[name][selectedDemod->getName()]["squelchEnabled"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("vowelSquelchEnabled")) {
            vowelSquelchEnabled = radio_config.conf[name][selectedDemod->getName()]["vowelSquelchEnabled"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("vowelSquelchDecay")) {
            vowelSquelchDecay = radio_config.conf[name][selectedDemod->getName()]["vowelSquelchDecay"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("vowelSquelchSensitivity")) {
            vowelSquelchSensitivity = radio_config.conf[name][selectedDemod->getName()]["vowelSquelchSensitivity"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("deempMode")) {
            if (!radio_config.conf[name][selectedDemod->getName()]["deempMode"].is_string()) {
                radio_config.conf[name][selectedDemod->getName()]["deempMode"] = deempModes.key(deempId);
            }

            std::string deempOpt = radio_config.conf[name][selectedDemod->getName()]["deempMode"];
            if (deempModes.keyExists(deempOpt)) {
                deempId = deempModes.keyId(deempOpt);
            }
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("FMIFNREnabled")) {
            FMIFNREnabled = radio_config.conf[name][selectedDemod->getName()]["FMIFNREnabled"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("fmifnrPreset")) {
            std::string presetOpt = radio_config.conf[name][selectedDemod->getName()]["fmifnrPreset"];
            if (ifnrPresets.keyExists(presetOpt)) {
                fmIFPresetId = ifnrPresets.keyId(presetOpt);
            }
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("noiseBlankerEnabled")) {
            nbEnabled = radio_config.conf[name][selectedDemod->getName()]["noiseBlankerEnabled"];
        }
        if (radio_config.conf[name][selectedDemod->getName()].contains("noiseBlankerLevel")) {
            nbLevel = radio_config.conf[name][selectedDemod->getName()]["noiseBlankerLevel"];
        }
        radio_config.release();

        // Configure VFO
        if (vfo) {
            vfo->setBandwidthLimits(minBandwidth, maxBandwidth, selectedDemod->getBandwidthLocked());
            vfo->setReference(selectedDemod->getVFOReference());
            vfo->setSnapInterval(snapInterval);
            vfo->setSampleRate(ifSamplerate, bandwidth);
        }

        // Configure bandwidth
        setBandwidth(bandwidth);

        // Configure noise blanker
        nb.setRate(500.0 / ifSamplerate);
        setNBLevel(nbLevel);
        setNBEnabled(nbAllowed && nbEnabled);

        // Configure FM IF Noise Reduction
        setIFNRPreset((selectedDemodID == RADIO_DEMOD_NFM) ? ifnrPresets[fmIFPresetId] : IFNR_PRESET_BROADCAST);
        setFMIFNREnabled(FMIFNRAllowed ? FMIFNREnabled : false);

        // Configure squelch
        setSquelchLevel(squelchLevel);
        setSquelchEnabled(squelchEnabled);

        // Configure vowel squelch (the block itself is put in the chain at the end, once it is configured)
        vowelSquelch.setDecay(vowelSquelchDecay);
        vowelSquelch.setSensitivity(vowelSquelchSensitivity);

        // Configure AF chain
        if (postProcEnabled) {
            // Configure resampler
            afChain.stop();
            resamp.setInSamplerate(selectedDemod->getAFSampleRate());
            setAudioSampleRate(audioSampleRate);
            afChain.enableBlock(&resamp, [=](dsp::stream<dsp::stereo_t>* out){ afsplitter.setInput(out); });

            // Configure deemphasis
            setDeemphasisMode(deempModes[deempId]);
        }
        else {
            // Disable everything if post processing is disabled
            afChain.disableAllBlocks([=](dsp::stream<dsp::stereo_t>* out){ afsplitter.setInput(out); });
        }

        // the vowel squelch sits last in the audio chain: enable it now that the chain is configured
        applyVowelSquelch();

        // Start new demodulator
        selectedDemod->start();
    }

    void applyVowelSquelch() {
        if (!selectedDemod) { return; }
        afChain.setBlockEnabled(&vowelSquelch, (vowelSquelchEnabled && postProcEnabled),
                               [=](dsp::stream<dsp::stereo_t>* out){ afsplitter.setInput(out); });
    }


    void setBandwidth(double bw) {
        bw = std::clamp<double>(bw, minBandwidth, maxBandwidth);
        bandwidth = bw;
        if (!selectedDemod) { return; }
        vfo->setBandwidth(bandwidth);
        selectedDemod->setBandwidth(bandwidth);

        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["bandwidth"] = bandwidth;
        radio_config.release(true);
    }

    void setAudioSampleRate(double sr) {
        audioSampleRate = sr;
        if (!selectedDemod) { return; }
        selectedDemod->AFSampRateChanged(audioSampleRate);
        if (!postProcEnabled && vfo) {
            // If postproc is disabled, IF SR = AF SR
            minBandwidth = selectedDemod->getMinBandwidth();
            maxBandwidth = selectedDemod->getMaxBandwidth();
            bandwidth = selectedDemod->getIFSampleRate();
            vfo->setBandwidthLimits(minBandwidth, maxBandwidth, selectedDemod->getBandwidthLocked());
            vfo->setSampleRate(selectedDemod->getIFSampleRate(), bandwidth);
            return;
        }

        afChain.stop();

        // Configure resampler
        resamp.setOutSamplerate(audioSampleRate);

        // Configure deemphasis sample rate
        deemp.setSamplerate(audioSampleRate);

        afChain.start();
    }

    void setNBEnabled(bool enable) {
        nbEnabled = enable;
        if (!selectedDemod) { return; }
        ifChain.setBlockEnabled(&nb, nbEnabled, [=](dsp::stream<dsp::complex_t>* out){ selectedDemod->setInput(out); });

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["noiseBlankerEnabled"] = nbEnabled;
        radio_config.release(true);
    }

    void setNBLevel(float level) {
        nbLevel = std::clamp<float>(level, MIN_NB, MAX_NB);
        nb.setLevel(nbLevel);

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["noiseBlankerLevel"] = nbLevel;
        radio_config.release(true);
    }

    void setSquelchEnabled(bool enable) {
        squelchEnabled = enable;
        if (!selectedDemod) { return; }
        ifChain.setBlockEnabled(&squelch, squelchEnabled, [=](dsp::stream<dsp::complex_t>* out){ selectedDemod->setInput(out); });

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["squelchEnabled"] = squelchEnabled;
        radio_config.release(true);
    }

    void setSquelchLevel(float level) {
        squelchLevel = std::clamp<float>(level, MIN_SQUELCH, MAX_SQUELCH);
        squelch.setLevel(squelchLevel);

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["squelchLevel"] = squelchLevel;
        radio_config.release(true);
    }

    void setVowelSquelchEnabled(bool enable) {
        vowelSquelchEnabled = enable;
        if (!selectedDemod) { return; }
        applyVowelSquelch();

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["vowelSquelchEnabled"] = vowelSquelchEnabled;
        radio_config.release(true);
    }

    void setVowelSquelchDecay(float seconds) {
        vowelSquelchDecay = std::clamp<float>(seconds, (float)MIN_VOWEL_DECAY, (float)MAX_VOWEL_DECAY);
        vowelSquelch.setDecay(vowelSquelchDecay);

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["vowelSquelchDecay"] = vowelSquelchDecay;
        radio_config.release(true);
    }

    void setVowelSquelchSensitivity(float sensitivity) {
        vowelSquelchSensitivity = std::clamp<float>(sensitivity, 0.0f, 1.0f);
        vowelSquelch.setSensitivity(vowelSquelchSensitivity);

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["vowelSquelchSensitivity"] = vowelSquelchSensitivity;
        radio_config.release(true);
    }

    void setFMIFNREnabled(bool enabled) {
        FMIFNREnabled = enabled;
        if (!selectedDemod) { return; }
        ifChain.setBlockEnabled(&fmnr, FMIFNREnabled, [=](dsp::stream<dsp::complex_t>* out){ selectedDemod->setInput(out); });

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["FMIFNREnabled"] = FMIFNREnabled;
        radio_config.release(true);
    }

    void setDeemphasisMode(DeemphasisMode mode) {
        deempId = deempModes.valueId(mode);
        if (!postProcEnabled || !selectedDemod) { return; }
        bool deempEnabled = (mode != DEEMP_MODE_NONE);
        if (deempEnabled) { deemp.setTau(deempTaus[mode]); }
        afChain.setBlockEnabled(&deemp, deempEnabled, [=](dsp::stream<dsp::stereo_t>* out){ afsplitter.setInput(out); });
        applyVowelSquelch();

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["deempMode"] = deempModes.key(deempId);
        radio_config.release(true);
    }

    void setIFNRPreset(IFNRPreset preset) {
        // Don't save if in broadcast mode
        if (preset == IFNR_PRESET_BROADCAST) {
            if (!selectedDemod) { return; }
            fmnr.setBins(ifnrTaps[preset]);
            return;
        }

        fmIFPresetId = ifnrPresets.valueId(preset);
        if (!selectedDemod) { return; }
        fmnr.setBins(ifnrTaps[preset]);

        // Save radio_config
        radio_config.acquire();
        radio_config.conf[name][selectedDemod->getName()]["fmifnrPreset"] = ifnrPresets.key(fmIFPresetId);
        radio_config.release(true);
    }



    static void vfoUserChangedBandwidthHandler(double newBw, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        _this->setBandwidth(newBw);
    }

    static void vfoUserChangedDemodulatorHandler(int newDemodulator, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        if (_this->selectedDemodID != (DemodID)newDemodulator) {
            _this->selectDemodByID((DemodID)newDemodulator);
        }
    }

    static void sampleRateChangeHandler(float sampleRate, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        _this->setAudioSampleRate(sampleRate);
    }

    static void ifChainOutputChangeHandler(dsp::stream<dsp::complex_t>* output, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        if (!_this->selectedDemod) { return; }
        _this->selectedDemod->setInput(output);
    }

    static void moduleInterfaceHandler(int code, void* in, void* out, void* ctx) {
        RadioModule* _this = (RadioModule*)ctx;
        if(in) {
            switch(code) {
                case RADIO_IFACE_CMD_ADD_TO_IFCHAIN:
                    _this->ifChain.addBlock((dsp::Processor<dsp::complex_t, dsp::complex_t> *)in, false);
                    return;
                case RADIO_IFACE_CMD_ADD_TO_AFCHAIN:
                    _this->afChain.addBlock((dsp::Processor<dsp::stereo_t, dsp::stereo_t> *)in, false);
                    return;
                case RADIO_IFACE_CMD_REMOVE_FROM_IFCHAIN:
                    _this->ifChain.removeBlock((dsp::Processor<dsp::complex_t, dsp::complex_t> *)in, [=](dsp::stream<dsp::complex_t>* out){ _this->selectedDemod->setInput(out); });
                    return;
                case RADIO_IFACE_CMD_REMOVE_FROM_AFCHAIN:
                    _this->afChain.removeBlock((dsp::Processor<dsp::stereo_t, dsp::stereo_t> *)in, [=](dsp::stream<dsp::stereo_t>* out){ _this->afsplitter.setInput(out); });
                    return;
                case RADIO_IFACE_CMD_ENABLE_IN_IFCHAIN:
                    _this->ifChain.setBlockEnabled((dsp::Processor<dsp::complex_t, dsp::complex_t> *)in, true, [=](dsp::stream<dsp::complex_t>* out){ _this->selectedDemod->setInput(out); });
                    return;
                case RADIO_IFACE_CMD_ENABLE_IN_AFCHAIN:
                    _this->afChain.setBlockEnabled((dsp::Processor<dsp::stereo_t, dsp::stereo_t> *)in, true, [=](dsp::stream<dsp::stereo_t>* out){ _this->afsplitter.setInput(out); });
                    return;
                case RADIO_IFACE_CMD_DISABLE_IN_IFCHAIN:
                    _this->ifChain.setBlockEnabled((dsp::Processor<dsp::complex_t, dsp::complex_t> *)in, false, [=](dsp::stream<dsp::complex_t>* out){ _this->selectedDemod->setInput(out); });
                    return;
                case RADIO_IFACE_CMD_DISABLE_IN_AFCHAIN:
                    _this->afChain.setBlockEnabled((dsp::Processor<dsp::stereo_t, dsp::stereo_t> *)in, false, [=](dsp::stream<dsp::stereo_t>* out){ _this->afsplitter.setInput(out); });
                    return;
            }
        }

        // If no demod is selected, reject the command
        if (!_this->selectedDemod) { return; }

        // Execute commands
        if (code == RADIO_IFACE_CMD_GET_MODE && out) {
            int* _out = (int*)out;
            *_out = _this->selectedDemodID;
        }
        else if (code == RADIO_IFACE_CMD_SET_MODE && in && _this->enabled) {
            int* _in = (int*)in;
            _this->selectDemodByID((DemodID)*_in);
        }
        else if (code == RADIO_IFACE_CMD_GET_BANDWIDTH && out) {
            float* _out = (float*)out;
            *_out = _this->bandwidth;
        }
        else if (code == RADIO_IFACE_CMD_SET_BANDWIDTH && in && _this->enabled) {
            float* _in = (float*)in;
            if (_this->bandwidthLocked) { return; }
            _this->setBandwidth(*_in);
        }
        else if (code == RADIO_IFACE_CMD_GET_SQUELCH_ENABLED && out) {
            bool* _out = (bool*)out;
            *_out = _this->squelchEnabled;
        }
        else if (code == RADIO_IFACE_CMD_SET_SQUELCH_ENABLED && in && _this->enabled) {
            bool* _in = (bool*)in;
            _this->setSquelchEnabled(*_in);
        }
        else if (code == RADIO_IFACE_CMD_GET_SQUELCH_LEVEL && out) {
            float* _out = (float*)out;
            *_out = _this->squelchLevel;
        }
        else if (code == RADIO_IFACE_CMD_SET_SQUELCH_LEVEL && in && _this->enabled) {
            float* _in = (float*)in;
            _this->setSquelchLevel(*_in);
        }
        else {
            return;
        }

        // Success
        return;
    }

    // Handlers
    EventHandler<double> onUserChangedBandwidthHandler;
    EventHandler<int> onUserChangedDemodulatorHandler;
    EventHandler<float> srChangeHandler;
    EventHandler<std::string> onAddSubstreamHandler;
    EventHandler<std::string> onRemoveSubstreamHandler;

    EventHandler<dsp::stream<dsp::complex_t>*> ifChainOutputChanged;
    EventHandler<dsp::stream<dsp::stereo_t>*> afChainOutputChanged;

    VFOManager::VFO* vfo = NULL;

    // IF chain
    dsp::chain<dsp::complex_t> ifChain;
    dsp::stream<dsp::complex_t> ifChainInputStream;
    dsp::noise_reduction::NoiseBlanker nb;
    dsp::noise_reduction::FMIF fmnr;
    dsp::noise_reduction::Squelch squelch;

    // Audio chain
    dsp::stream<dsp::stereo_t> dummyAudioStream;
    dsp::chain<dsp::stereo_t> afChain;
    dsp::multirate::RationalResampler<dsp::stereo_t> resamp;
    dsp::filter::Deemphasis<dsp::stereo_t> deemp;
    dsp::noise_reduction::VowelSquelch vowelSquelch;

    std::thread vowelLogThread;
    std::atomic<bool> vowelLogStop{ false }, vowelLogError{ false };
    std::string vowelLogPath;
    std::deque<VowelDiagnostics> vowelUiHistory;
    uint64_t vowelUiSequence = 0;
    bool vowelDiagnosticsFrozen = false, vowelDiagnosticsWindow = true;

    // Spectrum capture splitter (taps VFO output before IF chain)
    dsp::routing::Splitter<dsp::complex_t> ifSplitter;
    static constexpr int SPECTRUM_BUF_SIZE = 131072;
    dsp::complex_t spectrumBuf[SPECTRUM_BUF_SIZE];
    int spectrumBufPos = 0;
    std::mutex spectrumMtx;

    dsp::routing::Splitter<dsp::stereo_t> afsplitter;
    std::vector<std::shared_ptr<SinkManager::Stream>> streams;
    std::vector<std::string> streamNames;


    demod::Demodulator* selectedDemod = NULL;

    OptionList<std::string, DeemphasisMode> deempModes;
    OptionList<std::string, IFNRPreset> ifnrPresets;

    double audioSampleRate = 48000.0;
    float minBandwidth;
    float maxBandwidth;
    float bandwidth;
    bool bandwidthLocked;
    int snapInterval;
    int selectedDemodID = 1;
    bool postProcEnabled;

    bool squelchEnabled = false;
    float squelchLevel;
    bool vowelSquelchEnabled = false;
    float vowelSquelchDecay = 1.0f;
    float vowelSquelchSensitivity = 0.6f;

    int deempId = 0;
    bool deempAllowed;

    bool FMIFNRAllowed;
    bool FMIFNREnabled = false;
    int fmIFPresetId;

    bool notchEnabled = false;
    float notchPos = 0;
    float notchWidth = 500;

    bool nbAllowed;
    bool nbEnabled = false;
    float nbLevel = 10.0f;

    const double MIN_NB = 1.0;
    const double MAX_NB = 10.0;
    const double MIN_SQUELCH = -100.0;
    const double MAX_SQUELCH = 0.0;
    const double MIN_VOWEL_DECAY = 0.0;
    const double MAX_VOWEL_DECAY = 5.0;

    bool enabled = true;

    EventHandler<bool> txHandler;
};
