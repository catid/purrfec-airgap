"""Plot complete AirGap photo transfers from the camera tables in BENCHMARKS.md."""
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
from matplotlib import pyplot as plt

ROOT = Path(__file__).resolve().parents[1]
DOC = ROOT / "docs/BENCHMARKS.md"
INK, MUTED, GRID = "#172c41", "#43596e", "#dfe7ed"
BLUE, GREEN = "#176ab1", "#007e6d"


def read_rates():
    """Index by condition and field of view. Check both profiles before plotting."""
    photo = (ROOT / "web/secret-photo.jpg").stat().st_size
    if photo != 59437:
        raise ValueError("Expected the 59,437-byte benchmark JPEG")
    rates = {}
    for line in DOC.read_text(encoding="utf-8").split("### What if the transfer hasn't finished?")[0].splitlines():
        if not line.startswith("| ") or line.count(" · ") != 4:
            continue
        name, scale, visible, universal, fast = (cell.strip() for cell in line.strip("|").split("|"))
        size = 256 * 1024 if "256 KiB" in name else photo
        fps = 60 if "60 FPS" in name else 18.1 if "18.1 FPS" in name else 37.3
        row = [float(scale)]
        for cell in (universal, fast):
            rate, captures, _ = cell.split(" · ")
            expected = size * fps / (1000 * int(captures))
            if f"{expected:.2f}" != rate:
                raise ValueError(f"{name} / {visible} expected {expected:.2f}, got {rate}")
            row.append(expected)
        if size == photo:
            rates[name, visible] = row
    return rates


def draw():
    rates = read_rates()
    sweep = [rates[name, "100%"] for name in (
        "Distant", "Medium distance", "IPS, 30 Hz", "1344 × 960 camera, 30 Hz", "1080p desktop"
    )] + [rates["Close crop", "38%"], rates["Tighter crop", "27%"]]
    conditions = [
        ("60 Hz display, 60 FPS", "IPS, 60 Hz, 60 FPS", "100%"),
        ("50% center crop", "Center", "50%"),
        ("30 Hz IPS phone", "IPS, 30 Hz", "100%"),
        ("60 Hz display, 37.3 FPS", "IPS, 60 Hz, 37.3 FPS", "100%"),
        ("18 ms VA panel", "VA LCD, 18 ms, 30 Hz", "100%"),
        ("35% off-center crop", "Off-center", "35%"),
        ("10 dB sensor SNR", "Sensor SNR 10 dB", "100%"),
        ("45° tilt and distortion", "45° with barrel distortion", "100%"),
        ("30% hand occlusion", "Hand covers 30%", "70%"),
        ("25% center crop", "Center", "25%"),
        ("240 Hz OLED dimming", "OLED PWM, 240 Hz, 30% duty", "100%"),
        ("25% glare", "25% glare at level 254", "75%"),
        ("15% center crop", "Center, 490 × 489", "15%"),
        ("1.5 px defocus", "Defocus, σ = 1.5 px", "100%"),
    ]
    fig = plt.figure(figsize=(16, 7.8), facecolor="white")
    fig.text(.055, .91, "How much of the screen does the camera need?", fontsize=26, weight="bold", color=INK)
    fig.text(.055, .85, "Simulated camera   /   59,437-byte photo   /   Verified file goodput in KB/s", fontsize=16, color=MUTED)
    left = fig.add_axes([.075, .20, .37, .53])
    right = fig.add_axes([.655, .125, .315, .615])
    for ax in (left, right):
        ax.spines[:].set_visible(False)
        ax.tick_params(length=0, pad=8, labelsize=13, colors=MUTED)
        ax.set_axisbelow(True)
    left.set_title("Distance and framing", loc="left", fontsize=18, weight="bold", color=INK, pad=16)
    x, universal, fast = zip(*sweep)
    left.grid(axis="y", color=GRID)
    left.plot(x, universal, "-o", ms=10, lw=3, color=BLUE, label="Universal")
    left.plot(x, fast, "--D", ms=6, mfc="white", mew=2, lw=2, color=GREEN, label="Fast IPS / OLED")
    left.set_ylim(0, 360)
    left.set_yticks(range(0, 351, 50))
    left.set_xticks(x, [f"{v:g}" for v in x])
    left.set_xlabel("Camera pixels per 64 × 64 tile", fontsize=14, color=INK, labelpad=10)
    left.legend(loc="upper left", frameon=False, fontsize=13, labelcolor=INK)
    left.annotate(f"{universal[4]:.2f}", (x[4], universal[4]), xytext=(0, 12),
                  textcoords="offset points", ha="center", color=INK, weight="bold", fontsize=14)
    fig.text(.055, .04, "The last two views show 38% and 27% of the screen.", fontsize=13, color=MUTED)
    right.set_title("Universal under different conditions", loc="right", fontsize=18, weight="bold", color=INK, pad=16)
    for i, (label, name, view) in enumerate(conditions):
        rate = rates[name, view][1]
        right.barh(i, rate, height=.64, color=BLUE)
        right.text(rate + 3, i, f"{rate:.2f}", va="center", fontsize=13, weight="bold", color=INK)
    right.set_yticks(range(len(conditions)), [r[0] for r in conditions])
    right.set_ylim(len(conditions) - .5, -.5)
    right.set_xlim(0, 218)
    right.set_xticks([0, 50, 100, 150, 200])
    right.grid(axis="x", color=GRID)
    fig.savefig(ROOT / "docs/charts/airgap_graceful_fade.png", dpi=200)
    plt.close(fig)


if __name__ == "__main__":
    draw()
