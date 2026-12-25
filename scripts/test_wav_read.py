#!/usr/bin/env python3
import os
import shutil
import subprocess
import tempfile
import unittest
import wave
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent


class WavReadTest(unittest.TestCase):
    def test_file_source_workers_require_full_reads_before_swap(self):
        source = (ROOT / "source_modules" / "file_source" / "src" / "main.cpp").read_text()
        reads = (
            "_this->reader->readSamples(inBuf8, blockSize * 2)",
            "_this->reader->readSamples(inBuf, blockSize * 2 * sizeof(int16_t))",
            "_this->reader->readSamples(_this->stream.writeBuf, blockSize * sizeof(dsp::complex_t))",
        )
        for read in reads:
            with self.subTest(read=read):
                read_pos = source.index(read)
                swap_pos = source.index("swap(", read_pos)
                self.assertIn("!=", source[read_pos:swap_pos])
                self.assertIn("break;", source[read_pos:swap_pos])

    def test_file_source_rejects_formats_its_workers_cannot_decode(self):
        source = (ROOT / "source_modules" / "file_source" / "src" / "main.cpp").read_text()
        self.assertIn("getChannelCount() != 2", source)
        self.assertIn("getCodec() != wav::CODEC_PCM", source)
        self.assertIn("getBitDepth() != 8 &&", source)
        self.assertIn("getBitDepth() != 16", source)

    def test_file_source_workers_have_nonzero_blocks_and_disable_float_mode(self):
        source = (ROOT / "source_modules" / "file_source" / "src" / "main.cpp").read_text()
        self.assertEqual(source.count("int blockSize = std::max(1, std::min"), 2)
        start = source.split("static void start(void* ctx)", 1)[1].split("static void stop", 1)[0]
        self.assertIn("if (_this->float32Mode) { return; }", start)
        ui = source.split("if (!isServer) {", 1)[1]
        checkbox = ui.index('Checkbox("Float32 Mode##_file_source"')
        self.assertIn("BeginDisabled();", ui[:checkbox])
        self.assertIn("EndDisabled();", ui[checkbox:])

    def test_file_source_workers_publish_stopped_and_stop_joins(self):
        source = (ROOT / "source_modules" / "file_source" / "src" / "main.cpp").read_text()
        self.assertIn("std::atomic<bool> running", source)
        worker = source.split("static void worker(void* ctx)", 1)[1].split(
            "static void floatWorker(void* ctx)", 1
        )[0]
        float_worker = source.split("static void floatWorker(void* ctx)", 1)[1].split(
            "double getFrequency", 1
        )[0]
        self.assertIn("_this->running = false;", worker)
        self.assertIn("_this->running = false;", float_worker)
        stop = source.split("static void stop(void* ctx)", 1)[1].split(
            "static void tune", 1
        )[0]
        self.assertIn("workerThread.joinable()", stop)
        self.assertIn("workerThread.join()", stop)

    def test_short_and_closed_reads_report_actual_byte_counts(self):
        compiler = os.environ.get("CXX", "c++")
        if shutil.which(compiler) is None:
            self.skipTest("C++ compiler is unavailable")
        with tempfile.TemporaryDirectory(prefix="wav-read-test-") as temp_dir:
            temp = Path(temp_dir)
            wav_path = temp / "input.wav"
            with wave.open(str(wav_path), "wb") as output:
                output.setnchannels(2)
                output.setsampwidth(2)
                output.setframerate(32000)
                output.writeframes(b"\x01\x00\xff\xff\x02\x00\xfe\xff")

            binary = temp / "wav_read_test"
            compiled = subprocess.run(
                [
                    compiler,
                    "-std=c++17",
                    "-Werror",
                    f"-I{ROOT / 'core' / 'src'}",
                    str(ROOT / "scripts" / "wav_read_test.cpp"),
                    "-o",
                    str(binary),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
            riff_cases = []
            for delta in (-1, 1):
                contents = bytearray(wav_path.read_bytes())
                declared = int.from_bytes(contents[4:8], "little") + delta
                contents[4:8] = declared.to_bytes(4, "little")
                path = temp / f"riff-size-{delta:+d}.wav"
                path.write_bytes(contents)
                riff_cases.append(path)

            format_cases = []
            contents = bytearray(wav_path.read_bytes())
            fmt = contents.index(b"fmt ")
            for field, offset in (("byte-rate", 8), ("block-align", 12)):
                changed = bytearray(contents)
                position = fmt + 8 + offset
                width = 2 if field == "block-align" else 4
                value = int.from_bytes(changed[position:position + width], "little") + 1
                changed[position:position + width] = value.to_bytes(width, "little")
                path = temp / f"invalid-{field}.wav"
                path.write_bytes(changed)
                format_cases.append(path)

            executed = subprocess.run(
                [str(binary), str(wav_path)], capture_output=True, text=True, timeout=10
            )
            self.assertEqual(executed.returncode, 0, executed.stdout + executed.stderr)
            for path in riff_cases + format_cases:
                with self.subTest(path=path.name):
                    rejected = subprocess.run(
                        [str(binary), str(path), "--expect-invalid"],
                        capture_output=True, text=True, timeout=10,
                    )
                    self.assertEqual(rejected.returncode, 0, rejected.stdout + rejected.stderr)
                    expected_error = "invalid RIFF size" if path in riff_cases else "invalid format layout"
                    self.assertIn(expected_error, rejected.stderr)


if __name__ == "__main__":
    unittest.main()
