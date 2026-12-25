#!/usr/bin/env python3
"""Save the LASS biquad comparison report."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from benchmark_report import main


if __name__ == "__main__":
    raise SystemExit(main("biquad", "biquad", ("filter", "render"), __file__))
