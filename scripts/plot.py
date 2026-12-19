"""Render NDJSON or serial logs into a dependency-free SVG small-multiples report."""
import json
import math
import sys
from pathlib import Path


def render(rows):
    if not rows:
        raise ValueError("No JSON samples")
    syscall = "sys_wall_us" if "sys_wall_us" in rows[0] else "sys_us"
    metrics = [("cpu_pct", "CPU busy", "%"), ("ctxt_s", "Context switches", "/s"),
               ("available_mib", "Available memory", "MiB"),
               ("wake_us", "Wake to run", "µs"), (syscall, "Syscall wall", "µs"),
               ("io_us", "Block request", "µs")]
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="960" height="684" viewBox="0 0 960 684">',
           '<rect width="960" height="684" fill="#f1f5f9"/>',
           '<g font-family="DejaVu Sans,sans-serif" fill="#143451">',
           '<text x="28" y="42" font-size="25" font-weight="bold">Linux kernel observability</text>',
           f'<text x="28" y="68" font-size="14">{len(rows)} windows in capture order · '
           'latencies are window means · dash indicates no measurement</text>']
    for i, (key, title, unit) in enumerate(metrics):
        x, y = 24 + 464*(i % 2), 90 + 196*(i//2)
        values = [row[key] for row in rows]
        if any(v is not None and (not math.isfinite(v) or v < 0) for v in values):
            raise ValueError(key)
        peak = max((v for v in values if v is not None), default=None)
        label = "unavailable" if peak is None else f"max {peak:,.2f} {unit}"
        svg += [f'<g transform="translate({x},{y})">',
                '<rect width="448" height="180" rx="10" fill="white"/>',
                f'<text x="16" y="29" font-weight="bold">{title}</text>',
                f'<text x="432" y="29" text-anchor="end" font-size="13">{label}</text>',
                '<path d="M16 146 H432" stroke="#aec3cf"/>']
        width = 416/len(rows)
        for j, value in enumerate(values):
            pos = 16 + (j+.5)*width
            if value is not None:
                h = 98*value/(peak or 1)
                color = "#037c79" if i < 3 else "#405ab4"
                svg.append(f'<rect x="{pos-.38*width}" y="{146-h}" width="{.76*width}" '
                           f'height="{h}" fill="{color}"><title>{value:.3f} {unit}</title></rect>')
            if len(rows) <= 10 or value is None:
                text = "–" if value is None else f"{value:.1f}"
                svg.append(f'<text x="{pos}" y="166" text-anchor="middle" font-size="11">{text}</text>')
        svg.append("</g>")
    return "\n".join(svg + ["</g></svg>"])


if __name__ == "__main__":
    lines = Path(sys.argv[1]).read_text().splitlines()
    Path(sys.argv[2]).write_text(render([json.loads(x) for x in lines if x.startswith("{")]))
