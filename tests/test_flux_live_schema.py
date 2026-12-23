import json
import math
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CORPS_REQUIS = {
    "SOLEIL", "LUNE", "TERRE", "MERCURE", "VENUS",
    "MARS", "JUPITER", "SATURNE", "URANUS", "NEPTUNE",
}


class FluxLiveSchemaTests(unittest.TestCase):
    def test_flux_live_has_valid_segments_and_coefficients(self):
        with (ROOT / "flux_live.json").open("r", encoding="utf-8") as stream:
            flux = json.load(stream)

        self.assertIsInstance(flux, dict)
        self.assertIn("DATA", flux)
        data = flux["DATA"]
        self.assertIsInstance(data, dict)
        self.assertTrue(CORPS_REQUIS.issubset(set(data)))

        for corps in CORPS_REQUIS:
            segments = data[corps]
            self.assertIsInstance(segments, list)
            self.assertGreater(len(segments), 0)

            segments_sorted = sorted(segments, key=lambda segment: segment["t_start"])
            previous_end = None
            for segment in segments_sorted:
                t_start = float(segment["t_start"])
                t_end = float(segment["t_end"])
                self.assertTrue(math.isfinite(t_start))
                self.assertTrue(math.isfinite(t_end))
                self.assertLess(t_start, t_end)
                if previous_end is not None:
                    self.assertLessEqual(abs(t_start - previous_end), 1e-3)
                previous_end = t_end

                for coeff_name in ("cx", "cy", "cz", "cvx", "cvy", "cvz"):
                    coeffs = segment[coeff_name]
                    self.assertIsInstance(coeffs, list)
                    self.assertGreater(len(coeffs), 0)
                    self.assertTrue(all(math.isfinite(float(value)) for value in coeffs))


if __name__ == "__main__":
    unittest.main()
