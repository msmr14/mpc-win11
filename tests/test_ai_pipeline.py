import importlib.util
import pathlib
import unittest

SCRIPT_PATH = pathlib.Path(__file__).resolve().parent.parent / "scripts" / "ai_pipeline.py"
SPEC = importlib.util.spec_from_file_location("ai_pipeline", SCRIPT_PATH)
ai = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(ai)


class TestAiPipelineHelpers(unittest.TestCase):
    def test_fmt_srt_time_rollover(self):
        # Regression test: rounding 0.9999s must roll over to 00:00:01,000 (not 00:00:00,1000)
        self.assertEqual(ai.fmt_srt_time(0.9999), "00:00:01,000")
        self.assertEqual(ai.fmt_srt_time(3661.25), "01:01:01,250")
        self.assertEqual(ai.fmt_srt_time(0.0), "00:00:00,000")

    def test_parse_hms_to_sec(self):
        self.assertEqual(ai._parse_hms_to_sec("01", "02", "03"), 3723)
        self.assertEqual(ai._parse_hms_to_sec("05", "30", None), 330)

    def test_build_scene_blocks_splits_and_filters_watermarks(self):
        segs = [
            (10.0, 14.0, "Hello everyone"),
            (15.0, 19.0, "Welcome to the show"),
            (20.0, 24.0, "Today we talk about software"),
            (50.0, 54.0, "Second scene starts here"),
            (55.0, 59.0, "More dialogue in scene two"),
            (60.0, 64.0, "Wrapping up scene two"),
            (100.0, 102.0, "Обсудить серию можно на нашем форуме."),
        ]
        blocks = ai._build_scene_blocks(segs, duration_sec=120.0)
        self.assertEqual(len(blocks), 2)
        self.assertEqual(blocks[0]["id"], "B01")
        self.assertAlmostEqual(blocks[0]["start"], 10.0)
        self.assertEqual(blocks[1]["id"], "B02")
        self.assertAlmostEqual(blocks[1]["start"], 50.0)
        self.assertNotIn("форуме", blocks[1]["text"].lower())

    def test_parse_chapters_and_skips_block_ids_and_same(self):
        blocks = [
            {"id": "B01", "start": 100.0, "end": 200.0, "text": "Opening", "silent": False},
            {"id": "B02", "start": 250.0, "end": 350.0, "text": "Still opening", "silent": False},
            {"id": "B03", "start": 400.0, "end": 550.0, "text": "Next scene", "silent": False},
        ]
        raw = "\n".join([
            "B01 Opening Scene",
            "B02 SAME",
            "B03 Next Scene",
            "SKIP INTRO 00:00:00-00:01:55",
            "SKIP OUTRO 00:09:00-00:09:50",
            "SKIP OUTRO 00:09:44-00:10:00",
        ])
        chapters, skips = ai._parse_chapters_and_skips(raw, max_video_sec=605.0, scene_blocks=blocks)
        self.assertEqual(chapters, [(100, "Opening Scene"), (400, "Next Scene")])
        self.assertEqual(skips, [(0, 115, "INTRO"), (540, 600, "OUTRO")])

    def test_parse_chapters_enforces_min_spacing_and_rejects_bad_skips(self):
        blocks = [
            {"id": "B01", "start": 60.0, "end": 70.0, "text": "A", "silent": False},
            {"id": "B02", "start": 75.0, "end": 90.0, "text": "B", "silent": False},
            {"id": "B03", "start": 200.0, "end": 240.0, "text": "C", "silent": False},
        ]
        raw = "\n".join([
            "B01 First",
            "B02 Too Close",
            "B03 Third",
            "SKIP INTRO 00:00:00-00:00:05",   # too short (<15s)
            "SKIP SPONSOR 00:05:00-00:20:00", # out of bounds
        ])
        chapters, skips = ai._parse_chapters_and_skips(raw, max_video_sec=700.0, scene_blocks=blocks)
        self.assertEqual(chapters, [(60, "First"), (200, "Third")])
        self.assertEqual(skips, [])

    def test_hymt_urls_apache2_only(self):
        # HY-MT1.5 (Tencent Hunyuan Community License) must not be present due to EU/UK/KR restrictions.
        names = [fname for fname, _, _ in ai.HYMT_URLS]
        self.assertTrue(len(names) >= 1)
        for fname in names:
            self.assertNotIn("1.5", fname)

    def test_run_llama_with_fallback_executes_without_nameerror(self):
        # Regression test: stray url/label check previously caused NameError on every call.
        from unittest import mock

        class DummyServer:
            def __init__(self, *args, **kwargs):
                pass
            def __enter__(self):
                return self
            def __exit__(self, *args):
                pass

        with mock.patch.object(ai, "ensure_llama_bin", return_value=(pathlib.Path("llama-server.exe"), "cpu")), \
             mock.patch.object(ai, "LlamaServerSession", DummyServer):
            out = ai.run_llama_with_fallback(
                pathlib.Path("."), "cpu", pathlib.Path("model.gguf"),
                lambda srv, key: f"ok:{key}", use_mtp=False
            )
        self.assertEqual(out, "ok:cpu")

    def test_cuda13_and_arm64_and_hash_pinned_requirements(self):
        self.assertTrue(any("nvidia-cudnn-cu13" in p for p in ai.PINNED_GPU_ASR_PACKAGES))
        self.assertFalse(any("cu12" in p for p in ai.PINNED_GPU_ASR_PACKAGES))
        for key in ("cuda", "cudart", "vulkan", "cpu"):
            self.assertIn(key, ai.LLAMA_PINNED_ASSETS_ARM64)
            fname, url, sha = ai.LLAMA_PINNED_ASSETS_ARM64[key]
            self.assertIn("arm64", fname)
            self.assertTrue(url.startswith("https://"))
            self.assertEqual(len(sha), 64)
        scripts_dir = pathlib.Path(__file__).resolve().parent.parent / "scripts"
        for req_name in ("requirements-ai-core.txt", "requirements-ai-gpu.txt"):
            txt = (scripts_dir / req_name).read_text(encoding="utf-8")
            self.assertIn("--hash=sha256:", txt)


if __name__ == "__main__":
    unittest.main()
