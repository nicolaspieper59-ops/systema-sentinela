import pathlib
import shutil
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
ENGINE = ROOT / "src" / "astro_engine.cpp"
SOFA_HEADERS = ROOT / "src" / "src"
DEPLOY = ROOT / ".github" / "workflows" / "deploy.yml"


class CppEngineSourceTests(unittest.TestCase):
    def test_native_syntax_against_tracked_sofa_headers(self):
        compiler = shutil.which("g++")
        if compiler is None:
            self.skipTest("g++ unavailable")

        with tempfile.TemporaryDirectory() as temp_dir:
            emscripten_dir = pathlib.Path(temp_dir) / "emscripten"
            emscripten_dir.mkdir()
            (emscripten_dir / "emscripten.h").write_text(
                "#pragma once\n#define EMSCRIPTEN_KEEPALIVE __attribute__((used))\n",
                encoding="utf-8",
            )
            result = subprocess.run(
                [
                    compiler,
                    "-std=c++17",
                    "-Wall",
                    "-Wextra",
                    "-I" + temp_dir,
                    "-I" + str(SOFA_HEADERS),
                    "-fsyntax-only",
                    str(ENGINE),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_native_engine_runtime_and_sofa_era_reference(self):
        gcc = shutil.which("gcc")
        compiler = shutil.which("g++")
        if gcc is None or compiler is None:
            self.skipTest("gcc/g++ unavailable")

        with tempfile.TemporaryDirectory() as temp_dir:
            temp_path = pathlib.Path(temp_dir)
            emscripten_dir = temp_path / "emscripten"
            emscripten_dir.mkdir()
            (emscripten_dir / "emscripten.h").write_text(
                "#pragma once\n#define EMSCRIPTEN_KEEPALIVE __attribute__((used))\n",
                encoding="utf-8",
            )

            sofa_sources = sorted(
                path for path in SOFA_HEADERS.glob("*.c") if path.name != "t_sofa_c.c"
            )
            compile_sofa = subprocess.run(
                [
                    gcc,
                    "-O0",
                    "-I" + str(SOFA_HEADERS),
                    "-c",
                    *(str(path) for path in sofa_sources),
                ],
                cwd=temp_dir,
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(compile_sofa.returncode, 0, compile_sofa.stderr)

            harness = temp_path / "engine_smoke.cpp"
            harness.write_text(
                f"""
#include <cmath>
#include <limits>
#include "{ENGINE}"

int main() {{
    const double timestamp = (2400000.5 + 54388.0 - 2440587.5) * 86400.0;
    if (std::abs(calculerERA(timestamp) - 0.4022837240028158102) > 1e-12) return 1;

    AstroInputParams input{{}};
    input.xICRF_km = UA_EN_KM;
    input.latDeg = 0.0;
    input.lonDeg = 0.0;
    input.altM = 0.0;
    input.eraRad = 0.0;
    input.timestampSec = 0.0;
    input.deltaTSeconds = 69.184;
    input.tempC = std::numeric_limits<double>::quiet_NaN();
    input.presHpa = std::numeric_limits<double>::quiet_NaN();
    input.humiditePct = std::numeric_limits<double>::quiet_NaN();
    input.corpsType = 1;

    AstroResult result{{}};
    calculerDepuisECEFStructure(&input, &result);
    if (!std::isfinite(result.azim) || !std::isfinite(result.elevGeom)) return 2;
    if (result.elevGeom < 89.0 || result.elevGeom > 90.0) return 3;
    if (!std::isfinite(result.distUA) || result.distUA < 0.99 || result.distUA > 1.0) return 4;

    input.latDeg = 91.0;
    calculerDepuisECEFStructure(&input, &result);
    if (result.visibiliteCode != 0) return 5;
    return 0;
}}
""",
                encoding="utf-8",
            )
            sofa_objects = sorted(str(path) for path in temp_path.glob("*.o"))
            binary = temp_path / "engine_smoke"
            link = subprocess.run(
                [
                    compiler,
                    "-std=c++17",
                    "-I" + temp_dir,
                    "-I" + str(SOFA_HEADERS),
                    str(harness),
                    *sofa_objects,
                    "-lm",
                    "-o",
                    str(binary),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(link.returncode, 0, link.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, check=False)
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_workflow_exports_required_engine_offsets(self):
        workflow = DEPLOY.read_text(encoding="utf-8")
        makefile = (ROOT / "src" / "makefile").read_text(encoding="utf-8")
        for export in (
            "_calculerERA",
            "_offsetAstroResult",
            "_offsetAstroOutput",
            "_offsetGumUncertaintyBudget",
        ):
            self.assertIn(export, workflow)
            self.assertIn(export, makefile)
        self.assertNotIn("iausofa.org", workflow)
        self.assertNotIn("'_calculerOndulationGeoid',", makefile)


if __name__ == "__main__":
    unittest.main()
