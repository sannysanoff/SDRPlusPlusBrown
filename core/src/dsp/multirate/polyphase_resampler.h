#pragma once
#include "../processor.h"
#include "../taps/tap.h"
#include "polyphase_bank.h"
#include <dsp/volk_dot_batch.h>

namespace dsp::multirate {
    template<class T>
    class PolyphaseResampler : public Processor<T, T> {
        using base_type = Processor<T, T>;
    public:
        PolyphaseResampler() {}

        PolyphaseResampler(stream<T>* in, int interp, int decim, tap<float> taps) { init(in, interp, decim, taps); }

        ~PolyphaseResampler() {
            if (!base_type::_block_init) { return; }
            base_type::stop();
            buffer::free(buffer);
            freePolyphaseBank(phases);
        }

        void init(stream<T>* in, int interp, int decim, tap<float> taps) {
            _interp = interp;
            _decim = decim;
            _taps = taps;

            // Build filter bank
            phases = buildPolyphaseBank(_interp, _taps);

            // Allocate delay buffer
            buffer = buffer::alloc<T>(STREAM_BUFFER_SIZE + 64000);
            bufStart = &buffer[phases.tapsPerPhase - 1];
            buffer::clear<T>(buffer, phases.tapsPerPhase - 1);

            base_type::init(in);
        }

        void setRatio(int interp, int decim, tap<float>& taps) {
            assert(base_type::_block_init);
            std::lock_guard<std::recursive_mutex> lck(base_type::ctrlMtx);
            base_type::tempStop();

            // Update settings
            _interp = interp;
            _decim = decim;
            _taps = taps;

            // Re-generate polyphase bank
            freePolyphaseBank(phases);
            phases = buildPolyphaseBank(_interp, _taps);

            // Reset buffer
            bufStart = &buffer[phases.tapsPerPhase - 1];
            reset();

            base_type::tempStart();
        }

        void reset() {
            assert(base_type::_block_init);
            std::lock_guard<std::recursive_mutex> lck(base_type::ctrlMtx);
            base_type::tempStop();
            buffer::clear<T>(buffer, phases.tapsPerPhase - 1);
            phase = 0;
            offset = 0;
            base_type::tempStart();
        }

        inline int process(int count, const T* in, T* out) {
            int outCount = 0;

            // Copy input to buffer
            memcpy(bufStart, in, count * sizeof(T));

            {
                unsigned int pTmp = (unsigned int)phase;
                int oTmp = offset;
                unsigned int n = 0;
                while (oTmp < count) {
                    pTmp += _decim;
                    oTmp += pTmp / _interp;
                    pTmp %= _interp;
                    n++;
                }
                if (n) {
                    if constexpr (std::is_same_v<T, float>) {
                        volk_32f_x2_phase_dot_batch(out, buffer, phases.tapsPerPhase, phases.phases, _interp, _decim, phase, offset, n, count);
                    }
                    if constexpr (std::is_same_v<T, complex_t> || std::is_same_v<T, stereo_t>) {
                        volk_32fc_32f_phase_dot_batch(out, buffer, phases.tapsPerPhase, phases.phases, _interp, _decim, phase, offset, n, count);
                    }
                }
                outCount = (int)n;
                phase = pTmp;
                offset = oTmp - count;
            }

            // Move delay
            memmove(buffer, &buffer[count], (phases.tapsPerPhase - 1) * sizeof(T));

            return outCount;
        }

        int run() {
            int count = base_type::_in->read();
            if (count < 0) { return -1; }

            int outCount = process(count, base_type::_in->readBuf, base_type::out.writeBuf);

            // Swap if some data was generated
            base_type::_in->flush();
            if (outCount) {
                if (!base_type::out.swap(outCount)) { return -1; }
            }
            return outCount;
        }

    protected:
        int _interp;
        int _decim;
        tap<float> _taps;
        PolyphaseBank<float> phases;
        int phase = 0;
        int offset = 0;
        T* buffer;
        T* bufStart;

    };
}