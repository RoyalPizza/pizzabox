"""Runs the same benchmark scenes in pizzabox and in Godot and prints them side by side.

Usage (from the repo root, after `build.bat release`):
    python tools/compare_godot.py [path to godot_console.exe]

The Godot project is tools/godot-comparison. It is exported as a release build first, so both
engines run optimized. Each scene is the same in both: 1280x720, vsync off, the same 16x16
textures and the same scatter formula, measured the same way (1 s warm-up, then 3 s or 600
frames).
"""

import pathlib
import re
import subprocess
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent
GODOT_PROJECT = REPO / "tools" / "godot-comparison"
GODOT_EXPORT = GODOT_PROJECT / "build" / "comparison.exe"
GODOT_CONSOLE_EXPORT = GODOT_PROJECT / "build" / "comparison.console.exe"
PIZZABOX_BENCHMARK = REPO / "bin" / "benchmark.exe"
DEFAULT_GODOT = pathlib.Path("C:/Godot/godot_console.exe")
TIMEOUT_SECONDS = 900

# Godot renderers to compare: Compatibility (OpenGL) and Forward+ (Direct3D 12).
GODOT_RENDERERS = [
    ("compatibility", ["--rendering-method", "gl_compatibility"]),
    ("forward+ d3d12", ["--rendering-method", "forward_plus", "--rendering-driver", "d3d12"]),
]

LINE = re.compile(r"^(?P<name>.+?)\s+(?:(?P<mode>draw|nodes|multimesh)\s+)?avg\s+(?P<avg>[\d.]+)"
                  r"\s+p99\s+(?P<p99>[\d.]+).*?gpu\s+(?P<gpu>[\d.]+)")


def run(command: list[str]) -> str:
    print("running:", " ".join(str(part) for part in command), file=sys.stderr)
    result = subprocess.run(command, capture_output=True, text=True, timeout=TIMEOUT_SECONDS,
                            cwd=REPO)
    if result.returncode != 0:
        print(result.stderr, file=sys.stderr)
        raise SystemExit(f"{command[0]} failed with exit code {result.returncode}")
    return result.stdout


def parse(output: str) -> dict[tuple[str, str], tuple[float, float, float]]:
    results = {}
    for line in output.splitlines():
        match = LINE.match(line.strip())
        if match:
            key = (match["name"].strip(), match["mode"] or "")
            results[key] = (float(match["avg"]), float(match["p99"]), float(match["gpu"]))
    return results


def main() -> None:
    godot = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_GODOT

    run([str(godot), "--headless", "--path", str(GODOT_PROJECT), "--export-release", "Windows",
         str(GODOT_EXPORT)])

    pizzabox = parse(run([str(PIZZABOX_BENCHMARK)]))
    godot_results = {}
    for renderer, arguments in GODOT_RENDERERS:
        godot_results[renderer] = parse(run([str(GODOT_CONSOLE_EXPORT)] + arguments))

    scenes = []
    for renderer_results in godot_results.values():
        for name, _ in renderer_results:
            if name not in scenes:
                scenes.append(name)

    print(f"{'scene':<31}{'engine':<36}{'avg ms':>9}{'p99 ms':>9}{'gpu ms':>9}{'vs pizzabox':>13}")
    for scene in scenes:
        ours = pizzabox.get((scene, ""))
        if ours:
            print(f"{scene:<31}{'pizzabox':<36}{ours[0]:>9.3f}{ours[1]:>9.3f}{ours[2]:>9.3f}"
                  f"{'1.0x':>13}")
        for renderer, renderer_results in godot_results.items():
            for (name, mode), (average, p99, gpu) in renderer_results.items():
                if name != scene:
                    continue
                ratio = f"{average / ours[0]:.1f}x" if ours else "-"
                engine = f"godot {renderer}, {mode}"
                print(f"{'':<31}{engine:<36}{average:>9.3f}{p99:>9.3f}{gpu:>9.3f}{ratio:>13}")
        print()


if __name__ == "__main__":
    main()
