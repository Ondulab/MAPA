#!/usr/bin/env python3
"""Génère les propositions d'icône MAPA (SVG) — couleurs de MapaTheme.h."""
import math, pathlib

OUT = pathlib.Path(__file__).resolve().parent.parent / "app" / "resources" / "icon"
PAL = ["#00d9ff", "#ff2ed0", "#b44dff", "#ffb020", "#45ff8c", "#ff6b6b",
       "#5ad1c8", "#f07cff", "#9fa8ff", "#ffd56b", "#7dff6b", "#ff9a4d"]
LIME = "#dcff3c"

def base(defs_extra=""):
    # Gabarit macOS Big Sur+ : corps 824 px centré dans 1024, rayon ~185.
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">
<defs>
  <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#2a2a36"/><stop offset="1" stop-color="#121218"/>
  </linearGradient>
  <radialGradient id="vign" cx="0.5" cy="0.45" r="0.6">
    <stop offset="0" stop-color="#ffffff" stop-opacity="0.06"/><stop offset="1" stop-color="#000" stop-opacity="0"/>
  </radialGradient>
  <filter id="glow" x="-100%" y="-100%" width="300%" height="300%">
    <feGaussianBlur stdDeviation="14" result="b"/>
    <feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge>
  </filter>
  <filter id="shadow" x="-10%" y="-10%" width="120%" height="125%">
    <feDropShadow dx="0" dy="12" stdDeviation="14" flood-color="#000" flood-opacity="0.45"/>
  </filter>
  <clipPath id="sq"><rect x="100" y="100" width="824" height="824" rx="185"/></clipPath>
  {defs_extra}
</defs>
<rect x="100" y="100" width="824" height="824" rx="185" fill="url(#bg)" />
<g clip-path="url(#sq)">
"""

def grid(step=68, op=0.55):
    s = []
    for v in range(100 + step // 2, 924, step):
        s.append(f'<line x1="{v}" y1="100" x2="{v}" y2="924"/><line x1="100" y1="{v}" x2="924" y2="{v}"/>')
    return f'<g stroke="#2a2a34" stroke-width="2" opacity="{op}">' + "".join(s) + "</g>\n"

def end():
    return """</g>
<rect x="101" y="101" width="822" height="822" rx="184" fill="none" stroke="#ffffff" stroke-opacity="0.08" stroke-width="2"/>
</svg>
"""

def ring_nodes(cx, cy, rx, ry, n, jitter=0.0, rot=-90):
    pts = []
    for i in range(n):
        a = math.radians(rot + 360 * i / n)
        j = 1 + jitter * math.sin(i * 2.3)
        pts.append((cx + rx * j * math.cos(a), cy + ry * j * math.sin(a)))
    return pts

# --- A : « Plan + source mobile » ------------------------------------------
def variant_a():
    cx, cy = 512, 512
    nodes = ring_nodes(cx, cy, 318, 318, 12, jitter=0.0)
    # trajectoire de la source virtuelle (un oiseau qui traverse la salle)
    path = "M 300 690 C 340 560, 420 470, 560 430"
    src = (580, 424)
    s = base() + grid()
    s += f'<path d="{path}" fill="none" stroke="{LIME}" stroke-opacity="0.45" stroke-width="10" stroke-linecap="round" stroke-dasharray="2 26"/>\n'
    for i, (x, y) in enumerate(nodes):
        d = math.hypot(x - src[0], y - src[1])
        k = max(0.0, 1 - d / 380)              # proximité à la source
        op = 0.35 + 0.65 * k
        r = 24 + 14 * k
        if k > 0.25:
            s += f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r + 26:.1f}" fill="none" stroke="{PAL[i]}" stroke-opacity="{0.5 * k:.2f}" stroke-width="5"/>\n'
        s += f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r:.1f}" fill="{PAL[i]}" opacity="{op:.2f}" filter="url(#glow)"/>\n'
    for rr, o in ((170, 0.16), (118, 0.32), (74, 0.6)):
        s += f'<circle cx="{src[0]}" cy="{src[1]}" r="{rr}" fill="none" stroke="{LIME}" stroke-opacity="{o}" stroke-width="7"/>\n'
    s += f'<circle cx="{src[0]}" cy="{src[1]}" r="42" fill="{LIME}" filter="url(#glow)"/>\n'
    return s + end()

# --- B : « Ondes » (lisible en petit) --------------------------------------
def variant_b():
    cx, cy = 512, 512
    s = base() + grid(op=0.35)
    # 12 arcs de couleur = 12 oiseaux, en couronne
    n, R, gap = 12, 300, 9
    for i in range(n):
        a0 = math.radians(-90 + 360 * i / n + gap / 2)
        a1 = math.radians(-90 + 360 * (i + 1) / n - gap / 2)
        x0, y0 = cx + R * math.cos(a0), cy + R * math.sin(a0)
        x1, y1 = cx + R * math.cos(a1), cy + R * math.sin(a1)
        s += f'<path d="M {x0:.1f} {y0:.1f} A {R} {R} 0 0 1 {x1:.1f} {y1:.1f}" fill="none" stroke="{PAL[i]}" stroke-width="34" stroke-linecap="round" filter="url(#glow)"/>\n'
    for rr, o, w in ((215, 0.30, 10), (150, 0.55, 12)):
        s += f'<circle cx="{cx}" cy="{cy}" r="{rr}" fill="none" stroke="{LIME}" stroke-opacity="{o}" stroke-width="{w}"/>\n'
    s += f'<circle cx="{cx}" cy="{cy}" r="78" fill="{LIME}" filter="url(#glow)"/>\n'
    return s + end()

if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "mapa_icon_A.svg").write_text(variant_a())
    (OUT / "mapa_icon_B.svg").write_text(variant_b())
    print("SVG écrits dans", OUT)
