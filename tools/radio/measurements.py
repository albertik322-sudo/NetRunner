"""Reproduce the reduced Wi-Fi reference data from the published vector plots.

Run with Python 3 and PyMuPDF. Pass a directory containing e105.pdf and nist.pdf
as described in docs/RADIO.md. Neither document is bundled with NetRunner.
No network access is used. Without --write the committed header is checked.
"""

import argparse
import hashlib
from bisect import bisect
from pathlib import Path

import pymupdf as pdf

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "src/core/RadioSamples.inc"
FILES = {
    "e105.pdf": "a560ef1858ce5032f7ee9e1c367cea694d2009f0459d5298311492bc6cd21d76",
    "nist.pdf": "e5923af29e632861b312b0b4b9c469c3620e669928cdd4733e0e108955b31f70",
}

# Magis Networks E10589, figures 17, 31, 19, 11 respectively. Each panel is
# (xmin, ymin, xmax, ymax, zero, last tick in PDF points, tick loss in dB).
# The four reference values are independent checks against Table 3.
PANELS = {
    "drywall": (12, (330, 55, 520, 210, 109.68, 211.56, 2.5),
                (330, 242, 520, 399, 249.84, 382.2, 18), (.4937, .5149, 12.11, 11.50)),
    "glass": (20, (80, 65, 270, 240, 100.92, 224.28, 4),
              (80, 260, 270, 435, 273.24, 431.52, 18), (.4998, 1.6906, 11.29, 4.90)),
    "fir": (13, (80, 510, 270, 710, 531.48, 682.68, 10),
            (325, 58, 530, 250, 74.16, 238.92, 40), (2.7889, 6.1253, 17.45, 14.8)),
    "brick": (10, (80, 300, 275, 463, 305.04, 436.08, 25),
              (80, 482, 275, 650, 489.36, 642.96, 15), (4.4349, 14.621, 12.53, 8.98)),
}


def magis_series(paths, panel):
    x0, y0, x1, y1, tick0, tick1, scale = panel
    pts = set()
    for path in paths:
        r = path["rect"]
        if path["color"] != (0, 0, 1) or r.width <= 15:
            continue
        if r.x0 > x0 and r.y0 > y0 and r.x1 < x1 and r.y1 < y1:
            for segment in path["items"]:
                if segment[0] != "l":
                    raise ValueError("Measured path is not a polyline")
                pts.update((p.x, p.y) for p in segment[1:])
    xlo, xhi = min(pts)[0], max(pts)[0]
    return [(2000 + (x - xlo) * 5000 / (xhi - xlo),
             (y - tick0) * scale / (tick1 - tick0)) for x, y in sorted(pts)]


def concrete(doc, page):
    # NISTIR 6055 plots 4.4b/4.4d. Runs are ordered by thickness and then
    # by curve (solid mean, +sigma, -sigma). Do not extrapolate polynomials.
    points = [s["rect"] for s in doc[page - 1].get_drawings()
              if s["rect"].y0 > 360 and s["rect"].x0 > 140
              and s["rect"].width < 8 and s["rect"].height < 8]
    ends = [i + 1 for i in range(len(points) - 1) if points[i].x0 > points[i + 1].x0 + 24]
    x0, y0, low, span, v, z = ((152, 365.9, 500, 1500, 5, 35) if page == 90 else
                              (158.8, 368.4, 3000, 5000, 20, 80))

    def row(i):
        start = ends[3 * i - 1] if i > 0 else 0
        data = []
        for r in points[start:ends[3 * i]]:
            x, y = (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2
            data.append((low + span * (x - x0) / 320, v + z * (y - y0) / 320))
        return sorted(data)

    return row(0), row(1)


def at(data, mhz):
    i = max(1, min(len(data) - 1, bisect(data, (mhz, 1e9))))
    a, b = data[i - 1:i + 1]
    return a[1] + (b[1] - a[1]) * (mhz - a[0]) / (b[0] - a[0])


def generate(directory):
    for name, digest in FILES.items():
        if hashlib.sha256((directory / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f"{name} differs from the publication used for digitization")

    curves = []
    with pdf.open(directory / "e105.pdf") as doc:
        for name, (pg, trans, refl, ref) in PANELS.items():
            paths = doc[pg - 1].get_drawings()
            t, r = (magis_series(paths, panel) for panel in (trans, refl))
            reconstructed = [at(q, f) for q in (t, r) for f in (2300, 5250)]
            delta = [abs(v - m) for v, m in zip(reconstructed, ref)]
            print(f"{name}, max error vs Table 3: {max(delta):.4f} dB")
            if max(delta[:2]) > .02 or max(delta[2:]) > .06:
                raise ValueError(f"Check axis calibration for {name}")
            curves.extend([t, r])

    with pdf.open(directory / "nist.pdf") as doc:
        for low, high in zip(concrete(doc, 90), concrete(doc, 92)):
            # Use straight interpolation in the unmeasured gap between 2 and 3 GHz.
            curves.append([(2000, low[-1][1]), (3000, high[0][1])] + high[1:])

    # The Durham comparison is not used to fit the model. The specimens
    # have similar nominal thicknesses but are not the same test pieces.
    for q, expected in zip(curves[-2:], [(22, 25), (48, 54)]):
        observed = [at(q, f) for f in (5000, 6515)]
        error = max(abs(a - b) for a, b in zip(observed, expected))
        print(f"Concrete vs Durham WP2 table 1: {observed[0]:.1f}, {observed[1]:.1f} dB")
        if error > 1.5:
            raise ValueError("Recheck concrete curves P4.4b/d")

    freq = sorted({2300, 2400, 2425, 2450, 2475, 2500, 5000, 6515, 7115,
                   *range(5150, 7001, 50)})
    result = ["// Generated by tools/radio/measurements.py. See docs/RADIO.md.",
              "// Positive dB loss at normal incidence. E10589 ends at 7000 MHz.",
              "// MHz     gypsum T/R    glass T/R       fir T/R      brick T/R     concrete T (102/203 mm)"]
    for f in freq:
        data = [at(q, min(f, 7000) if i < 8 else f) for i, q in enumerate(curves)]
        result.append(f"{{{f}, {{" + ", ".join(f"{n:5.2f}" for n in data) + "}},")
    # Compare every 5 MHz between anchor points to the original plots.
    for idx, curve in enumerate(curves):
        grid = [(f, round(at(curve, f), 2)) for f in freq if f <= 7000 or idx >= 8]
        error = max(abs(at(curve, f) - at(grid, f)) for f in
                    [*range(2400, 2486, 5), *range(5170, 7001, 5)])
        if error > .25:
            raise ValueError(f"Check curve {idx}, interpolation error {error:.3f} dB")
    return "\n".join(result) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--write", action="store_true", help="regenerate RadioSamples.inc")
    args = parser.parse_args()
    expected = generate(args.directory)
    if args.write:
        TARGET.write_text(expected, encoding="utf-8", newline="\n")
    if TARGET.read_text(encoding="utf-8") != expected:
        raise SystemExit("Measurements differ from the committed table")
    print("All checks passed")


if __name__ == "__main__":
    main()
