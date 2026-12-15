#!/usr/bin/env python3
"""
MPC-HC Win11 Local On-Device AI Pipeline (Windows x64: CUDA / Vulkan / CPU, zero MLX)
Stack:
  1. ASR Subtitles + Transcript: sherpa-onnx (parakeet-tdt-0.6b-v3 INT8 ONNX + Silero VAD)
  2. Subtitle Translation:       llama.cpp + Hy-MT2-1.8B / HY-MT1.5-1.8B (Q4_K_M GGUF)
  3. Auto Chapters / Timecodes:  llama.cpp + Qwen3.5-4B (Q4_K_M GGUF)
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import wave
import zipfile
from pathlib import Path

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
    "ru": "Russian",
    "en": "English",
    "uk": "Ukrainian",
    "de": "German",
    "fr": "French",
    "es": "Spanish",
    "zh": "Chinese",
    "ja": "Japanese",
}


def emit(tag: str, msg: str):
    print(f"{tag}:{msg}", flush=True)


def get_ai_dir() -> Path:
    base = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "MpcWin11" / "ai"
    base.mkdir(parents=True, exist_ok=True)
    return base


def download_file(url: str, dst: Path, label: str):
    if dst.exists() and dst.stat().st_size > 1024:
        return True
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_suffix(dst.suffix + ".part")
    emit("PROGRESS", f"5|Downloading {label}...")
    req = urllib.request.Request(url, headers={"User-Agent": "mpc-win11-ai/1.0"})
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
                    pct = int(done * 100 / total)
                    emit("PROGRESS", f"{min(pct, 99)}|Downloading {label} ({done // (1024*1024)}/{total // (1024*1024)} MB)")
        tmp.replace(dst)
        return True
    except Exception as exc:
        if tmp.exists():
            tmp.unlink(missing_ok=True)
        emit("WARN", f"Download failed for {label}: {exc}")
        return False


def ensure_parakeet_and_vad(ai_dir: Path):
    models_dir = ai_dir / "models"
    vad_path = models_dir / "silero_vad.onnx"
    parakeet_dir = models_dir / "sherpa-onnx-nemo-parakeet-tdt-0.6b-v3-int8"

    if not vad_path.exists():
        if not download_file(SILERO_VAD_URL, vad_path, "Silero VAD ONNX"):
            raise RuntimeError("Failed to download silero_vad.onnx")

    if not (parakeet_dir / "encoder.int8.onnx").exists():
        tar_path = models_dir / "parakeet-v3-int8.tar.bz2"
        if not download_file(PARAKEET_URL, tar_path, "Parakeet TDT 0.6B v3 INT8 ONNX"):
            raise RuntimeError("Failed to download Parakeet v3 INT8 ONNX")
        emit("PROGRESS", "20|Extracting Parakeet v3 INT8 ONNX...")
        with tarfile.open(tar_path, "r:bz2") as tf:
            tf.extractall(models_dir)
        tar_path.unlink(missing_ok=True)

    return parakeet_dir, vad_path


def ensure_llama_cli(ai_dir: Path, device: str) -> Path:
    bin_dir = ai_dir / "llama"
    for cand in (bin_dir / "llama-cli.exe", Path(shutil.which("llama-cli") or "")):
        if cand and cand.is_file():
            return cand

    emit("PROGRESS", "10|Fetching latest llama.cpp Windows x64 release...")
    req = urllib.request.Request(
        "https://api.github.com/repos/ggml-org/llama.cpp/releases/latest",
        headers={"User-Agent": "mpc-win11-ai/1.0", "Accept": "application/vnd.github+json"},
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        rel = json.loads(resp.read().decode("utf-8"))

    assets = rel.get("assets", [])
    want_patterns = (
        ["win-vulkan-x64.zip", "win-cuda", "win-cpu-x64.zip"]
        if device == "vulkan"
        else (["win-cuda", "win-vulkan-x64.zip", "win-cpu-x64.zip"] if device == "cuda" else ["win-cpu-x64.zip", "win-vulkan-x64.zip"])
    )
    chosen = None
    for pat in want_patterns:
        chosen = next((a for a in assets if pat in a["name"].lower() and a["name"].lower().endswith(".zip") and "cudart" not in a["name"].lower()), None)
        if chosen:
            break
    if not chosen:
        raise RuntimeError("No Windows x64 llama.cpp zip asset found in latest release.")

    zip_path = bin_dir / chosen["name"]
    if not download_file(chosen["browser_download_url"], zip_path, chosen["name"]):
        raise RuntimeError("Failed to download llama.cpp")
    with zipfile.ZipFile(zip_path, "r") as zf:
        zf.extractall(bin_dir)
    zip_path.unlink(missing_ok=True)

    found = list(bin_dir.rglob("llama-cli.exe"))
    if not found:
        raise RuntimeError("llama-cli.exe not found after extraction")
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


def extract_wav_16k(media_path: Path, wav_path: Path):
    emit("PROGRESS", "15|Extracting 16kHz mono audio...")
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg:
        subprocess.check_call(
            [ffmpeg, "-y", "-i", str(media_path), "-ac", "1", "-ar", "16000", "-f", "wav", str(wav_path)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        return
    raise RuntimeError("ffmpeg not found in PATH. Install ffmpeg (e.g. choco install ffmpeg -y) to extract audio.")


def fmt_srt_time(seconds: float) -> str:
    if seconds < 0:
        seconds = 0.0
    ms = int(round((seconds - int(seconds)) * 1000))
    total = int(seconds)
    h = total // 3600
    m = (total % 3600) // 60
    s = total % 60
    return f"{h:02d}:{m:02d}:{s:02d},{ms:03d}"


def fmt_hms(seconds: float) -> str:
    total = max(0, int(seconds))
    h = total // 3600
    m = (total % 3600) // 60
    s = total % 60
    return f"{h:02d}:{m:02d}:{s:02d}"


def run_asr(wav_path: Path, parakeet_dir: Path, vad_path: Path, device: str = "cpu"):
    try:
        import sherpa_onnx
        import numpy as np
    except ImportError:
        emit("PROGRESS", "25|Installing sherpa-onnx + numpy for ONNX ASR...")
        subprocess.check_call([sys.executable, "-m", "pip", "install", "-q", "sherpa-onnx", "numpy"])
        import sherpa_onnx
        import numpy as np

    emit("PROGRESS", "28|Loading Parakeet TDT 0.6B v3 INT8 + Silero VAD...")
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

    vad_cfg = sherpa_onnx.VadModelConfig()
    vad_cfg.silero_vad.model = str(vad_path)
    vad_cfg.silero_vad.threshold = 0.35
    vad_cfg.silero_vad.min_silence_duration = 0.4
    vad_cfg.silero_vad.min_speech_duration = 0.25
    vad_cfg.silero_vad.max_speech_duration = 12.0
    vad_cfg.sample_rate = 16000
    vad = sherpa_onnx.VoiceActivityDetector(vad_cfg, buffer_size_in_seconds=60)

    emit("PROGRESS", "32|Scanning speech segments (Silero VAD)...")
    with wave.open(str(wav_path), "rb") as wf:
        raw = wf.readframes(wf.getnframes())
    samples = np.frombuffer(raw, dtype=np.int16).astype(np.float32) / 32768.0
    total_dur = len(samples) / 16000.0

    win = vad_cfg.silero_vad.window_size
    speech_chunks = []
    idx = 0
    while idx < len(samples):
        chunk = samples[idx : idx + win]
        if len(chunk) < win:
            chunk = np.pad(chunk, (0, win - len(chunk)))
        vad.accept_waveform(chunk)
        idx += win
        while not vad.empty():
            seg = vad.front
            speech_chunks.append((seg.start / 16000.0, (seg.start + len(seg.samples)) / 16000.0, seg.samples))
            vad.pop()
    vad.flush()
    while not vad.empty():
        seg = vad.front
        speech_chunks.append((seg.start / 16000.0, (seg.start + len(seg.samples)) / 16000.0, seg.samples))
        vad.pop()

    total_chunks = len(speech_chunks)
    if total_chunks == 0:
        return []

    emit("PROGRESS", f"35|Transcribing {total_chunks} speech segments ({provider.upper()}, {threads} threads)...")
    segments = []
    batch_size = 8
    for i in range(0, total_chunks, batch_size):
        batch = speech_chunks[i : i + batch_size]
        streams = []
        for _, _, seg_samples in batch:
            s = recognizer.create_stream()
            s.accept_waveform(16000, seg_samples)
            streams.append(s)
        if streams:
            recognizer.decode_streams(streams)
            for (st, en, _), s in zip(batch, streams):
                txt = s.result.text.strip()
                if txt:
                    segments.append((st, en, txt))
        done = min(i + batch_size, total_chunks)
        pct = 35 + int(20 * done / total_chunks)
        cur_time = fmt_hms(batch[-1][1])
        emit("PROGRESS", f"{pct}|ASR {int(done * 100 / total_chunks)}% ({done}/{total_chunks} segments, {cur_time} / {fmt_hms(total_dur)})")

    return segments


def write_srt(segments, out_path: Path):
    lines = []
    for i, (st, en, txt) in enumerate(segments, 1):
        lines.append(f"{i}\n{fmt_srt_time(st)} --> {fmt_srt_time(en)}\n{txt}\n")
    out_path.write_text("\n".join(lines), encoding="utf-8")


def write_transcript(segments, out_path: Path):
    out_path.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"[{fmt_hms(st)}] {txt}" for st, _, txt in segments]
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def run_llama_prompt(llama_cli: Path, model_path: Path, prompt: str, device: str, max_tokens: int = 1024) -> str:
    ngl = "0" if device == "cpu" else "99"
    cmd = [
        str(llama_cli),
        "-m", str(model_path),
        "-ngl", ngl,
        "-n", str(max_tokens),
        "--temp", "0.2",
        "-no-cnv",
        "--log-disable",
        "-p", prompt,
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300)
    out = res.stdout or ""
    if out.startswith(prompt):
        out = out[len(prompt):]
    return out.strip()


def translate_segments(segments, target_lang: str, llama_cli: Path, model_path: Path, device: str):
    lang_name = LANG_NAMES.get(target_lang, target_lang)
    translated = []
    batch_size = 12
    for start in range(0, len(segments), batch_size):
        batch = segments[start : start + batch_size]
        pct = 55 + int(25 * start / max(1, len(segments)))
        emit("PROGRESS", f"{pct}|Translating subtitles to {lang_name} ({start}/{len(segments)})...")
        numbered = "\n".join(f"{i+1}. {seg[2]}" for i, seg in enumerate(batch))
        prompt = (
            f"Translate the following numbered subtitle lines into natural {lang_name}. "
            f"Keep exact numbering (1., 2., ...), one line per item, no explanations:\n\n{numbered}\n\nTranslation:\n"
        )
        raw = run_llama_prompt(llama_cli, model_path, prompt, device, max_tokens=1024)
        parsed = {}
        for line in raw.splitlines():
            m = re.match(r"^\s*(\d+)[\.\)\:]\s*(.+)$", line.strip())
            if m:
                parsed[int(m.group(1))] = m.group(2).strip()
        for i, (st, en, orig) in enumerate(batch):
            translated.append((st, en, parsed.get(i + 1, orig)))
    return translated


def generate_chapters(segments, target_lang: str, llama_cli: Path, model_path: Path, device: str):
    emit("PROGRESS", "85|Generating AI chapters / timecodes (Qwen3.5-4B)...")
    lang_name = LANG_NAMES.get(target_lang, target_lang)
    transcript_sample = "\n".join(f"[{fmt_hms(st)}] {txt}" for st, _, txt in segments[:180])
    prompt = (
        f"Create 5 to 12 concise video chapters in {lang_name} from this timestamped transcript. "
        f"Output strictly one chapter per line in format HH:MM:SS Chapter Title, no markdown:\n\n{transcript_sample}\n\nChapters:\n"
    )
    raw = run_llama_prompt(llama_cli, model_path, prompt, device, max_tokens=512)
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
        ensure_parakeet_and_vad(ai_dir)
        ensure_llama_cli(ai_dir, args.device)
        ensure_gguf(ai_dir, HYMT_URLS, "Hy-MT2-1.8B Q4_K_M")
        ensure_gguf(ai_dir, QWEN_URLS, "Qwen3.5-4B Q4_K_M")
        emit("PROGRESS", "100|All AI models ready.")
        return

    media_path = Path(args.input)
    if not media_path.is_file():
        emit("ERROR", f"Media file not found: {media_path}")
        sys.exit(1)

    segments = []
    if args.asr or args.translate or args.chapters or args.transcript:
        parakeet_dir, vad_path = ensure_parakeet_and_vad(ai_dir)
        with tempfile.TemporaryDirectory() as td:
            wav_path = Path(td) / "audio16k.wav"
            extract_wav_16k(media_path, wav_path)
            segments = run_asr(wav_path, parakeet_dir, vad_path, args.device)

    if not segments:
        emit("ERROR", "No speech segments detected.")
        sys.exit(2)

    base_srt = media_path.with_suffix(".srt")
    write_srt(segments, base_srt)
    emit("SUBTITLE", str(base_srt))

    if args.transcript:
        tr_dir = Path(args.transcript_dir) if args.transcript_dir else media_path.parent
        tr_path = tr_dir / f"{media_path.stem}.transcript.txt"
        write_transcript(segments, tr_path)
        emit("TRANSCRIPT", str(tr_path))

    if args.translate:
        llama_cli = ensure_llama_cli(ai_dir, args.device)
        hymt_model = ensure_gguf(ai_dir, HYMT_URLS, "Hy-MT2-1.8B Q4_K_M")
        tr_segments = translate_segments(segments, args.target_lang, llama_cli, hymt_model, args.device)
        tr_srt = media_path.with_name(f"{media_path.stem}.{args.target_lang}.srt")
        write_srt(tr_segments, tr_srt)
        emit("SUBTITLE", str(tr_srt))

    if args.chapters:
        llama_cli = ensure_llama_cli(ai_dir, args.device)
        qwen_model = ensure_gguf(ai_dir, QWEN_URLS, "Qwen3.5-4B Q4_K_M")
        chapters = generate_chapters(segments, args.target_lang, llama_cli, qwen_model, args.device)
        if chapters:
            ch_path = media_path.with_name(f"{media_path.stem}.chapters.txt")
            ch_lines = [f"{fmt_hms(sec)} {title}" for sec, title in chapters]
            ch_path.write_text("\n".join(ch_lines) + "\n", encoding="utf-8")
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
