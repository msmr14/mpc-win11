#!/usr/bin/env python3
"""
MPC-HC Win11 Local Streaming AI Pipeline (Windows x64: Vulkan / CPU / CUDA)
- Streaming ffmpeg PCM from current playback timestamp (--start-sec)
- Phrase-level live subtitles via Silero VAD + Parakeet TDT 0.6B v3 INT8 ONNX + libmpv sub-reload
- Per-phase local llama-server.exe (pinned release + SHA256 verified) for Hy-MT2-1.8B translation & Qwen3.5-4B chapters
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile
from pathlib import Path

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
if hasattr(sys.stderr, "reconfigure"):
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

PARAKEET_URL = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-nemo-parakeet-tdt-0.6b-v3-int8.tar.bz2"
SILERO_VAD_URL = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/silero_vad.onnx"
HYMT_URLS = [
    ("Hy-MT2-1.8B-Q4_K_M.gguf", "https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/Hy-MT2-1.8B-Q4_K_M.gguf"),
    ("HY-MT1.5-1.8B-Q4_K_M.gguf", "https://huggingface.co/tencent/HY-MT1.5-1.8B-GGUF/resolve/main/HY-MT1.5-1.8B-Q4_K_M.gguf"),
]
QWEN_URLS = [
    ("Qwen3.5-4B-Q4_K_M.gguf", "https://huggingface.co/bartowski/Qwen_Qwen3.5-4B-GGUF/resolve/main/Qwen_Qwen3.5-4B-Q4_K_M.gguf"),
    ("Qwen3.5-4B-Q4_K_M.gguf", "https://huggingface.co/unsloth/Qwen3.5-4B-GGUF/resolve/main/Qwen3.5-4B-Q4_K_M.gguf"),
]
LANG_NAMES = {
    "ru": "Russian", "en": "English", "uk": "Ukrainian", "de": "German",
    "fr": "French", "es": "Spanish", "zh": "Chinese", "ja": "Japanese",
}


PINNED_PIP_PACKAGES = ["sherpa-onnx==2.0.4", "numpy==2.5.4"]

LLAMA_PINNED_ASSETS = {
    "vulkan": (
        "llama-b13335-bin-win-vulkan-x64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/llama-b13335-bin-win-vulkan-x64.zip",
        "fa8d292503cb37e6962828649550eeef45418c5ebb31a8503a1fef11199174cf",
    ),
    "cpu": (
        "llama-b13335-bin-win-cpu-x64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/llama-b13335-bin-win-cpu-x64.zip",
        "aca0b3e0b4869932c8ff912c44b581c607361711c81a82dac134d93301b63c49",
    ),
}


def compute_sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().lower()


def verify_sha256(path: Path, expected_sha256: str, label: str):
    actual = compute_sha256(path)
    if actual != expected_sha256.lower():
        path.unlink(missing_ok=True)
        raise RuntimeError(f"SHA256 mismatch for {label}: expected {expected_sha256}, got {actual}")


def emit(tag: str, msg: str):
    print(f"{tag}:{msg}", flush=True)


def get_ai_dir() -> Path:
    base = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "MpcWin11" / "ai"
    base.mkdir(parents=True, exist_ok=True)
    return base


def download_file(url: str, dst: Path, label: str, expected_sha256: str = "") -> bool:
    if dst.exists() and dst.stat().st_size > 1024:
        if expected_sha256:
            if compute_sha256(dst) == expected_sha256.lower():
                return True
            dst.unlink(missing_ok=True)
        else:
            return True
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_suffix(dst.suffix + ".part")
    emit("PROGRESS", f"5|Downloading {label}...")
    req = urllib.request.Request(url, headers={"User-Agent": "mpc-win11-ai/2.0"})
    try:
        with urllib.request.urlopen(req, timeout=60) as resp, open(tmp, "wb") as f:
            total = int(resp.headers.get("Content-Length", "0") or 0)
            done = 0
            while True:
                chunk = resp.read(1024 * 256)
                if not chunk:
                    break
                f.write(chunk)
                done += len(chunk)
                if total > 0 and done % (1024 * 1024 * 8) < 1024 * 256:
                    pct = min(99, int(done * 100 / total))
                    emit("PROGRESS", f"{pct}|Downloading {label} ({done // (1024*1024)}/{total // (1024*1024)} MB)")
        if expected_sha256:
            verify_sha256(tmp, expected_sha256, label)
        tmp.replace(dst)
        return True
    except Exception as exc:
        if tmp.exists():
            tmp.unlink(missing_ok=True)
        emit("WARN", f"Download failed for {label}: {exc}")
        return False


def safe_extract_tar(tar_path: Path, dest_dir: Path):
    base = os.path.realpath(dest_dir)
    with tarfile.open(tar_path, "r:bz2") as tf:
        for member in tf.getmembers():
            if member.issym() or member.islnk():
                raise RuntimeError(f"Blocked symlink/hardlink in tar archive: {member.name}")
            target = os.path.abspath(os.path.join(base, member.name))
            if os.path.commonpath([base, target]) != base:
                raise RuntimeError(f"Blocked path traversal in tar archive: {member.name}")
        if sys.version_info >= (3, 12):
            tf.extractall(dest_dir, filter="data")
        else:
            tf.extractall(dest_dir)


def safe_extract_zip(zip_path: Path, dest_dir: Path):
    base = os.path.realpath(dest_dir)
    with zipfile.ZipFile(zip_path, "r") as zf:
        for member in zf.infolist():
            target = os.path.abspath(os.path.join(base, member.filename))
            if os.path.commonpath([base, target]) != base:
                raise RuntimeError(f"Blocked Zip Slip traversal in archive: {member.filename}")
            zf.extract(member, dest_dir)


def ensure_parakeet_and_vad(ai_dir: Path):
    models_dir = ai_dir / "models"
    vad_path = models_dir / "silero_vad.onnx"
    parakeet_dir = models_dir / "sherpa-onnx-nemo-parakeet-tdt-0.6b-v3-int8"
    if not vad_path.exists() or vad_path.stat().st_size < 100 * 1024:
        if not download_file(SILERO_VAD_URL, vad_path, "Silero VAD ONNX"):
            raise RuntimeError("Failed to download silero_vad.onnx")
    required_files = ["encoder.int8.onnx", "decoder.int8.onnx", "joiner.int8.onnx", "tokens.txt"]
    if not all((parakeet_dir / f).exists() for f in required_files):
        tar_path = models_dir / "parakeet-v3-int8.tar.bz2"
        if not download_file(PARAKEET_URL, tar_path, "Parakeet TDT 0.6B v3 INT8 ONNX"):
            raise RuntimeError("Failed to download Parakeet v3 INT8 ONNX")
        emit("PROGRESS", "15|Extracting Parakeet v3 INT8 ONNX...")
        safe_extract_tar(tar_path, models_dir)
        tar_path.unlink(missing_ok=True)
    return parakeet_dir, vad_path


def ensure_llama_bin(ai_dir: Path, device: str, exe_name: str = "llama-server.exe") -> Path:
    bin_dir = ai_dir / "llama"
    for found in bin_dir.rglob(exe_name):
        if found.is_file():
            return found

    # Use pinned, SHA256-verified llama.cpp Windows x64 release (Vulkan works on NVIDIA/AMD/Intel GPUs)
    key = "cpu" if device == "cpu" else "vulkan"
    asset_name, download_url, expected_sha256 = LLAMA_PINNED_ASSETS[key]
    zip_path = bin_dir / asset_name
    emit("PROGRESS", f"10|Downloading pinned llama.cpp ({asset_name})...")
    if not download_file(download_url, zip_path, asset_name, expected_sha256=expected_sha256):
        raise RuntimeError(f"Failed to download or verify SHA256 for {asset_name}")
    safe_extract_zip(zip_path, bin_dir)
    zip_path.unlink(missing_ok=True)

    found = list(bin_dir.rglob(exe_name))
    if not found:
        raise RuntimeError(f"{exe_name} not found after extraction")
    return found[0]


def ensure_gguf(ai_dir: Path, candidates, label: str) -> Path:
    models_dir = ai_dir / "models"
    for fname, _ in candidates:
        p = models_dir / fname
        if p.exists() and p.stat().st_size > 10 * 1024 * 1024:
            return p
    for fname, url in candidates:
        p = models_dir / fname
        if download_file(url, p, label):
            return p
    raise RuntimeError(f"Failed to download {label} GGUF model.")


def fmt_srt_time(seconds: float) -> str:
    total_ms = int(round(max(0.0, seconds) * 1000.0))
    total, ms = divmod(total_ms, 1000)
    return f"{total // 3600:02d}:{(total % 3600) // 60:02d}:{total % 60:02d},{ms:03d}"


def fmt_hms(seconds: float) -> str:
    total = max(0, int(seconds))
    return f"{total // 3600:02d}:{(total % 3600) // 60:02d}:{total % 60:02d}"


def write_srt_atomic(segments, out_path: Path):
    ordered = sorted(segments, key=lambda x: x[0])
    lines = [f"{i}\n{fmt_srt_time(st)} --> {fmt_srt_time(en)}\n{txt}\n" for i, (st, en, txt) in enumerate(ordered, 1)]
    tmp = out_path.with_suffix(".srt.tmp")
    tmp.write_text("\n".join(lines), encoding="utf-8")
    tmp.replace(out_path)


def write_transcript(segments, out_path: Path):
    out_path.parent.mkdir(parents=True, exist_ok=True)
    ordered = sorted(segments, key=lambda x: x[0])
    out_path.write_text("\n".join(f"[{fmt_hms(st)}] {txt}" for st, _, txt in ordered) + "\n", encoding="utf-8")


class LlamaServerSession:
    """Keeps GGUF model hot in RTX GPU VRAM (-ngl 99) for sub-second batched inference."""

    def __init__(self, server_exe: Path, model_path: Path, device: str, port: int = 18091):
        self.server_exe = server_exe
        self.model_path = model_path
        self.device = device
        self.port = port
        self.proc = None

    def __enter__(self):
        import socket
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            s.bind(("127.0.0.1", 0))
            self.port = s.getsockname()[1]

        ngl = "0" if self.device == "cpu" else "99"
        cmd = [
            str(self.server_exe),
            "-m", str(self.model_path),
            "-ngl", ngl,
            "--host", "127.0.0.1",
            "--port", str(self.port),
            "-c", "4096",
        ]
        self.proc = subprocess.Popen(
            cmd,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
        )
        try:
            health_url = f"http://127.0.0.1:{self.port}/health"
            for _ in range(120):
                if self.proc.poll() is not None:
                    raise RuntimeError("llama-server exited unexpectedly")
                try:
                    with urllib.request.urlopen(health_url, timeout=1) as r:
                        if r.status == 200:
                            return self
                except Exception:
                    time.sleep(0.25)
            raise RuntimeError("llama-server startup timed out")
        except Exception:
            self.__exit__()
            raise

    def complete(self, prompt: str, max_tokens: int = 768) -> str:
        payload = json.dumps({
            "messages": [{"role": "user", "content": prompt}],
            "temperature": 0.15,
            "max_tokens": max_tokens,
            "stream": False,
        }).encode("utf-8")
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/v1/chat/completions",
            data=payload,
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=120) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        return data["choices"][0]["message"]["content"].strip()

    def __exit__(self, *_):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=3)
            except Exception:
                self.proc.kill()


def stream_live_asr(media_path: Path, parakeet_dir: Path, vad_path: Path, base_srt: Path, device: str, start_sec: float = 0.0):
    try:
        import sherpa_onnx
        import numpy as np
    except ImportError:
        raise RuntimeError(
            "Missing Python packages 'sherpa-onnx' and 'numpy'. "
            "Run 'Setup AI Models' in Options or: pip install sherpa-onnx numpy"
        )

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg not found in PATH. Install via: choco install ffmpeg -y")

    threads = min(8, max(2, os.cpu_count() or 4))
    provider = "cuda" if device == "cuda" else "cpu"
    try:
        recognizer = sherpa_onnx.OfflineRecognizer.from_transducer(
            encoder=str(parakeet_dir / "encoder.int8.onnx"),
            decoder=str(parakeet_dir / "decoder.int8.onnx"),
            joiner=str(parakeet_dir / "joiner.int8.onnx"),
            tokens=str(parakeet_dir / "tokens.txt"),
            num_threads=threads,
            sample_rate=16000,
            feature_dim=80,
            decoding_method="greedy_search",
            model_type="nemo_transducer",
            provider=provider,
        )
    except Exception:
        provider = "cpu"
        recognizer = sherpa_onnx.OfflineRecognizer.from_transducer(
            encoder=str(parakeet_dir / "encoder.int8.onnx"),
            decoder=str(parakeet_dir / "decoder.int8.onnx"),
            joiner=str(parakeet_dir / "joiner.int8.onnx"),
            tokens=str(parakeet_dir / "tokens.txt"),
            num_threads=threads,
            sample_rate=16000,
            feature_dim=80,
            decoding_method="greedy_search",
            model_type="nemo_transducer",
            provider="cpu",
        )

    emit("PROGRESS", f"15|Live ASR streaming from {fmt_hms(start_sec)} ({provider.upper()}, {threads} threads)...")
    segments = []
    first_emitted = False

    def process_range(offset_sec: float, duration_limit: float = 0.0):
        nonlocal first_emitted
        vad_cfg = sherpa_onnx.VadModelConfig()
        vad_cfg.silero_vad.model = str(vad_path)
        vad_cfg.silero_vad.threshold = 0.35
        vad_cfg.silero_vad.min_silence_duration = 0.35
        vad_cfg.silero_vad.min_speech_duration = 0.25
        vad_cfg.silero_vad.max_speech_duration = 10.0
        vad_cfg.sample_rate = 16000
        vad = sherpa_onnx.VoiceActivityDetector(vad_cfg, buffer_size_in_seconds=60)

        ff_cmd = [ffmpeg, "-hide_banner", "-loglevel", "error"]
        if offset_sec > 0.0:
            ff_cmd += ["-ss", f"{offset_sec:.2f}"]
        ff_cmd += ["-i", str(media_path)]
        if duration_limit > 0.0:
            ff_cmd += ["-t", f"{duration_limit:.2f}"]
        ff_cmd += ["-ac", "1", "-ar", "16000", "-f", "s16le", "pipe:1"]

        proc = subprocess.Popen(
            ff_cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
        )
        win = vad_cfg.silero_vad.window_size
        bytes_per_read = win * 2 * 16  # 16 VAD windows (~0.5s) per read for instant live response
        pending = []

        def flush_batch(batch_items):
            nonlocal first_emitted
            if not batch_items:
                return
            streams = []
            for _, _, smp in batch_items:
                st = recognizer.create_stream()
                st.accept_waveform(16000, smp)
                streams.append(st)
            recognizer.decode_streams(streams)
            added = 0
            for (s_time, e_time, _), st in zip(batch_items, streams):
                txt = st.result.text.strip()
                if txt:
                    segments.append((s_time, e_time, txt))
                    added += 1
            if added > 0:
                write_srt_atomic(segments, base_srt)
                emit("SUBTITLE_LIVE", str(base_srt))
                first_emitted = True
                emit("PROGRESS", f"50|Live subtitles: {len(segments)} lines (at {fmt_hms(segments[-1][1])})")

        try:
            while True:
                raw = proc.stdout.read(bytes_per_read)
                if not raw:
                    break
                arr = np.frombuffer(raw, dtype=np.int16).astype(np.float32) / 32768.0
                for pos in range(0, len(arr), win):
                    chunk = arr[pos : pos + win]
                    if len(chunk) < win:
                        chunk = np.pad(chunk, (0, win - len(chunk)))
                    vad.accept_waveform(chunk)
                    while not vad.empty():
                        seg = vad.front
                        s_t = offset_sec + seg.start / 16000.0
                        e_t = offset_sec + (seg.start + len(seg.samples)) / 16000.0
                        pending.append((s_t, e_t, seg.samples))
                        vad.pop()
                        # Emit the VERY FIRST segment immediately (~1s latency!), then batch by 6 for speed
                        if (not first_emitted and len(pending) >= 1) or len(pending) >= 6:
                            flush_batch(pending)
                            pending.clear()
            vad.flush()
            while not vad.empty():
                seg = vad.front
                s_t = offset_sec + seg.start / 16000.0
                e_t = offset_sec + (seg.start + len(seg.samples)) / 16000.0
                pending.append((s_t, e_t, seg.samples))
                vad.pop()
            if pending:
                flush_batch(pending)
                pending.clear()
        finally:
            if proc.stdout:
                proc.stdout.close()
            proc.wait()

    # Pass 1: Live stream from current playback position -> end (subtitles appear in ~1-2 sec!)
    process_range(start_sec)
    # Pass 2: If started mid-video, backfill 0 -> start_sec silently
    if start_sec > 5.0:
        process_range(0.0, start_sec)

    return sorted(segments, key=lambda x: x[0])


def translate_segments_live(segments, target_lang: str, server_exe: Path, model_path: Path, out_srt: Path, device: str):
    lang_name = LANG_NAMES.get(target_lang, target_lang)
    emit("PROGRESS", f"60|Loading Hy-MT2-1.8B into {device.upper()} VRAM...")
    translated = []
    batch_size = 16
    with LlamaServerSession(server_exe, model_path, device, port=18091) as srv:
        for start in range(0, len(segments), batch_size):
            batch = segments[start : start + batch_size]
            pct = 62 + int(23 * start / max(1, len(segments)))
            emit("PROGRESS", f"{pct}|Translating to {lang_name} ({start}/{len(segments)})...")
            numbered = "\n".join(f"{i+1}. {seg[2]}" for i, seg in enumerate(batch))
            prompt = (
                f"Translate the following numbered subtitle lines into natural {lang_name}. "
                f"Keep exact numbering (1., 2., ...), one line per item, no explanations:\n\n{numbered}"
            )
            raw = srv.complete(prompt, max_tokens=1024)
            parsed = {}
            for line in raw.splitlines():
                m = re.match(r"^\s*(\d+)[\.\)\:]\s*(.+)$", line.strip())
                if m:
                    parsed[int(m.group(1))] = m.group(2).strip()
            for i, (st, en, orig) in enumerate(batch):
                translated.append((st, en, parsed.get(i + 1, orig)))
            write_srt_atomic(translated, out_srt)
            emit("SUBTITLE_LIVE", str(out_srt))
    return translated


def generate_chapters_fast(segments, target_lang: str, server_exe: Path, model_path: Path, device: str):
    lang_name = LANG_NAMES.get(target_lang, target_lang)
    emit("PROGRESS", "88|Generating AI chapters / timecodes (Qwen3.5-4B)...")
    sample = "\n".join(f"[{fmt_hms(st)}] {txt}" for st, _, txt in segments[:180])
    prompt = (
        f"Create 5 to 12 concise video chapters in {lang_name} from this timestamped transcript. "
        f"Output strictly one chapter per line in format HH:MM:SS Chapter Title, no markdown:\n\n{sample}"
    )
    with LlamaServerSession(server_exe, model_path, device, port=18092) as srv:
        raw = srv.complete(prompt, max_tokens=512)
    chapters = []
    for line in raw.splitlines():
        m = re.match(r"^\s*(\d{1,2}):(\d{2}):(\d{2})\s+(.+)$", line.strip())
        if m:
            sec = int(m.group(1)) * 3600 + int(m.group(2)) * 60 + int(m.group(3))
            chapters.append((sec, m.group(4).strip()))
    return chapters


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--setup-only", action="store_true")
    parser.add_argument("--input", type=str, default="")
    parser.add_argument("--start-sec", type=float, default=0.0)
    parser.add_argument("--asr", action="store_true")
    parser.add_argument("--translate", action="store_true")
    parser.add_argument("--chapters", action="store_true")
    parser.add_argument("--transcript", action="store_true")
    parser.add_argument("--target-lang", type=str, default="ru")
    parser.add_argument("--device", type=str, default="cuda", choices=["cuda", "vulkan", "cpu"])
    parser.add_argument("--transcript-dir", type=str, default="")
    args = parser.parse_args()

    ai_dir = get_ai_dir()
    if args.setup_only:
        try:
            import sherpa_onnx  # noqa: F401
            import numpy  # noqa: F401
        except ImportError:
            emit("PROGRESS", "5|Installing pinned sherpa-onnx and numpy...")
            subprocess.check_call([sys.executable, "-m", "pip", "install", *PINNED_PIP_PACKAGES])
        ensure_parakeet_and_vad(ai_dir)
        ensure_llama_bin(ai_dir, args.device, "llama-server.exe")
        ensure_gguf(ai_dir, HYMT_URLS, "Hy-MT2-1.8B Q4_K_M")
        ensure_gguf(ai_dir, QWEN_URLS, "Qwen3.5-4B Q4_K_M")
        emit("PROGRESS", "100|All AI models ready.")
        return

    media_path = Path(args.input)
    if not media_path.is_file():
        emit("ERROR", f"Media file not found: {media_path}")
        sys.exit(1)

    # Non-destructive AI output filenames so existing user .srt files are never overwritten
    base_srt = media_path.with_name(f"{media_path.stem}.ai.srt")
    parakeet_dir, vad_path = ensure_parakeet_and_vad(ai_dir)
    segments = stream_live_asr(media_path, parakeet_dir, vad_path, base_srt, args.device, args.start_sec)
    if not segments:
        emit("ERROR", "No speech segments detected.")
        sys.exit(2)

    write_srt_atomic(segments, base_srt)
    emit("SUBTITLE", str(base_srt))

    if args.transcript:
        tr_dir = Path(args.transcript_dir) if args.transcript_dir else media_path.parent
        tr_path = tr_dir / f"{media_path.stem}.ai.transcript.txt"
        write_transcript(segments, tr_path)
        emit("TRANSCRIPT", str(tr_path))

    if args.translate:
        server_exe = ensure_llama_bin(ai_dir, args.device, "llama-server.exe")
        hymt_model = ensure_gguf(ai_dir, HYMT_URLS, "Hy-MT2-1.8B Q4_K_M")
        tr_srt = media_path.with_name(f"{media_path.stem}.ai.{args.target_lang}.srt")
        translate_segments_live(segments, args.target_lang, server_exe, hymt_model, tr_srt, args.device)
        emit("SUBTITLE", str(tr_srt))

    if args.chapters:
        server_exe = ensure_llama_bin(ai_dir, args.device, "llama-server.exe")
        qwen_model = ensure_gguf(ai_dir, QWEN_URLS, "Qwen3.5-4B Q4_K_M")
        chapters = generate_chapters_fast(segments, args.target_lang, server_exe, qwen_model, args.device)
        if chapters:
            ch_path = media_path.with_name(f"{media_path.stem}.ai.chapters.txt")
            ch_path.write_text("\n".join(f"{fmt_hms(s)} {t}" for s, t in chapters) + "\n", encoding="utf-8")
            emit("CHAPTERS", str(ch_path))
            for sec, title in chapters:
                emit("CHAPTER", f"{sec}|{title}")

    emit("PROGRESS", "100|Done")


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        emit("ERROR", str(exc))
        sys.exit(1)
