#!/usr/bin/env python3
"""
MPC-HC Win11 High-Speed Local AI Pipeline (Windows x64: CUDA 13.5 / Vulkan / CPU)
- Primary ASR: Parakeet TDT 0.6B v3 FP16 ONNX (onnx-asr + onnxruntime-gpu) with split-enc / unified batched-TDT CUDA decoder (~315x RT on RTX 4060 Laptop)
- Fallback ASR: Silero VAD + Parakeet TDT 0.6B v3 INT8 ONNX (sherpa-onnx, 4 threads tuned for hybrid P/E CPUs)
- Instant ffmpeg container seeking (-ss before -i) + background producer thread overlapping decode with GPU inference
- Local llama-server.exe (CUDA 13.5 + Flash Attention + native Qwen3.5 draft-mtp speculative decoding, Vulkan/CPU fallback)
- Structured file logging (<LOCALAPPDATA>/MpcWin11/ai/logs/ai_pipeline.log + llama-server.log)
"""

import argparse
import hashlib
import platform
import json
import os
import queue
import re
import shutil
import socket
import subprocess
import sys
import tarfile
import threading
import time
import urllib.error
import urllib.request
import zipfile
from collections import deque
from datetime import datetime, timezone
from pathlib import Path

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
if hasattr(sys.stderr, "reconfigure"):
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

# Ignore Windows HTTP_PROXY/HTTPS_PROXY for 127.0.0.1 llama-server traffic.
LOCAL_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))

PARAKEET_URL = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-nemo-parakeet-tdt-0.6b-v3-int8.tar.bz2"
SILERO_VAD_URL = "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/silero_vad.onnx"

PARAKEET_FP16_BASE = "https://huggingface.co/istupakov/parakeet-tdt-0.6b-v3-onnx/resolve/main/"
PARAKEET_FP16_FILES = {
    "encoder-model.fp16.onnx": (1393389769, "ad144c3745d9f87b6832e8e6cff0dc39f38d6f46e75989cc4c1229e8df235bd9"),
    "decoder_joint-model.fp16.onnx": (72520894, "71908bef686a06e9be1c75479cc9137bd577709ad1384bd197e432c1dc1da583"),
    "nemo128.onnx": (138778, "52a876971ab68a567d3654ae5790234601146ca2808381204e00fdc5b99a3c07"),
    "vocab.txt": (93939, "d58544679ea4bc6ac563d1f545eb7d474bd6cfa467f0a6e2c1dc1c7d37e3c35d"),
    "config.json": (221, "eaab520009b972fb278a2ecdadb80661031aac7d14cda8b23b6a89eefe1ddd1c"),
}

HYMT_URLS = [
    # Apache-2.0 only (removed HY-MT1.5 due to Tencent Hunyuan Community License EU/UK/KR exclusions)
    ("Hy-MT2-1.8B-Q4_K_M.gguf", "https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/Hy-MT2-1.8B-Q4_K_M.gguf", "dc5f44fcf1fa496ee7ad725982c0c8c553a4de00259b53af84c4b89fb0c06699"),
]
QWEN_URLS = [
    ("Qwen3.5-4B-Q4_K_M.gguf", "https://huggingface.co/bartowski/Qwen_Qwen3.5-4B-GGUF/resolve/main/Qwen_Qwen3.5-4B-Q4_K_M.gguf", "13c16f426047e2de38cd075bdade4a7bcbc8c774384876f677740cda65f8a983"),
    ("Qwen3.5-4B-Q4_K_M.gguf", "https://huggingface.co/unsloth/Qwen3.5-4B-GGUF/resolve/main/Qwen3.5-4B-Q4_K_M.gguf", "00fe7986ff5f6b463e62455821146049db6f9313603938a70800d1fb69ef11a4"),
]
SILERO_VAD_SHA256 = "9e2449e1087496d8d4caba907f23e0bd3f78d91fa552479bb9c23ac09cbb1fd6"
PARAKEET_TAR_SHA256 = "a2bc508667e1016024d4a335627c1f3d866a0b9e70a2279fed299b18e756e3d1"
PARAKEET_FILES_SHA256 = {
    "encoder.int8.onnx": "269c3819b33395c9a85b68afa6378d76cb52ccb2f38cb9e657285c23e0a1ebe8",
    "decoder.int8.onnx": "0222a86147299d4dee90edf95b6d13827edb42ad8b7c9cf0b2582f030937c0b5",
    "joiner.int8.onnx": "cbd02f3696e9944970111fb439d9c3fd365a80374565f13f2b9c7007d253fc98",
    "tokens.txt": "d58544679ea4bc6ac563d1f545eb7d474bd6cfa467f0a6e2c1dc1c7d37e3c35d",
}
LANG_NAMES = {
    "ru": "Russian", "en": "English", "uk": "Ukrainian", "de": "German",
    "fr": "French", "es": "Spanish", "zh": "Chinese", "ja": "Japanese",
}

PINNED_PIP_PACKAGES = ["sherpa-onnx==2.0.4", "numpy==2.5.4"]
PINNED_GPU_ASR_PACKAGES = ["onnxruntime-gpu==1.32.0", "onnx-asr==0.13.0", "nvidia-cudnn-cu13==9.29.0.40"]

IS_ARM64 = platform.machine().lower() in ("arm64", "aarch64")

LLAMA_PINNED_ASSETS_X64 = {
    "cuda": (
        "llama-b13335-bin-win-cuda-13.5-x64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/llama-b13335-bin-win-cuda-13.5-x64.zip",
        "90eb424837f9bf18a95d35f2d3484b24351b0590e0b508ccb75f1be3d205c23c",
    ),
    "cudart": (
        "cudart-llama-bin-win-cuda-13.5-x64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/cudart-llama-bin-win-cuda-13.5-x64.zip",
        "c2bf4cc202bfbaaa7a0b75f5082457c3811326947bb216059b72839d844e9cba",
    ),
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

LLAMA_PINNED_ASSETS_ARM64 = {
    "cuda": (
        "llama-b13335-bin-win-cuda-13.5-arm64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/llama-b13335-bin-win-cuda-13.5-arm64.zip",
        "34502990748631733cefa445cf1ec25530c54de0f031cd8e6aedd14e6fc864e0",
    ),
    "cudart": (
        "cudart-llama-bin-win-cuda-13.5-arm64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/cudart-llama-bin-win-cuda-13.5-arm64.zip",
        "f89e7b2457f627d052dd99f42205ddfd01964454809754cdc649cffc74320dca",
    ),
    "vulkan": (
        "llama-b13335-bin-win-vulkan-arm64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/llama-b13335-bin-win-vulkan-arm64.zip",
        "781bd1f6e7d79cbfc8d0f6359e8e781b9da235dce3172700c8630de85b802ff7",
    ),
    "cpu": (
        "llama-b13335-bin-win-cpu-arm64.zip",
        "https://github.com/ggml-org/llama.cpp/releases/download/b13335/llama-b13335-bin-win-cpu-arm64.zip",
        "a38d5f738a0a05be7d322c6a908bbca154d547b359e37ae60a7338943d41ac67",
    ),
}

LLAMA_PINNED_ASSETS = LLAMA_PINNED_ASSETS_ARM64 if IS_ARM64 else LLAMA_PINNED_ASSETS_X64

_LOG_LOCK = threading.Lock()
_LOG_FILE: Path | None = None
_MAX_LOG_BYTES = 2 * 1024 * 1024
_DLL_DIR_HANDLES = []
_CUDA_DLLS_READY = False


def get_ai_dir() -> Path:
    base = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "MpcWin11" / "ai"
    base.mkdir(parents=True, exist_ok=True)
    return base


def get_logs_dir() -> Path:
    logs = get_ai_dir() / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    return logs


def _write_log(level: str, msg: str):
    global _LOG_FILE
    try:
        with _LOG_LOCK:
            if _LOG_FILE is None:
                _LOG_FILE = get_logs_dir() / "ai_pipeline.log"
            if _LOG_FILE.exists() and _LOG_FILE.stat().st_size > _MAX_LOG_BYTES:
                bak = _LOG_FILE.with_name(_LOG_FILE.name + ".1")
                if bak.exists():
                    bak.unlink(missing_ok=True)
                _LOG_FILE.replace(bak)
            ts = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z"
            with open(_LOG_FILE, "a", encoding="utf-8", errors="replace") as f:
                f.write(f"{ts} [{level}] {msg}\n")
    except Exception:
        pass


def emit(tag: str, msg: str):
    clean = str(msg).replace("\r", " ").replace("\n", " ")
    _write_log(tag, clean)
    print(f"{tag}:{clean}", flush=True)


def _configure_cuda_dll_paths(ai_dir: Path):
    """Expose bundled CUDA 13.5 + pip cuDNN 9 DLL directories to onnxruntime-gpu on Windows."""
    global _CUDA_DLLS_READY
    if _CUDA_DLLS_READY or os.name != "nt":
        return
    dirs: list[Path] = []
    llama_cuda = ai_dir / "llama-cuda"
    if llama_cuda.is_dir():
        dirs.append(llama_cuda)
    try:
        import site
        roots = [Path(p) for p in site.getsitepackages()]
        try:
            roots.append(Path(site.getusersitepackages()))
        except Exception:
            pass
        for sp in roots:
            nv = sp / "nvidia"
            if nv.is_dir():
                for sub in ("cudnn/bin", "cuda_runtime/bin", "cublas/bin", "cufft/bin"):
                    p = nv / sub
                    if p.is_dir():
                        dirs.append(p)
    except Exception:
        pass

    seen = set()
    added = []
    for d in dirs:
        s = str(d.resolve())
        if s.lower() in seen:
            continue
        seen.add(s.lower())
        added.append(s)
        if hasattr(os, "add_dll_directory"):
            try:
                _DLL_DIR_HANDLES.append(os.add_dll_directory(s))
            except Exception:
                pass
    if added:
        os.environ["PATH"] = os.pathsep.join(added) + os.pathsep + os.environ.get("PATH", "")
    _CUDA_DLLS_READY = True


def normalize_lang_code(lang: str) -> str:
    code = (lang or "en").strip().lower().replace("_", "-")
    if "-" in code:
        code = code.split("-", 1)[0]
    code = re.sub(r"[^a-z]", "", code)
    return code or "en"


def strip_thinking_blocks(text: str) -> str:
    if not text:
        return ""
    cleaned = re.sub(r"<think>[\s\S]*?</think>", "", text, flags=re.IGNORECASE)
    if "<think>" in cleaned.lower():
        idx = cleaned.lower().find("<think>")
        cleaned = cleaned[:idx]
    return cleaned.strip()


def atomic_replace(tmp: Path, dst: Path, retries: int = 8, delay: float = 0.05):
    last_err = None
    for attempt in range(retries):
        try:
            tmp.replace(dst)
            return
        except PermissionError as exc:
            last_err = exc
            time.sleep(delay * (attempt + 1))
        except OSError as exc:
            if getattr(exc, "winerror", None) in (5, 32):
                last_err = exc
                time.sleep(delay * (attempt + 1))
            else:
                raise
    tmp.unlink(missing_ok=True)
    if last_err:
        raise last_err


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


def verify_file_cached(path: Path, expected_sha256: str, force_rehash: bool = False) -> bool:
    if not path.is_file() or path.stat().st_size == 0:
        return False
    expected = expected_sha256.lower()
    st = path.stat()
    cache_file = path.with_name(path.name + ".verified.json")
    if not force_rehash and cache_file.is_file():
        try:
            meta = json.loads(cache_file.read_text(encoding="utf-8"))
            if (
                meta.get("size") == st.st_size
                and meta.get("mtime_ns") == st.st_mtime_ns
                and str(meta.get("sha256", "")).lower() == expected
            ):
                return True
        except Exception:
            pass
    actual = compute_sha256(path)
    if actual != expected:
        cache_file.unlink(missing_ok=True)
        return False
    try:
        cache_file.write_text(
            json.dumps({"size": st.st_size, "mtime_ns": st.st_mtime_ns, "sha256": actual}),
            encoding="utf-8",
        )
    except Exception:
        pass
    return True


def download_file(
    url: str,
    dst: Path,
    label: str,
    expected_sha256: str = "",
    max_bytes: int = 0,
    force_rehash: bool = False,
) -> bool:
    if dst.exists() and dst.stat().st_size > 0:
        if expected_sha256:
            if verify_file_cached(dst, expected_sha256, force_rehash=force_rehash):
                return True
            emit("WARN", f"Cached file failed SHA256 check, re-downloading: {dst.name}")
            dst.unlink(missing_ok=True)
        elif dst.stat().st_size > 1024:
            return True
    dst.parent.mkdir(parents=True, exist_ok=True)
    tmp = dst.with_name(dst.name + f".{os.getpid()}.part")
    if not str(url).lower().startswith("https://"):
        raise RuntimeError(f"Blocked non-HTTPS download URL for {label}: {url}")
    last_exc = None
    for attempt in range(1, 4):
        emit("PROGRESS", f"5|Downloading {label} (attempt {attempt}/3)...")
        req = urllib.request.Request(url, headers={"User-Agent": "lightgate-player-ai/1.1"})
        try:
            with urllib.request.urlopen(req, timeout=90) as resp, open(tmp, "wb") as f:
                final_url = str(resp.geturl() or url)
                if not final_url.lower().startswith("https://"):
                    raise RuntimeError(f"Blocked non-HTTPS redirect for {label}: {final_url}")
                total = int(resp.headers.get("Content-Length", "0") or 0)
                if max_bytes and total > max_bytes:
                    raise RuntimeError(f"Download size {total} exceeds limit {max_bytes} for {label}")
                done = 0
                last_pct = -1
                while True:
                    chunk = resp.read(1024 * 256)
                    if not chunk:
                        break
                    f.write(chunk)
                    done += len(chunk)
                    if max_bytes and done > max_bytes:
                        raise RuntimeError(f"Download exceeded size limit {max_bytes} for {label}")
                    if total > 0:
                        pct = min(99, int(done * 100 / total))
                        if pct != last_pct and (pct % 5 == 0 or done == total):
                            last_pct = pct
                            emit("PROGRESS", f"{pct}|Downloading {label} ({done // (1024*1024)}/{total // (1024*1024)} MB)")
                if total > 0 and done != total:
                    raise RuntimeError(f"Truncated download for {label}: got {done} of {total} bytes")
            if expected_sha256:
                verify_sha256(tmp, expected_sha256, label)
            atomic_replace(tmp, dst)
            if expected_sha256:
                verify_file_cached(dst, expected_sha256, force_rehash=False)
            return True
        except Exception as exc:
            last_exc = exc
            if tmp.exists():
                tmp.unlink(missing_ok=True)
            _write_log("WARN", f"Download attempt {attempt}/3 failed for {label}: {exc}")
            if attempt < 3:
                time.sleep(2 * attempt)
    emit("WARN", f"Download failed for {label}: {last_exc}")
    return False


def _is_within_dir(base: str, target: str) -> bool:
    try:
        return os.path.commonpath([base, target]) == base
    except ValueError:
        return False


def safe_extract_tar(tar_path: Path, dest_dir: Path, max_total_bytes: int = 4 * 1024 * 1024 * 1024):
    base = os.path.realpath(dest_dir)
    with tarfile.open(tar_path, "r:bz2") as tf:
        members = tf.getmembers()
        if len(members) > 10000:
            raise RuntimeError("Blocked tar archive with too many entries")
        total_size = 0
        for member in members:
            if member.issym() or member.islnk() or member.isdev() or member.isfifo():
                raise RuntimeError(f"Blocked unsafe tar entry (link/device/fifo): {member.name}")
            target = os.path.abspath(os.path.join(base, member.name))
            if not _is_within_dir(base, target):
                raise RuntimeError(f"Blocked path traversal in tar archive: {member.name}")
            if member.isfile():
                total_size += member.size
                if total_size > max_total_bytes:
                    raise RuntimeError(f"Blocked tar archive exceeding unpacked size limit {max_total_bytes}")
        if sys.version_info >= (3, 12):
            tf.extractall(dest_dir, filter="data")
        else:
            tf.extractall(dest_dir)


def safe_extract_zip(zip_path: Path, dest_dir: Path, max_total_bytes: int = 2 * 1024 * 1024 * 1024):
    base = os.path.realpath(dest_dir)
    with zipfile.ZipFile(zip_path, "r") as zf:
        members = zf.infolist()
        if len(members) > 10000:
            raise RuntimeError("Blocked zip archive with too many entries")
        total_size = sum(m.file_size for m in members if not m.is_dir())
        if total_size > max_total_bytes:
            raise RuntimeError(f"Blocked zip archive exceeding unpacked size limit {max_total_bytes}")
        for member in members:
            target = os.path.abspath(os.path.join(base, member.filename))
            if not _is_within_dir(base, target):
                raise RuntimeError(f"Blocked Zip Slip traversal in archive: {member.filename}")
            zf.extract(member, dest_dir)


def ensure_parakeet_fp16(ai_dir: Path, force_rehash: bool = False) -> Path:
    dest = ai_dir / "models" / "parakeet-tdt-0.6b-v3-fp16"
    dest.mkdir(parents=True, exist_ok=True)
    for fname, (expected_size, expected_sha) in PARAKEET_FP16_FILES.items():
        fpath = dest / fname
        if not verify_file_cached(fpath, expected_sha, force_rehash=force_rehash):
            if not download_file(
                PARAKEET_FP16_BASE + fname,
                fpath,
                f"Parakeet FP16 {fname}",
                expected_sha256=expected_sha,
                max_bytes=max(1024 * 1024, expected_size + 1024 * 1024),
                force_rehash=force_rehash,
            ):
                raise RuntimeError(f"Failed to download or verify {fname}")
    return dest


def parakeet_fp16_ready(ai_dir: Path) -> bool:
    dest = ai_dir / "models" / "parakeet-tdt-0.6b-v3-fp16"
    if not dest.is_dir():
        return False
    for fname, (expected_size, _) in PARAKEET_FP16_FILES.items():
        p = dest / fname
        if not p.is_file() or p.stat().st_size != expected_size:
            return False
    return True


def ensure_parakeet_and_vad(ai_dir: Path, force_rehash: bool = False):
    models_dir = ai_dir / "models"
    vad_path = models_dir / "silero_vad.onnx"
    parakeet_dir = models_dir / "sherpa-onnx-nemo-parakeet-tdt-0.6b-v3-int8"
    if not download_file(
        SILERO_VAD_URL, vad_path, "Silero VAD ONNX",
        expected_sha256=SILERO_VAD_SHA256, max_bytes=8 * 1024 * 1024, force_rehash=force_rehash
    ):
        raise RuntimeError("Failed to download or verify silero_vad.onnx")

    def parakeet_ok(rehash: bool) -> bool:
        for fname, expected in PARAKEET_FILES_SHA256.items():
            if not verify_file_cached(parakeet_dir / fname, expected, force_rehash=rehash):
                return False
        return True

    if not parakeet_ok(force_rehash):
        tar_path = models_dir / "parakeet-v3-int8.tar.bz2"
        if not download_file(
            PARAKEET_URL, tar_path, "Parakeet TDT 0.6B v3 INT8 ONNX",
            expected_sha256=PARAKEET_TAR_SHA256, max_bytes=1024 * 1024 * 1024, force_rehash=force_rehash
        ):
            raise RuntimeError("Failed to download or verify Parakeet v3 INT8 ONNX")
        emit("PROGRESS", "15|Extracting Parakeet v3 INT8 ONNX...")
        safe_extract_tar(tar_path, models_dir, max_total_bytes=4 * 1024 * 1024 * 1024)
        tar_path.unlink(missing_ok=True)
        if not parakeet_ok(True):
            for fname in PARAKEET_FILES_SHA256:
                (parakeet_dir / fname).unlink(missing_ok=True)
            raise RuntimeError("Parakeet model files failed SHA256 verification after extraction")
    return parakeet_dir, vad_path


def _llama_dlls_present(exe_dir: Path, backend_key: str) -> bool:
    required = ["ggml.dll", "llama.dll"]
    if backend_key == "vulkan":
        required.append("ggml-vulkan.dll")
    elif backend_key == "cuda":
        required.extend(["ggml-cuda.dll", "cublas64_13.dll", "cublasLt64_13.dll", "cudart64_13.dll"])
    return all((exe_dir / dll).is_file() and (exe_dir / dll).stat().st_size > 1024 for dll in required)


def ensure_llama_bin(ai_dir: Path, device: str, exe_name: str = "llama-server.exe", force_rehash: bool = False) -> tuple[Path, str]:
    if device == "cpu":
        key = "cpu"
        bin_dir = ai_dir / "llama-cpu"
        # Legacy install location fallback
        if not bin_dir.is_dir() and (ai_dir / "llama").is_dir():
            bin_dir = ai_dir / "llama"
    elif device == "cuda" or (device != "cpu" and (ai_dir / "llama-cuda" / exe_name).is_file()):
        key = "cuda"
        bin_dir = ai_dir / "llama-cuda"
    else:
        key = "vulkan"
        bin_dir = ai_dir / "llama"

    if bin_dir.is_dir():
        for found in bin_dir.rglob(exe_name):
            if not found.is_file():
                continue
            if not _llama_dlls_present(found.parent, key):
                continue
            sidecar = found.parent / (found.name + ".sha256")
            if sidecar.exists():
                expected = sidecar.read_text(encoding="utf-8").strip().lower()
                if verify_file_cached(found, expected, force_rehash=force_rehash):
                    return found, key
                emit("WARN", f"{key} llama-server.exe hash mismatch, re-downloading")
                found.unlink(missing_ok=True)
                sidecar.unlink(missing_ok=True)
                break
            emit("WARN", f"{key} llama-server.exe missing .sha256 sidecar; re-downloading pinned archive")
            found.unlink(missing_ok=True)
            break

    bin_dir.mkdir(parents=True, exist_ok=True)
    if key == "cuda":
        for asset_key in ("cuda", "cudart"):
            asset_name, download_url, expected_sha256 = LLAMA_PINNED_ASSETS[asset_key]
            zip_path = bin_dir / asset_name
            emit("PROGRESS", f"10|Downloading pinned llama.cpp ({asset_name})...")
            if not download_file(download_url, zip_path, asset_name, expected_sha256=expected_sha256, max_bytes=768 * 1024 * 1024):
                raise RuntimeError(f"Failed to download or verify SHA256 for {asset_name}")
            safe_extract_zip(zip_path, bin_dir)
            zip_path.unlink(missing_ok=True)
    else:
        asset_name, download_url, expected_sha256 = LLAMA_PINNED_ASSETS[key]
        zip_path = bin_dir / asset_name
        emit("PROGRESS", f"10|Downloading pinned llama.cpp ({asset_name})...")
        if not download_file(download_url, zip_path, asset_name, expected_sha256=expected_sha256, max_bytes=256 * 1024 * 1024):
            raise RuntimeError(f"Failed to download or verify SHA256 for {asset_name}")
        safe_extract_zip(zip_path, bin_dir)
        zip_path.unlink(missing_ok=True)

    found = list(bin_dir.rglob(exe_name))
    if not found:
        raise RuntimeError(f"{exe_name} not found after extraction")
    exe_path = found[0]
    sidecar = exe_path.parent / (exe_path.name + ".sha256")
    sidecar.write_text(compute_sha256(exe_path) + "\n", encoding="utf-8")
    return exe_path, key


def ensure_gguf(ai_dir: Path, candidates, label: str, force_rehash: bool = False) -> Path:
    models_dir = ai_dir / "models"
    for fname, url, expected_sha256 in candidates:
        p = models_dir / fname
        if download_file(
            url, p, label,
            expected_sha256=expected_sha256, max_bytes=4 * 1024 * 1024 * 1024, force_rehash=force_rehash
        ):
            return p
    raise RuntimeError(f"Failed to download or verify {label} GGUF model.")


def fmt_srt_time(seconds: float) -> str:
    total_ms = int(round(max(0.0, seconds) * 1000.0))
    total, ms = divmod(total_ms, 1000)
    return f"{total // 3600:02d}:{(total % 3600) // 60:02d}:{total % 60:02d},{ms:03d}"


def fmt_hms(seconds: float) -> str:
    total = max(0, int(seconds))
    return f"{total // 3600:02d}:{(total % 3600) // 60:02d}:{total % 60:02d}"


def parse_srt_file(srt_path: Path):
    if not srt_path.is_file():
        return []
    text = srt_path.read_text(encoding="utf-8", errors="replace")
    segments = []
    time_re = re.compile(r"(\d{2}):(\d{2}):(\d{2})[,.](\d{3})\s*-->\s*(\d{2}):(\d{2}):(\d{2})[,.](\d{3})")
    for block in re.split(r"\r?\n\s*\r?\n", text.strip()):
        lines = [ln.strip() for ln in block.splitlines() if ln.strip()]
        if len(lines) < 2:
            continue
        t_idx = 1 if time_re.search(lines[1]) else (0 if time_re.search(lines[0]) else -1)
        if t_idx < 0:
            continue
        m = time_re.search(lines[t_idx])
        if not m:
            continue
        st = int(m.group(1)) * 3600 + int(m.group(2)) * 60 + int(m.group(3)) + int(m.group(4)) / 1000.0
        en = int(m.group(5)) * 3600 + int(m.group(6)) * 60 + int(m.group(7)) + int(m.group(8)) / 1000.0
        body = " ".join(lines[t_idx + 1 :]).strip()
        if body:
            segments.append((st, en, body))
    return segments


def write_srt_atomic(segments, out_path: Path):
    if len(segments) > 1 and any(segments[i][0] > segments[i + 1][0] for i in range(len(segments) - 1)):
        ordered = sorted(segments, key=lambda x: x[0])
    else:
        ordered = segments
    lines = [f"{i}\n{fmt_srt_time(st)} --> {fmt_srt_time(en)}\n{txt}\n" for i, (st, en, txt) in enumerate(ordered, 1)]
    tmp = out_path.with_name(out_path.name + f".{os.getpid()}.tmp")
    tmp.write_text("\n".join(lines), encoding="utf-8")
    atomic_replace(tmp, out_path)


def write_transcript(segments, out_path: Path):
    out_path.parent.mkdir(parents=True, exist_ok=True)
    ordered = sorted(segments, key=lambda x: x[0])
    tmp = out_path.with_name(out_path.name + f".{os.getpid()}.tmp")
    tmp.write_text("\n".join(f"[{fmt_hms(st)}] {txt}" for st, _, txt in ordered) + "\n", encoding="utf-8")
    atomic_replace(tmp, out_path)


def _tail_file(path: Path, max_bytes: int = 1800) -> str:
    try:
        if not path.is_file():
            return ""
        data = path.read_bytes()
        if len(data) > max_bytes:
            data = data[-max_bytes:]
        return data.decode("utf-8", errors="replace").strip().replace("\r", " ").replace("\n", " | ")
    except Exception:
        return ""


class LlamaServerSession:
    """Fast local llama-server.exe with CUDA 13.5, Flash Attention, and optional native Qwen3.5 draft-mtp."""

    def __init__(self, server_exe: Path, model_path: Path, backend_key: str, use_mtp: bool = False):
        self.server_exe = server_exe
        self.model_path = model_path
        self.backend_key = backend_key
        self.use_mtp = use_mtp and ("qwen3.5" in model_path.name.lower())
        self.port = 0
        self.proc = None
        self.log_path = get_logs_dir() / "llama-server.log"
        self._log_file = None

    def __enter__(self):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
            s.bind(("127.0.0.1", 0))
            self.port = s.getsockname()[1]

        ngl = "0" if self.backend_key == "cpu" else "99"
        cmd = [
            str(self.server_exe),
            "-m", str(self.model_path),
            "-ngl", ngl,
            "--host", "127.0.0.1",
            "--port", str(self.port),
            "-np", "1",
            "-c", "8192",
            "-fa", "on",
            "--jinja",
            "--reasoning", "off",
            "--reasoning-budget", "0",
        ]
        if self.use_mtp and self.backend_key == "cuda":
            cmd += ["--spec-type", "draft-mtp", "--spec-draft-n-max", "5"]
        self._log_file = open(self.log_path, "w", encoding="utf-8", errors="replace")
        self._log_file.write(f"CMD: {' '.join(cmd)}\n")
        self._log_file.flush()

        _write_log("INFO", f"Starting llama-server ({self.backend_key}, mtp={self.use_mtp}, port={self.port}): {self.model_path.name}")
        self.proc = subprocess.Popen(
            cmd,
            stdout=self._log_file,
            stderr=subprocess.STDOUT,
            cwd=str(self.server_exe.parent),
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
        )
        try:
            health_url = f"http://127.0.0.1:{self.port}/health"
            deadline = time.monotonic() + 90.0
            while time.monotonic() < deadline:
                rc = self.proc.poll()
                if rc is not None:
                    self._close_log()
                    tail = _tail_file(self.log_path)
                    raise RuntimeError(f"llama-server exited (code {rc}): {tail or 'no log output'}")
                try:
                    with LOCAL_OPENER.open(health_url, timeout=1.5) as r:
                        if r.status == 200:
                            return self
                except urllib.error.HTTPError as he:
                    if he.code != 503:
                        _write_log("WARN", f"llama-server /health HTTP {he.code}")
                except Exception:
                    pass
                time.sleep(0.08)
            tail = _tail_file(self.log_path)
            raise RuntimeError(f"llama-server startup timed out after 90s: {tail or 'no log output'}")
        except Exception:
            self.__exit__()
            raise

    def complete(self, prompt: str, max_tokens: int = 1024, temperature: float = 0.1) -> tuple[str, str]:
        payload = json.dumps({
            "messages": [{"role": "user", "content": prompt}],
            "temperature": temperature,
            "max_tokens": max_tokens,
            "stream": False,
            "cache_prompt": True,
            "chat_template_kwargs": {"enable_thinking": False},
        }).encode("utf-8")
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.port}/v1/chat/completions",
            data=payload,
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        try:
            with LOCAL_OPENER.open(req, timeout=180) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="replace"))
        except urllib.error.HTTPError as he:
            detail = ""
            try:
                detail = he.read().decode("utf-8", errors="replace").strip()
            except Exception:
                pass
            raise RuntimeError(f"llama-server HTTP {he.code}: {detail or he.reason}") from he
        choice = data["choices"][0]
        tim = data.get("timings") or {}
        if tim:
            _write_log(
                "PERF",
                f"llama pp={tim.get('prompt_per_second', 0):.1f}t/s tg={tim.get('predicted_per_second', 0):.1f}t/s "
                f"n_p={tim.get('prompt_n', 0)} n_g={tim.get('predicted_n', 0)}",
            )
        msg = choice.get("message", {})
        raw_content = (msg.get("content") or "").strip()
        reasoning = (msg.get("reasoning_content") or "").strip()
        finish = str(choice.get("finish_reason") or "")
        cleaned = strip_thinking_blocks(raw_content)
        if not cleaned and reasoning:
            emit("WARN", f"Model returned only reasoning content (finish_reason={finish})")
        elif finish == "length":
            emit("WARN", f"Model output hit max_tokens={max_tokens} (may be truncated)")
        return cleaned, finish

    def _close_log(self):
        if self._log_file:
            try:
                self._log_file.close()
            except Exception:
                pass
            self._log_file = None

    def __exit__(self, *_):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=3)
            except Exception:
                self.proc.kill()
                try:
                    self.proc.wait(timeout=3)
                except Exception:
                    pass
        self._close_log()


def run_llama_with_fallback(ai_dir: Path, device: str, model_path: Path, fn, use_mtp: bool = False):
    candidates = []
    if device == "cpu":
        candidates = [("cpu", False)]
    else:
        if device == "cuda" or (ai_dir / "llama-cuda" / "llama-server.exe").is_file():
            if use_mtp and "qwen3.5" in model_path.name.lower():
                candidates.append(("cuda", True))
            candidates.append(("cuda", False))
        candidates.append(("vulkan", False))
        candidates.append(("cpu", False))

    last_exc = None
    for idx, (backend, mtp_flag) in enumerate(candidates):
        try:
            server_exe, backend_key = ensure_llama_bin(ai_dir, backend, "llama-server.exe")
            with LlamaServerSession(server_exe, model_path, backend_key, use_mtp=mtp_flag) as srv:
                return fn(srv, backend_key)
        except Exception as exc:
            last_exc = exc
            if "HTTP 400" in str(exc):
                raise
            if idx + 1 < len(candidates):
                nxt_b, nxt_m = candidates[idx + 1]
                emit("WARN", f"llama-server ({backend}, mtp={mtp_flag}) failed ({exc}); retrying ({nxt_b}, mtp={nxt_m})...")
    raise last_exc


def tokens_to_srt_cues(tokens: list[str], timestamps: list[float], chunk_offset: float, chunk_dur: float):
    """Group TDT token-level timestamps into readable sentence/clause SRT cues."""
    if not tokens or not timestamps:
        return []
    words = []
    cur_text = ""
    cur_start = 0.0
    # Also skip literal "<unk>" tokens so stray OOV markers never leak into subtitles/chapters.
    for tok, ts in zip(tokens, timestamps):
        if tok == "<unk>":
            continue
        if tok.startswith("\u2581") or tok.startswith(" "):
            piece = tok.lstrip("\u2581 ")
            if cur_text:
                words.append((cur_start, cur_text))
            cur_text = piece
            cur_start = float(ts)
        else:
            if not cur_text:
                cur_start = float(ts)
            cur_text += tok
    if cur_text:
        words.append((cur_start, cur_text))
    if not words:
        return []

    cues = []
    buf_words = []
    cue_start = words[0][0]
    for idx, (ws, wt) in enumerate(words):
        next_ws = words[idx + 1][0] if idx + 1 < len(words) else min(chunk_dur, ws + 0.8)
        gap = next_ws - ws
        buf_words.append(wt)
        joined = " ".join(buf_words).strip()
        dur = next_ws - cue_start
        is_sent_end = bool(wt) and wt[-1] in ".!?"
        should_split = (
            idx == len(words) - 1
            or (is_sent_end and (len(joined) >= 24 or dur >= 1.2))
            or gap >= 0.75
            or len(joined) >= 115
            or dur >= 6.5
        )
        if should_split and joined:
            st_sec = chunk_offset + max(0.0, cue_start)
            en_sec = chunk_offset + max(cue_start + 0.35, min(chunk_dur, next_ws))
            cues.append((st_sec, en_sec, joined))
            buf_words = []
            if idx + 1 < len(words):
                cue_start = words[idx + 1][0]
    return cues


def stream_fast_fp16_cuda_asr(
    media_path: Path,
    fp16_dir: Path,
    base_srt: Path,
    ai_dir: Path,
    start_sec: float = 0.0,
    audio_stream_idx: int = -1,
):
    """High-speed FP16 CUDA Parakeet TDT 0.6B v3 with split-enc / unified batched-TDT decoder (~315x RT)."""
    import numpy as np
    _configure_cuda_dll_paths(ai_dir)
    import onnxruntime as ort
    import onnx_asr

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg not found in PATH. Install via: winget install Gyan.FFmpeg")

    t_load0 = time.perf_counter()
    so = ort.SessionOptions()
    so.log_severity_level = 3
    so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL

    model = onnx_asr.load_model(
        "nemo-parakeet-tdt-0.6b-v3",
        path=str(fp16_dir),
        quantization="fp16",
        providers=[("CUDAExecutionProvider", {"cudnn_conv_algo_search": "HEURISTIC"})],
        sess_options=so,
    )
    asr = model.asr
    active_providers = asr._encoder.get_providers()
    if "CUDAExecutionProvider" not in active_providers:
        raise RuntimeError(f"CUDAExecutionProvider inactive (got {active_providers})")

    vocab = asr._vocab
    vocab_size = asr._vocab_size
    blank_idx = asr._blank_idx
    max_tps = asr._max_tokens_per_step
    durations = asr.config.get("durations", [0, 1, 2, 3, 4])
    shapes = {x.name: x.shape for x in asr._decoder_joint.get_inputs()}
    s1_l, s1_h = shapes["input_states_1"][0], shapes["input_states_1"][2]
    s2_l, s2_h = shapes["input_states_2"][0], shapes["input_states_2"][2]

    t_load = time.perf_counter() - t_load0
    _write_log("INFO", f"Parakeet FP16 CUDA loaded in {t_load:.2f}s (providers={active_providers})")
    emit("PROGRESS", f"12|Parakeet FP16 CUDA ready ({t_load:.1f}s), streaming from {fmt_hms(start_sec)}...")

    sr = 16000
    chunk_sec = 20
    first_chunk_sec = 15
    chunk_samples = chunk_sec * sr
    enc_bs_state = [15]
    dec_bs_max = 30
    segments: list[tuple[float, float, str]] = []
    t_total0 = time.perf_counter()
    audio_secs_total = 0.0

    def decode_chunks_batched(batch_items: list[tuple[float, np.ndarray]]):
        """Encode in safe sub-batches of enc_bs, then run one unified batched TDT greedy loop."""
        if not batch_items:
            return []
        nonlocal audio_secs_total
        B = len(batch_items)
        audio_secs_total += sum(len(a) / float(sr) for _, a in batch_items)

        while True:
            enc_bs = min(enc_bs_state[0], B)
            try:
                enc_list = []
                lens_list = []
                max_t = 0
                for i in range(0, B, enc_bs):
                    sub = [a for _, a in batch_items[i : i + enc_bs]]
                    ml = max(len(c) for c in sub)
                    wl = np.array([len(c) for c in sub], dtype=np.int64)
                    wb = np.zeros((len(sub), ml), dtype=np.float32)
                    for k, c in enumerate(sub):
                        wb[k, : len(c)] = c
                    feats, fl = asr._preprocessor(wb, wl)
                    eo, el = asr._encoder.run(
                        ["outputs", "encoded_lengths"],
                        {"audio_signal": feats, "length": fl},
                    )
                    max_t = max(max_t, int(eo.shape[2]))
                    enc_list.append(eo)
                    lens_list.extend(el.tolist())
                break
            except Exception as exc:
                if enc_bs_state[0] > 4 and ("out of memory" in str(exc).lower() or "allocate" in str(exc).lower()):
                    enc_bs_state[0] = max(4, enc_bs_state[0] // 2)
                    emit("WARN", f"CUDA VRAM tight; shrinking ASR encoder batch to {enc_bs_state[0]}")
                    continue
                raise

        D = int(enc_list[0].shape[1])
        enc_all = np.zeros((B, D, max_t), dtype=enc_list[0].dtype)
        off = 0
        for eo in enc_list:
            n_sub = eo.shape[0]
            enc_all[off : off + n_sub, :, : eo.shape[2]] = eo
            off += n_sub

        t_idx = np.zeros(B, dtype=np.int64)
        tokens_out = [[] for _ in range(B)]
        stamps_out = [[] for _ in range(B)]
        last_tok = np.full(B, blank_idx, dtype=np.int32)
        emitted = np.zeros(B, dtype=np.int32)
        s1 = np.zeros((s1_l, B, s1_h), dtype=np.float32)
        s2 = np.zeros((s2_l, B, s2_h), dtype=np.float32)
        active = np.arange(B, dtype=np.int32)
        ar_full = active
        tlen_full = np.ones((B,), dtype=np.int32)
        tgt_buf_full = np.empty((B, 1), dtype=np.int32)

        while len(active) > 0:
            n = len(active)
            if n == B:
                enc_in = np.ascontiguousarray(enc_all[ar_full, :, t_idx][:, :, np.newaxis])
                tgt_buf_full[:, 0] = last_tok
                tgt_in = tgt_buf_full
                tlen_in = tlen_full
                s1_in = s1
                s2_in = s2
            else:
                enc_in = np.ascontiguousarray(enc_all[active, :, t_idx[active]][:, :, np.newaxis])
                tgt_in = last_tok[active].reshape(n, 1)
                tlen_in = np.ones((n,), dtype=np.int32)
                s1_in = s1[:, active, :].copy()
                s2_in = s2[:, active, :].copy()

            out, ns1, ns2 = asr._decoder_joint.run(
                ["outputs", "output_states_1", "output_states_2"],
                {
                    "encoder_outputs": enc_in,
                    "targets": tgt_in,
                    "target_length": tlen_in,
                    "input_states_1": s1_in,
                    "input_states_2": s2_in,
                },
            )
            logits = out.reshape(n, -1)
            toks = logits[:, :vocab_size].argmax(axis=1)
            durs = logits[:, vocab_size:].argmax(axis=1)
            keep = []
            for j in range(n):
                i = int(active[j])
                tok = int(toks[j])
                step = int(durations[int(durs[j])])
                if tok != blank_idx:
                    tokens_out[i].append(tok)
                    stamps_out[i].append(int(t_idx[i]))
                    last_tok[i] = tok
                    s1[:, i, :] = ns1[:, j, :]
                    s2[:, i, :] = ns2[:, j, :]
                    emitted[i] += 1
                if step > 0:
                    t_idx[i] += step
                    emitted[i] = 0
                elif tok == blank_idx or emitted[i] >= max_tps:
                    t_idx[i] += 1
                    emitted[i] = 0
                if t_idx[i] < lens_list[i]:
                    keep.append(i)
            active = np.array(keep, dtype=np.int32)

        cues = []
        for i, (c_off, arr) in enumerate(batch_items):
            tok_strs = [vocab[t] for t in tokens_out[i]]
            ts_sec = [f * 0.08 for f in stamps_out[i]]
            cues.extend(tokens_to_srt_cues(tok_strs, ts_sec, c_off, len(arr) / float(sr)))
        return cues

    def process_range(offset_sec: float, duration_limit: float = 0.0, quick_first: bool = False):
        # Input seeking (-ss BEFORE -i) is ~0.2s even at 36:35 instead of decoding the entire prefix.
        ff_cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"]
        if offset_sec > 0.0:
            ff_cmd += ["-ss", f"{offset_sec:.3f}"]
        ff_cmd += ["-i", str(media_path)]
        if duration_limit > 0.0:
            ff_cmd += ["-t", f"{duration_limit:.3f}"]
        if audio_stream_idx >= 0:
            ff_cmd += ["-map", f"0:a:{audio_stream_idx}"]
        else:
            ff_cmd += ["-map", "0:a:0?"]
        ff_cmd += ["-vn", "-sn", "-dn", "-ac", "1", "-ar", str(sr), "-f", "s16le", "pipe:1"]

        ff_err_lines: deque[str] = deque(maxlen=25)
        proc = subprocess.Popen(
            ff_cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=1024 * 1024 * 4,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
        )
        q: queue.Queue = queue.Queue(maxsize=4)
        sentinel = object()

        def drain_stderr():
            try:
                assert proc.stderr is not None
                for raw_line in proc.stderr:
                    line = raw_line.decode("utf-8", errors="replace").strip()
                    if line:
                        ff_err_lines.append(line)
                        _write_log("FFMPEG", line)
            except Exception:
                pass

        def read_exact(stream, n_bytes: int) -> bytes:
            parts = []
            got = 0
            while got < n_bytes:
                blk = stream.read(n_bytes - got)
                if not blk:
                    break
                parts.append(blk)
                got += len(blk)
            return b"".join(parts)

        def producer():
            cur_off = offset_sec
            first = quick_first
            try:
                assert proc.stdout is not None
                while True:
                    batch = []
                    target_n = 1 if first else dec_bs_max
                    for _ in range(target_n):
                        c_samples = first_chunk_sec * sr if first else chunk_samples
                        raw = read_exact(proc.stdout, c_samples * 2)
                        first = False
                        valid_len = (len(raw) // 2) * 2
                        if valid_len < 3200:  # < 0.1s trailing
                            break
                        arr = np.frombuffer(raw[:valid_len], dtype=np.int16).astype(np.float32) * (1.0 / 32768.0)
                        batch.append((cur_off, arr))
                        cur_off += len(arr) / float(sr)
                        if valid_len < c_samples * 2:
                            break
                    if not batch:
                        break
                    q.put(batch)
            finally:
                q.put(sentinel)

        err_t = threading.Thread(target=drain_stderr, daemon=True)
        prod_t = threading.Thread(target=producer, daemon=True)
        err_t.start()
        prod_t.start()

        try:
            while True:
                item = q.get()
                if item is sentinel:
                    break
                new_cues = decode_chunks_batched(item)
                if new_cues:
                    segments.extend(new_cues)
                    write_srt_atomic(segments, base_srt)
                    emit("SUBTITLE_LIVE", str(base_srt))
                    elapsed = max(0.01, time.perf_counter() - t_total0)
                    rtfx = audio_secs_total / elapsed
                    emit(
                        "PROGRESS",
                        f"50|Live subtitles: {len(segments)} lines (at {fmt_hms(segments[-1][1])}, {rtfx:.0f}x RT GPU)",
                    )
        finally:
            if proc.stdout:
                proc.stdout.close()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                try:
                    proc.wait(timeout=5)
                except Exception:
                    pass
            prod_t.join(timeout=2)
            err_t.join(timeout=2)

        if proc.returncode not in (0, None):
            err_summary = " | ".join(ff_err_lines) if ff_err_lines else f"exit code {proc.returncode}"
            raise RuntimeError(f"ffmpeg audio extraction failed: {err_summary}")
        if ff_err_lines and not segments:
            emit("WARN", f"ffmpeg stderr: {' | '.join(ff_err_lines)}")

    process_range(start_sec, quick_first=True)
    if start_sec > 5.0:
        process_range(0.0, start_sec, quick_first=False)

    elapsed_all = max(0.01, time.perf_counter() - t_total0)
    _write_log(
        "PERF",
        f"ASR FP16 CUDA done: {audio_secs_total:.1f}s audio in {elapsed_all:.2f}s ({audio_secs_total / elapsed_all:.1f}x RT, {len(segments)} cues)",
    )
    return sorted(segments, key=lambda x: x[0])


def stream_live_asr_cpu_fallback(
    media_path: Path,
    parakeet_dir: Path,
    vad_path: Path,
    base_srt: Path,
    start_sec: float = 0.0,
    audio_stream_idx: int = -1,
):
    """Fallback CPU ASR via sherpa-onnx INT8 tuned to 4 threads for hybrid P/E-core Intel CPUs."""
    try:
        import sherpa_onnx
        import numpy as np
    except ImportError:
        raise RuntimeError(
            "Missing Python packages 'sherpa-onnx' and 'numpy'. "
            "Run 'Setup AI Models' in Options or: pip install sherpa-onnx==2.0.4 numpy==2.5.4"
        )

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("ffmpeg not found in PATH. Install via: winget install Gyan.FFmpeg")

    # Benchmarked on i7-12650H (6P+4E): 4 threads is ~2x faster than 8 threads (avoids E-core barrier stalls).
    threads = min(4, max(2, (os.cpu_count() or 4) // 2))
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
    emit("PROGRESS", f"15|Live ASR streaming from {fmt_hms(start_sec)} (CPU fallback, {threads} threads)...")
    segments = []
    first_emitted = False

    def is_duplicate_segment(s_time: float, txt: str) -> bool:
        for existing_s, _, existing_t in segments:
            if abs(existing_s - s_time) < 0.4 and existing_t.strip().lower() == txt.strip().lower():
                return True
        return False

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

        ff_cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"]
        if offset_sec > 0.0:
            ff_cmd += ["-ss", f"{offset_sec:.3f}"]
        ff_cmd += ["-i", str(media_path)]
        if duration_limit > 0.0:
            ff_cmd += ["-t", f"{duration_limit:.3f}"]
        if audio_stream_idx >= 0:
            ff_cmd += ["-map", f"0:a:{audio_stream_idx}"]
        else:
            ff_cmd += ["-map", "0:a:0?"]
        ff_cmd += ["-vn", "-sn", "-dn", "-ac", "1", "-ar", "16000", "-f", "s16le", "pipe:1"]

        ff_err_lines: deque[str] = deque(maxlen=25)
        proc = subprocess.Popen(
            ff_cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
        )

        def drain_stderr():
            try:
                assert proc.stderr is not None
                for raw_line in proc.stderr:
                    line = raw_line.decode("utf-8", errors="replace").strip()
                    if line:
                        ff_err_lines.append(line)
                        _write_log("FFMPEG", line)
            except Exception:
                pass

        err_thread = threading.Thread(target=drain_stderr, daemon=True)
        err_thread.start()

        win = vad_cfg.silero_vad.window_size
        bytes_per_read = win * 2 * 16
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
                if txt and not is_duplicate_segment(s_time, txt):
                    segments.append((s_time, e_time, txt))
                    added += 1
            if added > 0:
                write_srt_atomic(segments, base_srt)
                emit("SUBTITLE_LIVE", str(base_srt))
                first_emitted = True
                emit("PROGRESS", f"50|Live subtitles: {len(segments)} lines (at {fmt_hms(segments[-1][1])})")

        try:
            assert proc.stdout is not None
            while True:
                raw = proc.stdout.read(bytes_per_read)
                if not raw:
                    break
                valid_len = (len(raw) // 2) * 2
                if valid_len == 0:
                    continue
                arr = np.frombuffer(raw[:valid_len], dtype=np.int16).astype(np.float32) * (1.0 / 32768.0)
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
                        if (not first_emitted and len(pending) >= 1) or len(pending) >= 8:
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
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                try:
                    proc.wait(timeout=5)
                except Exception:
                    pass
            err_thread.join(timeout=2)

        if proc.returncode not in (0, None):
            err_summary = " | ".join(ff_err_lines) if ff_err_lines else f"exit code {proc.returncode}"
            raise RuntimeError(f"ffmpeg audio extraction failed: {err_summary}")
        if ff_err_lines and not segments:
            emit("WARN", f"ffmpeg stderr: {' | '.join(ff_err_lines)}")

    process_range(start_sec)
    if start_sec > 5.0:
        process_range(0.0, start_sec)

    return sorted(segments, key=lambda x: x[0])


def run_asr(
    media_path: Path,
    ai_dir: Path,
    base_srt: Path,
    device: str,
    start_sec: float = 0.0,
    audio_stream_idx: int = -1,
):
    if device == "cuda" and not IS_ARM64:
        try:
            fp16_dir = ensure_parakeet_fp16(ai_dir)
            return stream_fast_fp16_cuda_asr(
                media_path, fp16_dir, base_srt, ai_dir,
                start_sec=start_sec, audio_stream_idx=audio_stream_idx,
            )
        except Exception as exc:
            emit("WARN", f"Fast FP16 CUDA ASR unavailable ({exc}); falling back to CPU INT8")
    parakeet_dir, vad_path = ensure_parakeet_and_vad(ai_dir)
    return stream_live_asr_cpu_fallback(
        media_path, parakeet_dir, vad_path, base_srt,
        start_sec=start_sec, audio_stream_idx=audio_stream_idx,
    )


def translate_segments_live(segments, target_lang: str, ai_dir: Path, model_path: Path, out_srt: Path, device: str):
    lang_name = LANG_NAMES.get(target_lang, target_lang)
    emit("PROGRESS", f"60|Loading Hy-MT2-1.8B ({'CPU' if device == 'cpu' else 'CUDA'})...")
    translated = []
    batch_size = 64
    fallback_count = 0

    def _run(srv: LlamaServerSession, backend_key: str):
        nonlocal fallback_count
        for start in range(0, len(segments), batch_size):
            batch = segments[start : start + batch_size]
            pct = 62 + int(23 * start / max(1, len(segments)))
            emit("PROGRESS", f"{pct}|Translating to {lang_name} ({start}/{len(segments)}, {backend_key.upper()})...")
            numbered = "\n".join(f"{i+1}. {seg[2]}" for i, seg in enumerate(batch))
            prompt = (
                f"Translate the following numbered subtitle lines into natural {lang_name}. "
                f"Keep exact numbering (1., 2., ...), one line per item, no explanations:\n\n{numbered}"
            )
            raw, _ = srv.complete(prompt, max_tokens=3072, temperature=0.1)
            parsed = {}
            for line in raw.splitlines():
                m = re.match(r"^\s*(\d+)[\.\)\:]\s*(.+)$", line.strip())
                if m:
                    parsed[int(m.group(1))] = m.group(2).strip()
            for i, (st, en, orig) in enumerate(batch):
                if (i + 1) in parsed:
                    translated.append((st, en, parsed[i + 1]))
                else:
                    fallback_count += 1
                    translated.append((st, en, orig))
            write_srt_atomic(translated, out_srt)
            emit("SUBTITLE_LIVE", str(out_srt))

    run_llama_with_fallback(ai_dir, device, model_path, _run, use_mtp=False)
    if fallback_count > 0:
        emit("WARN", f"Translation kept original text for {fallback_count}/{len(segments)} lines")
    return translated


def _probe_media_duration(media_path: Path | None) -> float:
    if not media_path or not media_path.is_file():
        return 0.0
    try:
        out = subprocess.check_output(
            [
                "ffprobe", "-v", "error", "-show_entries", "format=duration",
                "-of", "default=noprint_wrappers=1:nokey=1", str(media_path),
            ],
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=10,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        ).strip()
        val = float(out)
        return val if val > 0 else 0.0
    except Exception:
        return 0.0


def _extract_best_embedded_subtitles(media_path: Path | None, target_lang: str, work_dir: Path | None):
    """If the container already ships a full (non-forced) text subtitle track, extract it for typo-free chapter analysis."""
    if not media_path or not media_path.is_file():
        return None
    try:
        raw = subprocess.check_output(
            [
                "ffprobe", "-v", "error", "-select_streams", "s",
                "-show_entries", "stream=index,codec_name:stream_tags=language,title",
                "-of", "json", str(media_path),
            ],
            stderr=subprocess.DEVNULL,
            text=True,
            timeout=10,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        data = json.loads(raw)
        streams = data.get("streams", [])
    except Exception:
        return None

    lang_aliases = {
        "ru": {"ru", "rus", "russian"},
        "en": {"en", "eng", "english"},
        "uk": {"uk", "ukr", "ukrainian"},
        "de": {"de", "deu", "ger", "german"},
        "fr": {"fr", "fra", "fre", "french"},
        "es": {"es", "spa", "spanish"},
        "zh": {"zh", "zho", "chi", "chinese"},
        "ja": {"ja", "jpn", "japanese"},
    }
    wanted = lang_aliases.get(target_lang, {target_lang})
    text_codecs = {"subrip", "ass", "ssa", "webvtt", "mov_text"}
    best = None
    best_score = -1
    for st in streams:
        codec = str(st.get("codec_name", "")).lower()
        if codec not in text_codecs:
            continue
        tags = st.get("tags", {}) or {}
        title = str(tags.get("title", "")).lower()
        lang = str(tags.get("language", "")).lower()
        if "forced" in title or "sign" in title:
            continue
        score = 1
        if lang in wanted:
            score = 100
        elif lang in lang_aliases["en"]:
            score = 50
        if "full" in title:
            score += 5
        if score > best_score:
            best_score = score
            best = st
    if not best or best_score < 50:
        return None
    tmp_srt = (work_dir or media_path.parent) / f"._ch_src_{os.getpid()}.srt"
    try:
        subprocess.check_call(
            ["ffmpeg", "-y", "-v", "error", "-i", str(media_path), "-map", f"0:{best['index']}", str(tmp_srt)],
            stderr=subprocess.DEVNULL,
            timeout=20,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        segs = parse_srt_file(tmp_srt)
        # Filter out forum/credit spam single-line promos (< 0.1s or pure URLs)
        clean = [s for s in segs if s[2].strip() and "http://" not in s[2] and "https://" not in s[2]]
        if len(clean) >= 25:
            _write_log("INFO", f"Using embedded text subtitle stream #{best['index']} ({best.get('tags', {}).get('language', '?')}, {len(clean)} lines) for chapter accuracy")
            return clean
    except Exception as exc:
        _write_log("WARN", f"Embedded subtitle extract failed: {exc}")
    finally:
        try:
            tmp_srt.unlink(missing_ok=True)
        except Exception:
            pass
    return None


def _detect_black_transitions(media_path: Path | None, duration_sec: float, first_speech: float):
    """Ultra-fast keyframe-only blackdetect on opening/closing windows (~1.0-1.5s total)."""
    if not media_path or not media_path.is_file() or duration_sec < 600:
        return [], []
    pat = re.compile(r"black_start:([\d.]+)\s+black_end:([\d.]+)\s+black_duration:([\d.]+)")

    def _scan(ss: float, length: float):
        cmd = ["ffmpeg", "-hide_banner", "-nostats", "-skip_frame", "nokey"]
        if ss > 0:
            cmd += ["-ss", f"{ss:.2f}"]
        cmd += [
            "-t", f"{length:.2f}", "-i", str(media_path),
            "-map", "0:v:0", "-an", "-sn",
            "-vf", "scale=160:-2,blackdetect=d=0.4:pix_th=0.10",
            "-f", "null", "-",
        ]
        try:
            res = subprocess.run(
                cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                text=True, timeout=20, errors="replace",
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            hits = []
            for m in pat.finditer(res.stderr or ""):
                st = ss + float(m.group(1))
                en = ss + float(m.group(2))
                dur = float(m.group(3))
                hits.append((st, en, dur))
            return hits
        except Exception as exc:
            _write_log("WARN", f"blackdetect scan failed: {exc}")
            return []

    intro_win = min(240.0, max(150.0, first_speech + 30.0))
    intro_hits = _scan(0.0, intro_win)
    outro_start = max(0.0, duration_sec - 300.0)
    outro_hits = _scan(outro_start, duration_sec - outro_start)
    return intro_hits, outro_hits


def _build_scene_blocks(segments, duration_sec: float = 0.0, intro_end_hint: float = 0.0):
    """Group dialogue lines into real scene blocks split on silence gaps (zero orphaned mid-sentence timestamps)."""
    if not segments:
        return []
    clean_segs = []
    for st, en, txt in segments:
        t = re.sub(r"<[^>]+>", " ", txt)
        t = re.sub(r"\s+", " ", t).strip()
        # Strip HTML/forum credit watermarks and title cards often left in fan subs
        low = t.lower()
        if ("обсудить серию" in low or "на нашем форуме" in low or "переведено" in low or "озвучено" in low
                or ("сезон" in low and "серия" in low and len(t) <= 60)):
            continue
        if t:
            clean_segs.append((st, en, t))
    if not clean_segs:
        return []

    # 1) Split on real silence gaps (>= 12s for long episodes/movies, >= 6s otherwise)
    gap_thresh = 12.0 if (duration_sec >= 1200 or len(clean_segs) >= 250) else 6.0
    blocks = []
    cur = [clean_segs[0]]
    cur_gap_before = clean_segs[0][0]
    for prev, item in zip(clean_segs, clean_segs[1:]):
        gap = item[0] - prev[1]
        if gap < 0:
            gap = item[0] - prev[0]
        if gap >= gap_thresh:
            blocks.append({"start": cur[0][0], "end": cur[-1][1], "gap_before": cur_gap_before, "segs": cur})
            cur = [item]
            cur_gap_before = gap
        else:
            cur.append(item)
    blocks.append({"start": cur[0][0], "end": cur[-1][1], "gap_before": cur_gap_before, "segs": cur})

    # 2) Recursively split overly long blocks (> 180s) at their largest internal gap >= 4.0s
    #    so distinct back-to-back TV scenes (e.g. Castle Black -> Winterfell) get their own exact cut!
    changed = True
    while changed and len(blocks) < 40:
        changed = False
        new_blocks = []
        for b in blocks:
            segs = b["segs"]
            if (b["end"] - b["start"]) > 180.0 and len(segs) >= 12:
                best_i = -1
                best_gap = 0.0
                for i in range(4, len(segs) - 4):
                    g = segs[i][0] - segs[i - 1][1]
                    if g > best_gap:
                        best_gap = g
                        best_i = i
                if best_i > 0 and best_gap >= 4.0:
                    left = segs[:best_i]
                    right = segs[best_i:]
                    new_blocks.append({"start": left[0][0], "end": left[-1][1], "gap_before": b["gap_before"], "segs": left})
                    new_blocks.append({"start": right[0][0], "end": right[-1][1], "gap_before": best_gap, "segs": right})
                    changed = True
                    continue
            new_blocks.append(b)
        blocks = new_blocks

    # 3) Absorb tiny 1-2 line interjections (< 8s) into the nearest neighbor so we get clean, cohesive scenes
    merged = []
    for b in blocks:
        b_dur = b["end"] - b["start"]
        if merged and len(b["segs"]) <= 2 and b_dur < 8.0 and (b["start"] - merged[-1]["end"]) < 60.0:
            merged[-1]["end"] = b["end"]
            merged[-1]["segs"].extend(b["segs"])
        else:
            merged.append(b)
    blocks = merged

    # Target an ideal chapter count proportional to video length (~1 chapter per 3.5-4 min for long shows, 6-14 total)
    if duration_sec >= 600:
        max_blocks = max(10, min(14, int(round(duration_sec / 215.0))))
    else:
        max_blocks = 12
    while len(blocks) > max_blocks:
        # Merge the two adjacent blocks separated by the smallest silence gap (never losing real long scene cuts!)
        min_idx = min(range(1, len(blocks)), key=lambda i: blocks[i]["gap_before"])
        blocks[min_idx - 1]["end"] = blocks[min_idx]["end"]
        blocks[min_idx - 1]["segs"].extend(blocks[min_idx]["segs"])
        del blocks[min_idx]

    # Attach readable sequential IDs & compact key text preserving start + middle + end lines
    result = []
    per_block_budget = max(180, min(360, 12000 // max(1, len(blocks))))
    for i, b in enumerate(blocks, start=1):
        segs = b["segs"]
        # Pick representative lines: first 4, middle 2, last 2 (deduplicated in order)
        idxs = list(dict.fromkeys(
            list(range(min(4, len(segs))))
            + ([len(segs) // 2, min(len(segs) - 1, len(segs) // 2 + 1)] if len(segs) > 7 else [])
            + list(range(max(0, len(segs) - 2), len(segs)))
        ))
        joined = " | ".join(segs[j][2] for j in idxs)
        if len(joined) > per_block_budget:
            joined = joined[:per_block_budget].rsplit(" ", 1)[0] + "..."
        result.append({
            "id": f"B{i:02d}",
            "start": b["start"],
            "end": b["end"],
            "text": joined,
            "silent": False,
        })
    return result


def _parse_hms_to_sec(h_or_m: str, m_or_s: str, s_opt: str | None) -> int:
    if s_opt is not None:
        return int(h_or_m) * 3600 + int(m_or_s) * 60 + int(s_opt)
    return int(h_or_m) * 60 + int(m_or_s)


def _parse_chapters_and_skips(raw: str, max_video_sec: float = 0.0, scene_blocks: list | None = None):
    block_map = {b["id"].upper(): int(round(b["start"])) for b in (scene_blocks or [])}
    block_starts = sorted(set(int(round(b["start"])) for b in (scene_blocks or []) if not b.get("silent")))
    chapters = []
    seen_sec = set()
    skips = []
    ch_block_pat = re.compile(
        r"^\s*(?:CHAPTER\s+|[-*\u2022]\s*)?(B\d{2,3})\s*(?:[-:\|]\s*)?(.+)$",
        re.IGNORECASE,
    )
    ch_time_pat = re.compile(
        r"^\s*(?:CHAPTER\s+|[-*\u2022]\s*|\d+[\.\)]\s*)?\[?(\d{1,2}):(\d{2})(?::(\d{2}))?\]?\s*(?:[-:\|]\s*)?(.+)$",
        re.IGNORECASE,
    )
    skip_pat = re.compile(
        r"^\s*SKIP\s+(INTRO|SPONSOR|OUTRO|RECAP)\s+\[?(\d{1,2}):(\d{2})(?::(\d{2}))?\]?\s*[-to]+\s*\[?(\d{1,2}):(\d{2})(?::(\d{2}))?\]?\s*$",
        re.IGNORECASE,
    )
    min_spacing = 45 if max_video_sec >= 600 else 20

    for line in raw.splitlines():
        s = line.strip()
        if not s:
            continue
        sm = skip_pat.match(s)
        if sm:
            kind = sm.group(1).upper()
            st_sec = _parse_hms_to_sec(sm.group(2), sm.group(3), sm.group(4))
            en_sec = _parse_hms_to_sec(sm.group(5), sm.group(6), sm.group(7))
            dur = en_sec - st_sec
            if st_sec >= 0 and 15 <= dur <= 300 and (max_video_sec <= 0 or en_sec <= max_video_sec + 5):
                skips.append((st_sec, en_sec, kind))
            continue
        if s.upper().startswith("SKIP "):
            continue
        bm = ch_block_pat.match(s)
        if bm and bm.group(1).upper() in block_map:
            sec = block_map[bm.group(1).upper()]
            title = bm.group(2).strip(" -|:\t\"'")
            if title.upper() in {"SAME", "CONTINUE", "CONT", "ПРОДОЛЖЕНИЕ"} or title.startswith("="):
                continue
            if title and sec >= 0 and sec not in seen_sec:
                seen_sec.add(sec)
                chapters.append((sec, title))
            continue
        m = ch_time_pat.match(s)
        if not m:
            continue
        sec = _parse_hms_to_sec(m.group(1), m.group(2), m.group(3))
        title = m.group(4).strip(" -|:\t\"'")
        if title and sec >= 0 and (max_video_sec <= 0 or sec <= max_video_sec + 5):
            # Snap freeform timestamp to the closest real scene-block start within +-45s
            if block_starts:
                nearest = min(block_starts, key=lambda bs: abs(bs - sec))
                if abs(nearest - sec) <= 45:
                    sec = nearest
            if sec not in seen_sec:
                seen_sec.add(sec)
                chapters.append((sec, title))

    chapters.sort(key=lambda x: x[0])
    # Enforce minimum spacing so consecutive micro-segments never clutter the seekbar
    filtered_chapters = []
    for sec, title in chapters:
        if filtered_chapters and (sec - filtered_chapters[-1][0]) < min_spacing:
            continue
        filtered_chapters.append((sec, title))

    skips.sort(key=lambda x: x[0])
    merged_skips = []
    for st_sec, en_sec, kind in skips:
        if merged_skips and merged_skips[-1][2] == kind and st_sec <= merged_skips[-1][1] + 5:
            prev_st, prev_en, _ = merged_skips[-1]
            merged_skips[-1] = (prev_st, max(prev_en, en_sec), kind)
        else:
            merged_skips.append((st_sec, en_sec, kind))
    return filtered_chapters, merged_skips


def generate_chapters_fast(segments, target_lang: str, ai_dir: Path, model_path: Path, device: str,
                           media_path: Path | None = None, cache_dir: Path | None = None):
    lang_name = LANG_NAMES.get(target_lang, target_lang)
    emit("PROGRESS", f"88|Analyzing scenes & generating chapters (Qwen3.5-4B, {'CPU' if device == 'cpu' else 'CUDA+MTP'})...")

    duration_sec = _probe_media_duration(media_path)
    embedded = _extract_best_embedded_subtitles(media_path, target_lang, cache_dir)
    ch_segments = embedded if embedded else segments
    max_video_sec = max(duration_sec, max((en for _, en, _ in ch_segments), default=0.0))

    first_speech = ch_segments[0][0] if ch_segments else 0.0
    intro_blacks, outro_blacks = _detect_black_transitions(media_path, max_video_sec, first_speech)

    # Pick exact black-fade intro end (longest black >= 2s between 45s and first_speech+15s)
    detected_intro_end = 0.0
    for st, en, dur in intro_blacks:
        if st >= 45.0 and en <= max(first_speech + 20.0, 210.0) and dur >= 2.0:
            if en > detected_intro_end:
                detected_intro_end = st  # stop right when credits fade to black

    # Pick exact black-fade outro start (longest black >= 5s in last 200s)
    detected_outro_start = 0.0
    best_outro_dur = 0.0
    last_speech = ch_segments[-1][1] if ch_segments else 0.0
    for st, en, dur in outro_blacks:
        if st >= max_video_sec - 200.0 and st >= last_speech - 10.0 and dur >= 4.0:
            if dur > best_outro_dur:
                best_outro_dur = dur
                detected_outro_start = st

    scene_blocks = _build_scene_blocks(ch_segments, duration_sec=max_video_sec, intro_end_hint=detected_intro_end)
    block_lines = [
        f"[{b['id']} | {fmt_hms(b['start'])}-{fmt_hms(b['end'])}] {b['text']}"
        for b in scene_blocks
    ]
    sample = "\n".join(block_lines)

    hints = []
    if max_video_sec > 0:
        hints.append(f"Total video duration: {fmt_hms(max_video_sec)}.")
    if detected_intro_end >= 45.0:
        hints.append(f"Visual black fade detected near end of opening sequence at {fmt_hms(detected_intro_end)}.")
    if detected_outro_start > 0:
        hints.append(f"Visual black fade into end credits detected at {fmt_hms(detected_outro_start)}.")
    hints_text = ("\n".join(hints) + "\n") if hints else ""

    _write_log(
        "INFO",
        f"Chapters+Skips: {len(scene_blocks)} scene blocks, {len(sample)} chars, dur={fmt_hms(max_video_sec)}, "
        f"intro_fade={fmt_hms(detected_intro_end)}, outro_fade={fmt_hms(detected_outro_start)}, src={'embedded' if embedded else 'asr'}",
    )

    prompt = (
        f"Write ONE concise chapter title for EVERY sequential scene block below ({scene_blocks[0]['id']} to {scene_blocks[-1]['id']}).\n"
        f"{hints_text}"
        f"Rules:\n"
        f"1) Output EXACTLY ONE line per block in order: Bxx Short Title\n"
        f"2) Write every title in {lang_name}, 2 to 5 words.\n"
        f"3) Summarize ONLY what is explicitly stated in THAT block's dialogue lines.\n"
        f"4) NEVER copy placeholder words, and NEVER invent plot events or names not written in that block.\n"
        f"5) Optionally append SKIP lines ONLY for real intro/outro/recap/sponsor segments:\n"
        f"   SKIP INTRO HH:MM:SS-HH:MM:SS\n"
        f"   SKIP OUTRO HH:MM:SS-HH:MM:SS\n"
        f"   SKIP RECAP HH:MM:SS-HH:MM:SS\n"
        f"   SKIP SPONSOR HH:MM:SS-HH:MM:SS\n"
        f"Output ONLY Bxx lines and optional SKIP lines. No markdown, no explanations.\n\n{sample}"
    )

    def _run(srv: LlamaServerSession, _backend_key: str):
        raw, _ = srv.complete(prompt, max_tokens=800, temperature=0.0)
        _write_log("INFO", f"Raw chapters+skips output ({len(raw)} chars): {raw[:1600]}")
        return _parse_chapters_and_skips(raw, max_video_sec=max_video_sec, scene_blocks=scene_blocks)

    chapters, skips = run_llama_with_fallback(ai_dir, device, model_path, _run, use_mtp=True)

    # Guardrail: clamp AI INTRO skip to visual fade end so silent post-intro scenes are never skipped
    if detected_intro_end >= 45.0:
        fixed_skips = []
        has_intro = False
        for st_s, en_s, kind in skips:
            if kind == "INTRO":
                has_intro = True
                if st_s <= 15 and en_s > detected_intro_end + 15:
                    fixed_skips.append((0, int(round(detected_intro_end)), "INTRO"))
                else:
                    fixed_skips.append((st_s, en_s, kind))
            else:
                fixed_skips.append((st_s, en_s, kind))
        if not has_intro:
            fixed_skips.insert(0, (0, int(round(detected_intro_end)), "INTRO"))
        skips = fixed_skips

    if detected_outro_start > 0 and max_video_sec - detected_outro_start >= 25.0:
        has_outro = any(k == "OUTRO" for _, _, k in skips)
        if not has_outro:
            skips.append((int(round(detected_outro_start)), int(round(max_video_sec)), "OUTRO"))

    if not chapters:
        emit("WARN", "No chapters could be parsed from Qwen3.5-4B output (see ai_pipeline.log)")
    return chapters, skips


def detect_text_language(segments) -> str:
    """Lightweight script-based language check to avoid translating text into its own language."""
    sample = " ".join(seg[2] for seg in segments[:80])[:4000]
    if not sample:
        return ""
    cyr = sum(1 for ch in sample if "\u0400" <= ch <= "\u04ff")
    lat = sum(1 for ch in sample if ("a" <= ch.lower() <= "z") or ("\u00c0" <= ch <= "\u024f"))
    jp_kana = sum(1 for ch in sample if ("\u3040" <= ch <= "\u30ff"))
    cjk = sum(1 for ch in sample if "\u4e00" <= ch <= "\u9fff")
    total = cyr + lat + jp_kana + cjk
    if total == 0:
        return ""
    if jp_kana >= 4 and (jp_kana + cjk) / total > 0.35:
        return "ja"
    if cjk >= 4 and cjk / total > 0.35:
        return "zh"
    if cyr / total > 0.45:
        # Distinguish Ukrainian from Russian by Ukrainian-specific letters.
        uk_chars = sum(1 for ch in sample.lower() if ch in "іїєґ")
        return "uk" if uk_chars >= 3 else "ru"
    if lat / total > 0.45:
        lower = f" {sample.lower()} "
        de_hits = sum(lower.count(w) for w in (" der ", " die ", " das ", " und ", " ist ", " nicht "))
        fr_hits = sum(lower.count(w) for w in (" le ", " la ", " les ", " des ", " est ", " pas ", " que "))
        es_hits = sum(lower.count(w) for w in (" el ", " la ", " los ", " las ", " que ", " por ", " para "))
        en_hits = sum(lower.count(w) for w in (" the ", " and ", " that ", " with ", " this ", " you ", " not "))
        best = max(("en", en_hits), ("de", de_hits), ("fr", fr_hits), ("es", es_hits), key=lambda x: x[1])
        return best[0] if best[1] >= 2 else "en"
    return ""


def get_media_cache_dir(ai_dir: Path, media_path: Path) -> Path:
    """Compute FNV-1a 64-bit cache directory matching C++ MainWindow::GetAiMediaCacheDirectory."""
    try:
        resolved = str(media_path.resolve()).lower()
    except Exception:
        resolved = str(media_path).lower()
    try:
        fsize = media_path.stat().st_size
    except Exception:
        fsize = 0
    key_bytes = f"{resolved}|{fsize}".encode("utf-8", errors="replace")
    h = 14695981039346656037
    for b in key_bytes:
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    d = ai_dir / "cache" / f"{h:016x}"
    d.mkdir(parents=True, exist_ok=True)
    return d


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--setup-only", action="store_true")
    parser.add_argument("--input", type=str, default="")
    parser.add_argument("--start-sec", type=float, default=0.0)
    parser.add_argument("--audio-stream-idx", type=int, default=-1)
    parser.add_argument("--asr", action="store_true")
    parser.add_argument("--translate", action="store_true")
    parser.add_argument("--chapters", action="store_true")
    parser.add_argument("--transcript", action="store_true")
    parser.add_argument("--target-lang", type=str, default="ru")
    parser.add_argument("--device", type=str, default="cuda", choices=["cuda", "vulkan", "cpu"])
    parser.add_argument("--transcript-dir", type=str, default="")
    parser.add_argument("--cache-dir", type=str, default="")
    parser.add_argument("--save-beside", action="store_true")
    args = parser.parse_args()

    target_lang = normalize_lang_code(args.target_lang)
    ai_dir = get_ai_dir()
    _write_log(
        "INFO",
        f"Run start: setup={args.setup_only} asr={args.asr} tr={args.translate} ch={args.chapters} "
        f"txt={args.transcript} lang={target_lang} dev={args.device} start={args.start_sec:.1f}s input={args.input}",
    )

    if args.setup_only:
        script_dir = Path(__file__).resolve().parent
        core_req = script_dir / "requirements-ai-core.txt"
        gpu_req = script_dir / "requirements-ai-gpu.txt"
        try:
            import sherpa_onnx  # noqa: F401
            import numpy  # noqa: F401
        except ImportError:
            emit("PROGRESS", "5|Installing hash-pinned sherpa-onnx==2.0.4 and numpy==2.5.4...")
            if not core_req.is_file():
                raise RuntimeError(f"Missing hash-pinned requirements file: {core_req}")
            subprocess.check_call([sys.executable, "-m", "pip", "install", "--require-hashes", "--no-deps", "-r", str(core_req)])
        if args.device == "cuda" and not IS_ARM64:
            try:
                import onnx_asr  # noqa: F401
                import onnxruntime  # noqa: F401
            except ImportError:
                emit("PROGRESS", "8|Installing hash-pinned GPU ASR packages (onnxruntime-gpu, onnx-asr, cuDNN cu13)...")
                if not gpu_req.is_file():
                    raise RuntimeError(f"Missing hash-pinned requirements file: {gpu_req}")
                subprocess.check_call([sys.executable, "-m", "pip", "uninstall", "-y", "onnxruntime"])
                subprocess.check_call([sys.executable, "-m", "pip", "install", "--require-hashes", "--no-deps", "-r", str(gpu_req)])
            ensure_parakeet_fp16(ai_dir, force_rehash=False)
        elif IS_ARM64 and args.device == "cuda":
            emit("INFO", "Windows ARM64 detected: using CPU INT8 Parakeet ASR (onnxruntime-gpu has no win_arm64 wheel).")
        ensure_parakeet_and_vad(ai_dir, force_rehash=False)
        ensure_llama_bin(ai_dir, args.device, "llama-server.exe", force_rehash=False)
        ensure_gguf(ai_dir, HYMT_URLS, "Hy-MT2-1.8B Q4_K_M", force_rehash=False)
        ensure_gguf(ai_dir, QWEN_URLS, "Qwen3.5-4B Q4_K_M", force_rehash=False)
        emit("PROGRESS", "100|All AI models ready.")
        return

    media_path = Path(args.input)
    if not media_path.is_file():
        emit("ERROR", f"Media file not found: {media_path}")
        sys.exit(1)

    cache_dir = Path(args.cache_dir) if args.cache_dir else get_media_cache_dir(ai_dir, media_path)
    cache_dir.mkdir(parents=True, exist_ok=True)
    save_beside = bool(args.save_beside)

    legacy_srt = media_path.with_name(f"{media_path.stem}.ai.srt")
    cached_srt = cache_dir / "subtitles.ai.srt"
    base_srt = legacy_srt if save_beside else cached_srt
    reuse_srt = base_srt if base_srt.is_file() else (cached_srt if cached_srt.is_file() else (legacy_srt if legacy_srt.is_file() else base_srt))

    if args.asr or not reuse_srt.is_file():
        if not args.asr and not reuse_srt.is_file():
            emit("WARN", "No cached subtitles found; running fast ASR automatically first")
        segments = run_asr(
            media_path, ai_dir, base_srt, args.device,
            start_sec=args.start_sec, audio_stream_idx=args.audio_stream_idx,
        )
        if not segments:
            emit("ERROR", "No speech segments detected in audio track.")
            sys.exit(2)
        if not base_srt.is_file():
            write_srt_atomic(segments, base_srt)
        emit("SUBTITLE", str(base_srt))
    else:
        emit("PROGRESS", f"20|Using existing subtitles: {reuse_srt.name}")
        segments = parse_srt_file(reuse_srt)
        if not segments:
            emit("ERROR", f"Existing subtitle file is empty or unreadable: {reuse_srt.name}")
            sys.exit(2)
        emit("SUBTITLE", str(reuse_srt))

    if args.transcript:
        if args.transcript_dir:
            tr_dir = Path(args.transcript_dir)
            tr_path = tr_dir / f"{media_path.stem}.ai.transcript.txt"
        elif save_beside:
            tr_path = media_path.with_name(f"{media_path.stem}.ai.transcript.txt")
        else:
            tr_path = cache_dir / "transcript.ai.txt"
        write_transcript(segments, tr_path)
        emit("TRANSCRIPT", str(tr_path))

    if args.translate:
        detected_lang = detect_text_language(segments)
        tr_srt = (
            media_path.with_name(f"{media_path.stem}.ai.{target_lang}.srt")
            if save_beside
            else (cache_dir / f"subtitles.ai.{target_lang}.srt")
        )
        if detected_lang == target_lang:
            lang_name = LANG_NAMES.get(target_lang, target_lang)
            _write_log("INFO", f"Skipping translation: detected language '{detected_lang}' matches target '{target_lang}'")
            emit("PROGRESS", f"85|Already in {lang_name} ({target_lang}), skipping translation")
            if not save_beside and tr_srt.is_file():
                tr_srt.unlink(missing_ok=True)
        else:
            hymt_model = ensure_gguf(ai_dir, HYMT_URLS, "Hy-MT2-1.8B Q4_K_M")
            translate_segments_live(segments, target_lang, ai_dir, hymt_model, tr_srt, args.device)
            emit("SUBTITLE", str(tr_srt))

    if args.chapters:
        qwen_model = ensure_gguf(ai_dir, QWEN_URLS, "Qwen3.5-4B Q4_K_M")
        chapters, skips = generate_chapters_fast(
            segments, target_lang, ai_dir, qwen_model, args.device,
            media_path=media_path, cache_dir=cache_dir,
        )
        if chapters:
            ch_path = (
                media_path.with_name(f"{media_path.stem}.ai.chapters.txt")
                if save_beside
                else (cache_dir / "chapters.ai.txt")
            )
            ch_tmp = ch_path.with_name(ch_path.name + f".{os.getpid()}.tmp")
            ch_tmp.write_text("\n".join(f"{fmt_hms(s)} {t}" for s, t in chapters) + "\n", encoding="utf-8")
            atomic_replace(ch_tmp, ch_path)
            emit("CHAPTERS", str(ch_path))
            for sec, title in chapters:
                emit("CHAPTER", f"{sec}|{title}")
        if skips:
            sk_path = (
                media_path.with_name(f"{media_path.stem}.ai.skips.txt")
                if save_beside
                else (cache_dir / "skips.ai.txt")
            )
            sk_tmp = sk_path.with_name(sk_path.name + f".{os.getpid()}.tmp")
            sk_tmp.write_text("\n".join(f"{st} {en} {kind}" for st, en, kind in skips) + "\n", encoding="utf-8")
            atomic_replace(sk_tmp, sk_path)
            emit("SKIPS", str(sk_path))
            for st, en, kind in skips:
                emit("SKIP", f"{st}|{en}|{kind}")

    emit("PROGRESS", "100|Done")


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        emit("ERROR", str(exc))
        sys.exit(1)
