#pragma once
#include "../block.h"
#define TEST_BUFFER_SIZE 32

// IMPORTANT: THIS IS TRASH AND MUST BE REWRITTEN IN THE FUTURE

namespace dsp::buffer {
    template <class T>
    class SampleFrameBuffer : public block {
        using base_type = block;
    public:
        SampleFrameBuffer() {}

        SampleFrameBuffer(stream<T>* in) { init(in); }

        ~SampleFrameBuffer() {
            if (!base_type::_block_init) { return; }
            base_type::stop();
            for (int i = 0; i < TEST_BUFFER_SIZE; i++) {
                buffer::free(buffers[i]);
            }
        }

        void init(stream<T>* in) {
            _in = in;

            for (int i = 0; i < TEST_BUFFER_SIZE; i++) {
                buffers[i] = buffer::alloc<T>(STREAM_BUFFER_SIZE);
            }

            base_type::registerInput(in);
            base_type::registerOutput(&out);
            base_type::_block_init = true;
        }

        void setInput(stream<T>* in) {
            assert(base_type::_block_init);
            std::lock_guard<std::recursive_mutex> lck(base_type::ctrlMtx);
            base_type::tempStop();
            base_type::unregisterInput(_in);
            _in = in;
            base_type::registerInput(_in);
            base_type::tempStart();
        }

        void flush() {
            std::unique_lock lck(bufMtx);
            readCur = writeCur;
            accCount = 0;
        }

        void setTargetSamples(int count) {
            targetSamples.store(count, std::memory_order_relaxed);
        }

        int run() {
            // Wait for data
            int count = _in->read();
            if (count < 0) { return -1; }

            if (bypass) {
                int target = targetSamples.load(std::memory_order_relaxed);
                if (target <= 0) {
                    memcpy(out.writeBuf, _in->readBuf, count * sizeof(T));
                    _in->flush();
                    if (!out.swap(count)) { return -1; }
                    return count;
                }
                const T* src = _in->readBuf;
                int remaining = count;
                while (remaining > 0) {
                    int emit = 0;
                    {
                        std::lock_guard<std::mutex> lck(bufMtx);
                        int space = target - accCount;
                        if (space <= 0) { space = target; }
                        int take = (remaining < space) ? remaining : space;
                        memcpy(out.writeBuf + accCount, src, take * sizeof(T));
                        accCount += take;
                        src += take;
                        remaining -= take;
                        if (accCount >= target) {
                            emit = accCount;
                            accCount = 0;
                        }
                    }
                    if (emit) {
                        if (!out.swap(emit)) { _in->flush(); return -1; }
                    }
                }
                _in->flush();
                return count;
            }

            // Push it on the ring buffer
            {
                std::lock_guard<std::mutex> lck(bufMtx);
                const T* src = _in->readBuf;
                int remaining = count;
                int target = targetSamples.load(std::memory_order_relaxed);
                if (target <= 0) {
                    memcpy(buffers[writeCur], src, count * sizeof(T));
                    sizes[writeCur] = count;
                    writeCur++;
                    writeCur = ((writeCur) % TEST_BUFFER_SIZE);
                    cnd.notify_all();
                }
                else {
                    // Coalesce small source blocks into full-size chunks so
                    // downstream processors run (and issue their library
                    // calls) far less often.
                    while (remaining > 0) {
                        int space = target - accCount;
                        if (space <= 0) { space = target; }
                        int take = (remaining < space) ? remaining : space;
                        memcpy(buffers[writeCur] + accCount, src, take * sizeof(T));
                        accCount += take;
                        src += take;
                        remaining -= take;
                        if (accCount >= target) {
                            sizes[writeCur] = accCount;
                            writeCur++;
                            writeCur = ((writeCur) % TEST_BUFFER_SIZE);
                            accCount = 0;
                            cnd.notify_all();
                        }
                    }
                }
            }
            _in->flush();
            return count;
        }

        void worker() {
            SetThreadName("FrameBufferWorker");
            while (true) {
                // Wait for data
                std::unique_lock lck(bufMtx);
                cnd.wait(lck, [this]() { return (((writeCur - readCur + TEST_BUFFER_SIZE) % TEST_BUFFER_SIZE) > 0) || stopWorker; });
                if (stopWorker) { break; }

                // Write one to output buffer and unlock in preparation to swap buffers
                int count = sizes[readCur];
                memcpy(out.writeBuf, buffers[readCur], count * sizeof(T));
                readCur++;
                readCur = ((readCur) % TEST_BUFFER_SIZE);
                lck.unlock();

                // Swap
                if (!out.swap(count)) { break; }
            }
        }

        stream<T> out = "frame_buffer.out";

        int writeCur = 0;
        int readCur = 0;

        bool bypass = false;

    private:
        void doStart() {
            base_type::workerThread = std::thread(&SampleFrameBuffer<T>::workerLoop, this);
            readWorkerThread = std::thread(&SampleFrameBuffer<T>::worker, this);
        }

        void doStop() {
            _in->stopReader();
            out.stopWriter();
            stopWorker = true;
            cnd.notify_all();

            if (base_type::workerThread.joinable()) { base_type::workerThread.join(); }
            if (readWorkerThread.joinable()) { readWorkerThread.join(); }

            _in->clearReadStop();
            out.clearWriteStop();
            stopWorker = false;
        }

        stream<T>* _in;

        std::thread readWorkerThread;
        std::mutex bufMtx;
        std::condition_variable cnd;
        T* buffers[TEST_BUFFER_SIZE];
        int sizes[TEST_BUFFER_SIZE];
        int accCount = 0;
        std::atomic<int> targetSamples{0};

        bool stopWorker = false;
    };
}