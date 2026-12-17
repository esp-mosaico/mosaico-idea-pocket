#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Bake the Aero GT, Spider and Track parts and one reusable wheel into the ESP renderer mesh."""
from math import cos, sin, pi, sqrt
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
vertices, normals, faces = [], [], []
part = 'body'

material = dict(
    paint=(0x2B6F80, 'COAT'),
    glass=(0x182B3A, 'GLAZING'),
    glass_edge=(0x132028, 'FLAT'),
    gasket=(0x152229, 'FLAT'),
    carbon=(0x222E34, 'FLAT'),
    recess=(0x10191E, 'FLAT'),
    gunmetal=(0x5E6F78, 'METAL'),
    steel=(0xA8BAC2, 'METAL'),
    bright=(0xE4EFF2, 'METAL'),
    tire=(0x252D32, 'FLAT'),
    sidewall=(0x30383E, 'SATIN'),
    rotor=(0x707B7B, 'METAL'),
    copper=(0xDA8344, 'METAL'),
    lamp=(0xF0FFFB, 'HEADLIGHT'),
    red=(0xFF4439, 'TAILLIGHT'),
    red_core=(0xFF968E, 'TAIL_CORE'),
    ruby=(0x85333B, 'FLAT'),
    leather=(0xB0785B, 'LEATHER'),
    bolster=(0xB88062, 'LEATHER'),
    hide_side=(0x96674F, 'LEATHER'),
    door_hide=(0x9C654B, 'LEATHER'),
    leather_shadow=(0x6E493E, 'FLAT'),
    seam=(0xCC9B7A, 'FLAT'),
    dash=(0x344047, 'SATIN'),
    upholstery=(0x232E35, 'FLAT'),
    lining=(0x334045, 'FLAT'),
    display=(0x5E92A1, 'FLAT'),
    warm=(0xFFDDA6, 'COURTESY'),
    amber=(0xFFC054, 'INDICATOR'),
    inside_glass=(0x182B3A, 'GLAZING'),
)

SMOOTH_MODES = ('COAT', 'GLAZING', 'LEATHER', 'METAL', 'SATIN')

def lerp(a, b, t): return tuple(i + (j - i) * t for i, j in zip(a, b))
def sub(a, b): return tuple(i - j for i, j in zip(a, b))
def add(a, b): return tuple(i + j for i, j in zip(a, b))
def scale(a, s): return tuple(i * s for i in a)
def cross(a, b): return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])
def dot(a, b): return sum(i * j for i, j in zip(a, b))
def unit(a):
    l = sqrt(dot(a, a))
    return tuple(i / l for i in a) if l > 1e-12 else (0.0, 1.0, 0.0)
def offset(p, x=0.0, y=0.0, z=0.0): return (p[0]+x, p[1]+y, p[2]+z)
def clamp(v, lo, hi): return lo if v < lo else hi if v > hi else v

def index(mapping, seq, x):
    if x not in mapping:
        mapping[x] = len(seq)
        seq.append(x)
    return mapping[x]

vertex_ids, normal_ids = {}, {}

rear, front = -1.31, 1.29
wheel_y = -0.213

def default_ao(p, grp, mat_name):
    """Baked ambient occlusion in [0..255] based on proximity to floor, arches, creases."""
    x, y, z = p
    ao = 1.0
    if grp in ('body', 'door', 'rear_deck', 'wing', 'wing_under', 'hood'):
        # Subtle floor bounce darkening near lower sill / rocker
        if y < -0.26:
            t = clamp((-0.26 - y) / 0.22, 0.0, 1.0)
            ao *= 1.0 - 0.24 * t * t
        # Wheel arch lip contact darkening
        for cx in (rear, front):
            d = sqrt((x - cx) ** 2 + (y - wheel_y) ** 2)
            if d < 0.56 and z > 0.60:
                t = clamp((0.56 - d) / 0.14, 0.0, 1.0)
                ao *= 1.0 - 0.18 * t * t
        # Door shut-line subtle crevice
        if grp in ('body', 'door') and y < 0.26 and z > 0.72:
            for sx in (-0.64, 0.66):
                dx = abs(x - sx)
                if dx < 0.05:
                    ao *= 1.0 - 0.10 * (1.0 - dx / 0.05)
    elif grp in ('interior', 'liner', 'driver'):
        # Cabin footwell / seat-base occlusion
        if y < -0.04:
            t = clamp((-0.04 - y) / 0.26, 0.0, 1.0)
            ao *= 1.0 - 0.26 * t
        if mat_name in ('leather', 'bolster', 'hide_side'):
            # Crease between seat cushion and backrest
            d_crease = sqrt((x + 0.41) ** 2 + (y + 0.11) ** 2)
            if d_crease < 0.16:
                ao *= 1.0 - 0.22 * (1.0 - d_crease / 0.16)
    elif grp == 'wing_well':
        ao *= 0.78
    elif grp in ('tire', 'wheel'):
        # Slightly darken deep wheel hub center and inboard tire
        r = sqrt(x * x + (y - wheel_y) ** 2)
        if mat_name == 'rotor':
            ao *= 0.84 + 0.16 * clamp(r / 0.24, 0.0, 1.0)
        elif mat_name == 'tire' and z < 0.80:
            ao *= 0.84
    return int(round(clamp(ao, 0.55, 1.0) * 255))

def face(name, points, toward, shades=None, group=None, ao_vals=None):
    n = cross(sub(points[1], points[0]), sub(points[2], points[0]))
    if dot(n, n) < 1e-14:
        return
    if toward is not None and dot(n, toward) < 0:
        points = points[::-1]
        if shades:
            shades = shades[::-1]
        if ao_vals:
            ao_vals = ao_vals[::-1]
        n = tuple(-v for v in n)
    grp = group or part
    # The nose, tail and central tub move independently during deployment.
    if grp in ('body', 'lamp'):
        center_x = sum(p[0] for p in points) / len(points)
        if center_x > .81:
            grp = 'nose' if grp == 'body' else 'front_lights'
        elif center_x < -.81 and grp == 'body':
            grp = 'tail'
    mode = material[name][1]
    if shades is None and mode in SMOOTH_MODES:
        fn = unit(n)
        shades = [fn] * len(points)
    ids = []
    for i, p in enumerate(points):
        ni = 65535
        if shades:
            normal = tuple(round(4096 * x) / 4096 for x in unit(shades[i]))
            ni = index(normal_ids, normals, normal)
        ao = int(clamp(ao_vals[i], 0, 255)) if ao_vals is not None else default_ao(p, group or part, name)
        key = (*[round(x, 5) for x in p], ni, ao)
        ids.append(index(vertex_ids, vertices, key))
    faces.append((grp, name, ids))

def grid(rows, name, toward, smooth=True, group=None, columns=None, override_normals=None):
    """Smooth tangents to the two curve families; the symmetry seam is flat."""
    cols = len(rows[0])
    if override_normals is not None:
        ns = override_normals
    else:
        ns = []
        for i, row in enumerate(rows):
            nrow = []
            for j, p in enumerate(row):
                u = sub(rows[min(len(rows) - 1, i + 1)][j], rows[max(0, i - 1)][j])
                v = sub(row[min(cols - 1, j + 1)], row[max(0, j - 1)])
                n = unit(cross(u, v))
                if toward is not None and dot(n, toward) < 0:
                    n = tuple(-x for x in n)
                if abs(p[2]) < 0.0001:
                    n = unit((n[0], n[1], 0.0))
                nrow.append(n)
            ns.append(nrow)
    columns = range(cols) if columns is None else columns
    for i in range(len(rows) - 1):
        for j, k in zip(columns, columns[1:]):
            ij = ((i, j), (i + 1, j), (i + 1, k), (i, k))
            name_ij = name(i, j) if callable(name) else name
            if not name_ij:
                continue
            ps = [rows[a][b] for a, b in ij]
            mode = material[name_ij][1]
            lights = [ns[a][b] for a, b in ij] if (smooth and mode in SMOOTH_MODES) else None
            face(name_ij, ps, toward, lights, group(i, j) if callable(group) else group)
    return ns

def profile(keys, x):
    """Monotonic cubic Hermite interpolation on uneven station spacing."""
    i = next((i for i in range(len(keys) - 1) if x <= keys[i + 1][0]), len(keys) - 2)
    a, b = keys[i:i + 2]
    dx = b[0] - a[0]
    t = max(0.0, min(1.0, (x - a[0]) / dx))
    v = []
    for j in range(1, len(a)):
        slope = (b[j] - a[j]) / dx
        def tangent(k):
            if k == 0 or k == len(keys) - 1:
                return slope
            left = (keys[k][j] - keys[k - 1][j]) / (keys[k][0] - keys[k - 1][0])
            right = (keys[k + 1][j] - keys[k][j]) / (keys[k + 1][0] - keys[k][0])
            return 2 * left * right / (left + right) if left * right > 0 else 0.0
        v.append((2*t**3 - 3*t*t + 1)*a[j] + (t**3 - 2*t*t + t)*dx*tangent(i) +
                 (-2*t**3 + 3*t*t)*b[j] + (t**3 - t*t)*dx*tangent(i + 1))
    return v

# Longitudinal body stations defining the Aero GT coupe hull.
shape = [
    (-2.24, .82, .095, .155), (-2.05, .90, .174, .215), (-1.74, .955, .214, .29),
    (-1.31, .986, .231, .342), (-.87, .936, .228, .263), (-.24, .892, .206, .205),
    (.43, .89, .180, .195), (.86, .929, .166, .24), (1.29, .982, .145, .34),
    (1.62, .974, .111, .294), (1.95, .925, .037, .172), (2.15, .869, -.035, .066),
    (2.27, .785, -.093, -.008),
]

def ground_line(x):
    dist = min(abs(x - rear), abs(x - front))
    if dist <= 0.45:
        return -0.213 + sqrt(max(0.0, 0.45**2 - dist**2))
    return -0.449 if -2.04 < x < 2.04 else -0.373

def section(x, lip=None):
    w, centre, shoulder = profile(shape, x)
    lip = ground_line(x) if lip is None else lip
    front_sweep = max(0.0, (x - 1.63) / 0.64) ** 2 * 0.30
    rear_sweep = max(0.0, (-1.72 - x) / 0.52) ** 2 * 0.195
    def at(z, y):
        q = z / w
        roll = (1.0 - sqrt(max(0.018, 1.0 - 0.982 * q * q))) / (1.0 - sqrt(0.018))
        return (x + rear_sweep * roll - front_sweep * q * q, y, z)
    arch = max(0.0, min(1.0, (lip + 0.29) / 0.48))
    side_h = shoulder - 0.093
    points = [
        at(w - .068 + .035 * arch, lip),
        at(w - .041 - .012 * (1.0 - arch), lip + .33 * (side_h - lip)),
        at(w - .012, lip + .76 * (side_h - lip)),
        at(w, side_h),
        at(w - .025, shoulder - .020),
        at(w * .872, shoulder + .012),
        at(w * .716, centre + .42 * (shoulder - centre)),
        at(w * .54, centre - .017),
        at(w * .30, centre + .010),
        at(0.0, centre + .019),
    ]
    if x < -1.78:
        blend = min(1.0, (-1.78 - x) / 0.43)
        for j in (6, 7, 8):
            px, y, z = points[j]
            q = z / w
            crown = centre + .017 + (.60 * q * q) * (shoulder - centre)
            points[j] = (px, y + (crown - y) * blend, z)
    if x == -0.64 or x == 0.66:
        bends = (0, .105, .050, .016, .024, .064, .095, 0, 0, 0) if x < 0 else (0, -.12, -.045, -.012, 0, -.034, -.06, 0, 0, 0)
        points = [offset(p, x=bend) for p, bend in zip(points, bends)]
    return points

# Smoother 12-segment wheel arches + 3-segment wing stations
xs = {-2.24, -2.14, -2.03, -1.93, -0.64, -0.38, 0.03, 0.42, 0.66, 1.90, 2.04, 2.16, 2.27}
for c in (rear, front):
    xs.update([c - 0.466, c + 0.466, c - 0.45, c + 0.45])
    xs.update(round(c + 0.45 * cos(j * pi / 12), 5) for j in range(1, 12))
hood_start, hood_end = 1.065, 2.16
xs.add(hood_start)
xs = sorted(xs)
hull = [section(x) for x in xs]

def hull_material(i, rail):
    if rail >= 7 and xs[i] >= -1.78 and xs[i + 1] <= 0.60:
        return None
    if rail >= 6 and xs[i] >= -1.03 and xs[i + 1] <= 0.42:
        return None
    return 'paint'

wing_end_idx = xs.index(-1.93)
def hull_group(i, rail):
    if rail >= 7 and hood_start <= xs[i] and xs[i+1] <= hood_end:
        return 'hood'
    if rail >= 7 and -1.93 <= xs[i] < -1.78:
        return 'hatch'
    if i < wing_end_idx and rail >= 5:
        return 'wing'
    if xs[i] < -1.755 and rail >= 3:
        return 'rear_deck'
    if -0.64 <= xs[i] and xs[i + 1] <= 0.66 and 1 <= rail <= 5:
        return 'door'
    return 'body'

hull_ns = grid(hull, hull_material, None, group=hull_group)

# Lower underbody lip / floor return
for i in range(len(xs) - 1):
    a, b = hull[i][0], hull[i + 1][0]
    face('recess', [a, b, offset(b, y=-0.018, z=-0.165), offset(a, y=-0.018, z=-0.165)], (0, -1, 0))

# Watertight dark wheel-well liners tucked cleanly inside both front and rear arches:
# 8-segment compact barrel + 2-quad backing blocks all background leaks at minimal face cost.
for cx in (rear, front):
    arch_pts = []
    for k in range(9):
        ang = pi * k / 8.0
        ax = cx + 0.440 * cos(ang)
        ay = wheel_y + 0.440 * sin(ang)
        if ay < -0.445:
            ay = -0.445
        w_at = profile(shape, clamp(ax, -2.24, 2.27))[0]
        outer_z = w_at - 0.065
        arch_pts.append(((ax, ay, outer_z), (ax, ay, 0.50)))
    for k in range(8):
        o0, i0 = arch_pts[k]
        o1, i1 = arch_pts[k + 1]
        mid_ang = pi * (k + 0.5) / 8.0
        face('recess', [o0, o1, i1, i0], (-cos(mid_ang), -sin(mid_ang), 0.15))
    back_ring = [pt[1] for pt in arch_pts]
    cx_p = (cx, wheel_y - 0.10, 0.50)
    for k in range(0, 8, 2):
        face('recess', [cx_p, back_ring[k], back_ring[k + 1], back_ring[k + 2]], (0, 0, 1))

# Surface query helpers on deck and flank
def deck(x, f, dy=0.0):
    row = section(x)
    z = profile(shape, x)[0] * f
    for a, b in zip(row[3:], row[4:]):
        if b[2] <= z <= a[2]:
            return offset(lerp(a, b, (a[2] - z) / (a[2] - b[2])), y=dy)
    return offset(row[-1], y=dy)

def deck_normal(x, f):
    """Outward unit normal on the bonnet/fender surface at (x, fraction f)."""
    dx = 0.025
    df = 0.03
    p0 = deck(clamp(x - dx, -2.24, 2.27), f)
    p1 = deck(clamp(x + dx, -2.24, 2.27), f)
    q0 = deck(x, clamp(f - df, 0.0, 1.0))
    q1 = deck(x, clamp(f + df, 0.0, 1.0))
    n = unit(cross(sub(q1, q0), sub(p1, p0)))
    return n if n[1] >= 0 else scale(n, -1.0)

def flank(x, y, dz=0.0):
    row = section(x)
    for a, b in zip(row[:4], row[1:5]):
        if a[1] <= y <= b[1]:
            return offset(lerp(a, b, (y - a[1]) / (b[1] - a[1])), z=dz)
    return offset(row[0] if y < row[0][1] else row[4], z=dz)

# Active rear wing: 3 longitudinal stations cleanly matched to wing_sections
part = 'wing_under'
wing_sections = [section(x) for x in xs[:wing_end_idx + 1]]
thickness = (.014, .028, .034, .022)
bottom = [[offset(p, y=-thickness[i]) for p in row] for i, row in enumerate(wing_sections)]
for i in range(wing_end_idx):
    for j, k in ((5, 7), (7, 9)):
        face('carbon', [bottom[i][j], bottom[i + 1][j], bottom[i + 1][k], bottom[i][k]], (0, -1, 0))
    face('gunmetal', [wing_sections[i][5], wing_sections[i + 1][5],
                      bottom[i + 1][5], bottom[i][5]], (0, 0, 1))
for i, out in ((0, -1), (wing_end_idx, 1)):
    for j, k in ((5, 7), (7, 9)):
        face('carbon', [wing_sections[i][j], wing_sections[i][k],
                        bottom[i][k], bottom[i][j]], (out, 0, .1))

part = 'wing_well'
def well(i, j):
    return offset(wing_sections[i][j], y=-0.052)
for i in range(wing_end_idx):
    for j, k in ((5, 7), (7, 9)):
        face('lining', [well(i, j), well(i + 1, j), well(i + 1, k), well(i, k)], (0, 1, 0))
    face('carbon', [wing_sections[i][5], well(i, 5), well(i + 1, 5), wing_sections[i + 1][5]], (0, .1, -1))
for i, out in ((0, 1), (wing_end_idx, -1)):
    for j, k in ((5, 7), (7, 9)):
        face('carbon', [wing_sections[i][j], well(i, j), well(i, k), wing_sections[i][k]], (out, .05, 0))
pocket = []
for x, z in ((-2.182, .373), (-1.955, .373), (-1.942, .387), (-1.942, .467),
             (-1.966, .477), (-2.171, .477), (-2.184, .459)):
    pocket.append(deck(x, z / profile(shape, x)[0], -0.045))
face('recess', pocket, (0, 1, 0))

# Subtle deck shadow gap ahead of the active wing
part = 'rear_deck'
for j, k in ((5, 6), (6, 7), (7, 8), (8, 9)):
    a, b = wing_sections[wing_end_idx][j], wing_sections[wing_end_idx][k]
    face('recess', [offset(a, x=.001, y=.004), offset(b, x=.001, y=.004),
                    offset(b, x=.014, y=.005), offset(a, x=.014, y=.005)], (0, 1, 0))

def rocker(name, a, b, z, width, depth, face_color):
    global part
    part = name
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = sqrt(dx * dx + dy * dy)
    ux, uy = dx / length, dy / length
    def at(t, h, side): return (a[0] + t * ux - h * uy, a[1] + t * uy + h * ux, z + side * depth)
    path = [(-width * .62, 0), (0, -width), (.65 * length, -width * .72), (length, -width),
            (length + width * .62, 0), (length, width), (.65 * length, width * .72), (0, width)]
    for sign in (-1, 1):
        for ids in ((0, 1, 2, 6, 7), (2, 3, 4, 5, 6)):
            face(face_color, [at(*path[j], sign) for j in ids], (0, 0, sign))
    for i in (1, 2, 5, 6):
        j = (i + 1) % len(path)
        face('gunmetal', [at(*path[i], -1), at(*path[j], -1), at(*path[j], 1), at(*path[i], 1)],
             (uy, -ux, 0) if i < 4 else (-uy, ux, 0))
    face('steel', [(b[0] + width * .63 * cos(j * pi / 3), b[1] + width * .63 * sin(j * pi / 3), z + depth + .002)
                   for j in range(6)], (0, 0, 1))

rocker('wing_arm', (-2.18, .070), (-1.990, .136), .400, .026, .018, 'carbon')
rocker('wing_follower', (-2.0983045, .055), (-1.930, .145), .441, .019, .012, 'steel')
part = 'body'

# Bumpers: watertight, smooth-normal front & rear fascias
def end(x, f, t):
    w = profile(shape, x)[0]
    top = deck(x, f)
    edge = section(x)
    lower_y = edge[0][1] + .022 * (1.0 - f)
    if x < 0:
        blend = max(0.0, (t - .67) / .33)
        blend = blend * blend * (3.0 - 2.0 * blend)
        y = lower_y + (.124 - lower_y) * t + blend * (top[1] - .124)
        edge_y = edge[0][1] + (.124 - edge[0][1]) * t + blend * (edge[3][1] - .124)
        outer = flank(x, edge_y)
        u = f ** 5
        return (top[0] - .062 * sin(pi * t) * (1.0 - u) + (outer[0] - edge[3][0]) * u,
                y, w * f + (outer[2] - w) * u)
    # Front bumper: unified watertight parameterization shared by fascia, splitter and grille!
    edge_y = edge[0][1] + (edge[3][1] - edge[0][1]) * t
    outer = flank(x, edge_y)
    u = f ** 5
    bulge = sin(pi * t) * .058 * (1.0 - u)
    return (top[0] + bulge + (outer[0] - edge[3][0]) * u,
            lower_y + (top[1] - lower_y) * t,
            w * f * (.93 + .07 * t) * (1.0 - u) + outer[2] * u)

def ease(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3.0 - 2.0 * t)

tail_x = xs[0]
def tail_at_height(f, y):
    lo, hi = 0.0, 1.0
    for _ in range(17):
        mid = (lo + hi) * 0.5
        if end(tail_x, f, mid)[1] < y:
            lo = mid
        else:
            hi = mid
    return end(tail_x, f, (lo + hi) * 0.5)

def light_section(param):
    if param <= 1.0:
        f = param
        cy = .006 - .012 * f * f + .037 * ease((f - .56) / .52)
        half = .017 - .003 * f * f
        return cy, half
    t = (param - 1.0) / .42
    return (.0305 + .075 * t + .014 * t * t, .014 * (1.0 - .90 * ease(t)))

def lens_points(param):
    cy, h = light_section(param)
    if param <= 1.0:
        at = lambda y: offset(tail_at_height(param, y), z=.012 * ease((param - .86) / .14))
    else:
        t = (param - 1.0) / .42
        x = tail_x + .392 * t
        at = lambda y: offset(flank(x, y), z=.013 + .004 * ease(t / .60))
    shel = .009 if param <= 1.0 else .009 * (1.0 - .80 * ease((param - 1.0) / .42))
    return [at(cy - h - shel * 2.9), at(cy - h), at(cy + h * .36), at(cy + h), at(cy + h + shel)]

rear_widths = (0, .30, .54, .716, .80, .872, .93, 1 - .025 / shape[0][1], 1)
fascia = []
for f in rear_widths:
    fascia.append([end(tail_x, f, 0), end(tail_x, f, .135),
                   end(tail_x, f, .39 - .072 * f * f)] + lens_points(f) + [end(tail_x, f, 1)])
def fascia_mat(i, j):
    if j == 1 and rear_widths[i] < .872:
        return 'carbon'
    return ('paint', 'paint', 'paint', 'glass_edge', 'red', 'red_core', 'glass_edge', 'paint')[j]
def fascia_group(i, j):
    if 3 <= j <= 6:
        return 'lamp'
    return 'rear_deck' if j == 7 else 'body'
grid(fascia, fascia_mat, (-1, .05, .32), group=fascia_group)

sides = (1.0, 1.105, 1.217, 1.31, 1.373, 1.42)
grid([lens_points(t) for t in sides], lambda i, j: ('glass_edge', 'red', 'red_core', 'glass_edge')[j],
     (-.22, .05, 1), False, group='lamp')

# Amber rear indicator pocket
def marker(p, t):
    cy, h = light_section(p)
    taper = ease((p - .60) / .15) * (1.0 - .90 * ease((p - 1.17) / .24))
    yy = cy - h - .018 - .014 * taper + t * (.001 + .012 * taper)
    if p <= 1.0:
        return offset(tail_at_height(p, yy), x=-.009, z=.010 * p**4)
    xt = tail_x + .392 * (p - 1.0) / .42
    return offset(flank(xt, yy), z=.013)
signal_path = (.61, .74, .85, .93, 1.0, 1.14, 1.27, 1.39)
grid([[marker(p, 0), marker(p, 1)] for p in signal_path], 'amber', (-.6, 0, .6), False, group='lamp')

# Watertight front bumper grid aligned exactly with hull[-1] stations (zero hole/pinch!)
nose = xs[-1]
tail = xs[0]
front_fs = (0.0, .30, .54, .62, .69, .84, .92, 1.0 - .025 / shape[-1][1], 1.0)
def front_tiers(f):
    center = (0.0, 0.16, 0.21 + 0.12 * f * f, 0.72 - 0.17 * f * f, 0.87 - 0.11 * f * f, 1.0)
    side_ts = (0.0, 0.165, 0.33, 0.545, 0.76, 1.0)
    blend = f ** 5
    return [c + (s - c) * blend for c, s in zip(center, side_ts)]

front_rows = [[end(nose, f, t) for t in front_tiers(f)] for f in front_fs]

# Compute smooth normals for front bumper, matching hull_ns[-1] cleanly at f = 1
front_ns = []
for i, row in enumerate(front_rows):
    nrow = []
    for j, p in enumerate(row):
        if i == len(front_rows) - 1:
            h_idx = (0, 0, 1, 1, 2, 3)[j]
            h_idx2 = (0, 1, 1, 2, 2, 3)[j]
            n = unit(lerp(hull_ns[-1][h_idx], hull_ns[-1][h_idx2], 0.5))
        else:
            u = sub(front_rows[min(len(front_rows) - 1, i + 1)][j], front_rows[max(0, i - 1)][j])
            v = sub(row[min(len(row) - 1, j + 1)], row[max(0, j - 1)])
            n = unit(cross(v, u))
            if n[0] < 0:
                n = scale(n, -1.0)
            if abs(p[2]) < 0.0001:
                n = unit((n[0], n[1], 0.0))
        nrow.append(n)
    front_ns.append(nrow)

def front_mat(i, j):
    mid = 0.5 * (front_fs[i] + front_fs[i + 1])
    if j == 2 and (mid < 0.62 or 0.69 < mid < 0.92):
        return 'recess'
    return 'paint'

grid(front_rows, front_mat, (1, 0, .2), smooth=True, override_normals=front_ns)

# Front & rear lower carbon splitters
for x, sgn in ((tail, -1), (nose, 1)):
    split = [(offset(end(x, f, 0), x=sgn * .034, y=-.012, z=.010 * f),
              offset(end(x, f, .085), x=sgn * .028, z=.010 * f)) for f in (0, .55, .86, 1)]
    grid(split, 'carbon', (sgn, 0, .1), True)

def cap_band(x, fs, lo, hi, name, bias=.008):
    sgn = 1 if x > 0 else -1
    grid([[offset(end(x, f, t), x=bias * sgn) for t in (lo(f), hi(f))]
          for f in fs], name, (sgn, 0, .1), True)

# Front grille blades & rear diffuser strakes
for t in (.34, .48, .61):
    cap_band(nose, [0, .28, .52, .59], lambda f: t, lambda f: t + .035, 'gunmetal', .012)
for t in (.35, .48):
    cap_band(nose, [.71, .81, .90], lambda f: t, lambda f: t + .035, 'gunmetal', .012)
part = 'body'
for f in (.24, .54, .84):
    cap_band(tail, [f, f + .027], lambda f: .02, lambda f: .34, 'gunmetal', .017)

# Recessed machined twin exhaust tips (12-segment smooth metallic ring)
exhaust = end(tail, .66, .24)
for k in range(12):
    a, b = 2 * pi * k / 12, 2 * pi * (k + 1) / 12
    def tip(angle, r, x):
        return offset(exhaust, x=x, y=.044 * r * sin(angle), z=.099 * r * cos(angle))
    na = unit((-0.65, 0.75 * sin(a), 0.75 * cos(a)))
    nb = unit((-0.65, 0.75 * sin(b), 0.75 * cos(b)))
    face('steel', [tip(a, 1, -.028), tip(b, 1, -.028), tip(b, .66, -.031), tip(a, .66, -.031)],
         (-1, 0, 0), [na, nb, unit((-0.95, 0.2 * sin(b), 0.2 * cos(b))), unit((-0.95, 0.2 * sin(a), 0.2 * cos(a)))])
face('recess', [offset(exhaust, x=-.034, y=.028 * sin(k * pi / 4), z=.065 * cos(k * pi / 4))
                for k in range(8)], (-1, 0, 0))

# Nose emblem
face('bright', [deck(2.09, 0, .011), deck(2.08, .078, .011),
                deck(2.10, .050, .011), deck(2.12, 0, .011)], (0, 1, 0), group='hood')

# Front headlamp: dense 9-station curve offset along actual outward fender normal
# so it never dips into or clips against the curved fender hull!
lamp_keys = [
    (1.67, .885, .905), (1.85, .805, .941), (2.02, .714, .945),
    (2.15, .580, .874), (2.225, .480, .720),
]
lamp_xs = [1.67, 1.76, 1.85, 1.94, 2.02, 2.09, 2.15, 2.19, 2.225]
def lens(x, t, lift):
    a, b = profile(lamp_keys, x)
    f = a + (b - a) * t
    p = deck(x, f, 0.0)
    n = deck_normal(x, f)
    return add(p, scale(n, lift))

def light_strip(stations, lo, hi, mat, h):
    grid([[lens(x, lo, h), lens(x, hi, h)] for x in stations], mat, (.2, 1, .25), mat == 'glass_edge')

part = 'lamp'
light_strip(lamp_xs, 0.0, 1.0, 'glass_edge', 0.017)
light_strip(lamp_xs, 0.69, 0.95, 'lamp', 0.025)
for a, b in [(1.89, 1.945), (1.985, 2.04), (2.08, 2.13)]:
    light_strip([a, b], 0.14, 0.49, 'lamp', 0.024)
light_strip([1.77, 1.88, 1.99, 2.08, 2.15], 0.49, 0.70, 'amber', 0.028)
part = 'body'

# Subtle bonnet crease scallops offset cleanly along surface normal
for xa, xb, fa, fb in ((.91, 1.19, .53, .59), (1.19, 1.47, .59, .62)):
    pts = [
        add(deck(xa, fa), scale(deck_normal(xa, fa), .009)),
        add(deck(xb, fb), scale(deck_normal(xb, fb), .009)),
        add(deck(xb, fb + .028), scale(deck_normal(xb, fb + .028), .009)),
        add(deck(xa, fa + .016), scale(deck_normal(xa, fa + .016), .009)),
    ]
    face('carbon', pts, (0, 1, 0))

# Smoother 15-station coupe canopy with clean swept C-pillar (no L-notch!)
cabin = [
    (-1.76, .230, .540), (-1.60, .330, .561), (-1.42, .432, .573),
    (-1.24, .528, .573), (-1.04, .623, .568), (-.79, .696, .552),
    (-.54, .725, .533), (-.35, .729, .525), (-.16, .715, .522),
    (.03, .671, .528), (.22, .592, .544), (.41, .492, .567),
    (.60, .373, .595), (.72, .294, .616), (.825, .221, .635),
]
# Door glass spans x in [-0.54 .. +0.60] -> indices 6..12
DOOR_CAB_START, DOOR_CAB_END = 6, 12
ROOF_START, ROOF_END = 5, 8  # Solid painted roof crown between backlight and windshield

def cabin_row(i):
    x, y, roof_w = cabin[i]
    fall = sin(pi * i / (len(cabin) - 1))
    footz = .62 + .156 * max(0.0, fall) ** 0.65
    foot = deck(x, footz / profile(shape, x)[0], .003)
    sweep = max(0.0, x + .07) * .23 - max(0.0, -.8 - x) * .105
    shoulder = (x, y, roof_w)
    r = []
    for h in (0.0, .09, .48, .85, 1.0):
        p = lerp(foot, shoulder, h)
        r.append(offset(p, z=.025 * fall * sin(pi * h)))
    for f in (.81, .52, 0.0):
        r.append((x + sweep * (1.0 - f * f), y + (.014 + .037 * fall) * (1.0 - f * f), roof_w * f))
    return r

cab = [cabin_row(i) for i in range(len(cabin))]

def cabin_mat(i, j):
    if j == 0:
        return 'paint'
    if j <= 3:
        # Clean continuous sail C-pillar behind i == 3 (no stair-step L-notch!)
        if i < 3:
            return 'paint'
        return 'glass'
    if j == 4 or ROOF_START <= i <= ROOF_END:
        return 'paint'
    return 'glass'

def cabin_group(i, j):
    if i < ROOF_START and j >= 4:
        return 'hatch_roof'
    if DOOR_CAB_START <= i < DOOR_CAB_END and j < 4:
        return 'door' if j == 0 else 'window'
    return 'roof'

part = 'roof'
grid(cab, cabin_mat, None, group=cabin_group)

# Lower window rubber encapsulation trim
def cabin_p(i, h): return lerp(cab[i][0], cab[i][4], h)
grid([[offset(cabin_p(i, .09), z=.011), offset(cabin_p(i, .125), z=.011)]
      for i in range(3, len(cab))], 'gasket', (0, .3, 1), True,
     group=lambda i, j: 'door' if DOOR_CAB_START <= i + 3 < DOOR_CAB_END else 'body')

# Close front & rear ends of the canopy against scuttle and rear deck
for k, sgn in ((0, -1), (len(cab) - 1, 1)):
    row = cab[k]
    for a, b in zip(row[4:], row[5:]):
        face('gasket', [a, b, offset(b, y=-.065), offset(a, y=-.065)], (sgn, 0, .1),
             group='hatch_roof' if not k else 'roof')

# Slim B-pillar mullion between door window and rear quarter glass
p = [offset(cabin_p(DOOR_CAB_START, .1), z=.024), offset(cabin_p(DOOR_CAB_START, 1.0), z=.016)]
q = [offset(a, x=.085 * (.48 if j else .66)) for j, a in enumerate(p)]
face('glass_edge', [p[0], q[0], q[1], p[1]], (0, .35, 1))

# Side rocker intake, door handle, lower carbon sill accent, door shut-line
part = 'body'
def side_strip(points, width, mat, group=None):
    grid([[flank(x, y, .011), flank(x, y + width, .011)] for x, y in points],
         mat, (0, .1, 1), True, group=group)

side_strip([(-.81, -.26), (-.67, -.19), (-.566, -.151)], .034, 'carbon')
side_strip([(-.560, -.149), (-.47, -.115)], .034, 'carbon', group='door')
part = 'door'
side_strip([(-.49, .095), (-.34, .103)], .027, 'gunmetal')
side_strip([(-.48, .114), (-.345, .122)], .010, 'bright')
part = 'body'
side_strip([(-.81, -.397), (-.59, -.37), (-.03, -.336), (.52, -.345), (.81, -.394)], .036, 'carbon')

part = 'door'
for (x1, y1), (x2, y2) in zip([(.53, .139), (.65, .038), (.62, -.177), (.53, -.30)],
                              [(.65, .038), (.62, -.177), (.53, -.30), (-.49, -.31)]):
    part = 'body' if y1 <= -.17 else 'door'
    face('gasket', [flank(x1, y1, .008), flank(x2, y2, .008),
                    flank(x2 - .007, y2 + .005, .008), flank(x1 - .007, y1 + .005, .008)], (0, 0, 1))

# Aerodynamic door mirrors
part = 'door'
mirror = [(.39, .312, .721), (.47, .324, .735), (.41, .402, .916), (.353, .398, .916)]
face('carbon', mirror, (0, 1, 0))
face('gunmetal', [mirror[0], mirror[3], offset(mirror[3], y=-.026), offset(mirror[0], y=-.012)], (-1, 0, .2))
face('carbon', [mirror[2], mirror[1], offset(mirror[1], y=-.015), offset(mirror[2], y=-.029)], (1, 0, .2))
mring = [(.325, .394, .855), (.455, .398, .868), (.501, .400, .924), (.456, .394, 1.032),
         (.356, .397, 1.048), (.318, .397, 1.009)]
top = [(.38 + (p[0] - .38) * .68, .455, .951 + (p[2] - .951) * .75) for p in mring]
face('paint', top, (0, 1, 0), [(0, 1, .2)] * 6)
for i, a in enumerate(mring):
    j = (i + 1) % len(mring)
    b = mring[j]
    n = unit(((a[0] + b[0]) / 2 - .403, .015, (a[2] + b[2]) / 2 - .952))
    face('steel' if i == 5 else 'paint', [a, b, top[j], top[i]], n,
         [n, n, unit((n[0], .7, n[2])), unit((n[0], .7, n[2]))])

# Door jambs & interior translucent side glass backs
door_stations = [x for x in xs if -0.64 <= x <= 0.66]
for i in range(3, len(cab) - 1):
    grp = 'window_back' if DOOR_CAB_START <= i < DOOR_CAB_END else 'roof'
    ps = [offset(p, z=-.008) for p in (cab[i][1], cab[i + 1][1], cab[i + 1][4], cab[i][4])]
    face('inside_glass', ps, (0, -.1, -1), group=grp)
for i in range(0, 3):
    ps = [offset(p, z=-.008) for p in (cab[i][1], cab[i + 1][1], cab[i + 1][4], cab[i][4])]
    face('upholstery', ps, (0, -.1, -1), group='roof')

# Door jambs, sills and pillar returns (only visible when doors are open!)
part = 'jamb'
def inward(p, depth=.12): return offset(p, z=-depth)
for x, sign in ((-0.64, 1), (0.66, -1)):
    row = section(x)
    for lo, hi in zip(row[1:6], row[2:7]):
        face('lining', [lo, hi, inward(hi), inward(lo)], (sign, 0, 0))
for x, y in zip(door_stations, door_stations[1:]):
    a, b = section(x)[1], section(y)[1]
    face('lining', [a, b, inward(b, .175), inward(a, .175)], (0, 1, 0))
    face('steel', [inward(offset(a, y=.006), .054), inward(offset(b, y=.006), .054),
                   inward(offset(b, y=.006), .098), inward(offset(a, y=.006), .098)], (0, 1, 0))

part = 'roof'
for i in range(DOOR_CAB_START, DOOR_CAB_END):
    a, b = cab[i][4], cab[i + 1][4]
    face('upholstery', [a, b, inward(offset(b, y=-.019), .042),
                        inward(offset(a, y=-.019), .042)], (0, -1, .2))
for i in (DOOR_CAB_START, DOOR_CAB_END):
    sign = 1 if i == DOOR_CAB_START else -1
    for j in (0, 2):
        a, b = cab[i][j], cab[i][j + 2]
        face('upholstery', [a, b, inward(b, .055), inward(a, .055)], (sign, 0, .15))

part = 'interior'

# Cabin tub floor, closed rear bulkhead, parcel shelf & roof liner
face('upholstery', [(-.96, -.285, 0), (.71, -.29, 0), (.70, -.29, .735), (-.92, -.285, .735)], (0, 1, 0), group='jamb')
face('upholstery', [(-.88, -.285, 0), (-.88, -.285, .718), (-1.02, .19, .68), (-1.02, .19, 0)], (1, 0, 0), group='jamb')
face('upholstery', [(-1.02, .19, 0), (-1.02, .19, .68), (-1.74, .21, .55), (-1.74, .21, 0)], (0, 1, 0), group='shelf')
# Close rear parcel shelf down to floor so rear glass never leaks white floor
face('upholstery', [(-1.02, .19, .68), (-1.74, .21, .55), (-1.74, -.28, .55), (-1.02, -.28, .68)], (0, 0, -1))
part = 'roof'
for i in range(len(cab) - 1):
    a, b = cab[i], cab[i + 1]
    if ROOF_START <= i <= ROOF_END:
        face('upholstery', [inward(offset(a[4], y=-.008), .005), inward(offset(b[4], y=-.008), .005),
                            offset(b[7], y=-.012), offset(a[7], y=-.012)], (0, -1, 0))

part = 'interior'
# Sculpted leather sport seats with real camera-reactive normals + baked crease AO
seat_z = .386
cross_seat = (-1, -.84, -.60, 0, .60, .84, 1)
relief = (.43, 1, .16, 0, .16, 1, .43)
def pad_profile(row, backrest=False):
    x, y, width, rise = row
    if backrest:
        return [(x + rise * k, y + .014 * (1 - f * f), seat_z + width * f) for f, k in zip(cross_seat, relief)]
    return [(x + .012 * (1 - f * f), y + rise * k, seat_z + width * f) for f, k in zip(cross_seat, relief)]
def trim_mat(i, j): return 'leather' if j in (2, 3) else 'bolster'

cushion = [pad_profile(row) for row in (
    (-.55, -.139, .172, .049), (-.41, -.127, .226, .061),
    (-.13, -.109, .245, .063), (.062, -.100, .234, .057),
    (.147, -.115, .200, .039), (.171, -.151, .148, .022),
)]
grid(cushion, trim_mat, (0, 1, 0), columns=(0, 1, 2, 4, 5, 6), group='jamb')

back = [pad_profile(row, True) for row in (
    (-.407, -.126, .199, .074), (-.436, -.025, .236, .085),
    (-.476, .104, .209, .083), (-.529, .217, .199, .066),
    (-.56, .284, .219, .055), (-.579, .326, .200, .042),
    (-.596, .352, .151, .030), (-.602, .36, .101, .015),
)]
grid(back, trim_mat, (1, .15, 0), columns=(0, 1, 2, 4, 5, 6))

for idx, sign in ((0, -1), (-1, 1)):
    edge = [row[idx] for row in back]
    shell = [[a, offset(a, x=-.040, z=.005 * sign), offset(a, x=-.071, z=-.013 * sign)] for a in edge]
    grid(shell, 'hide_side', (0, 0, sign), columns=(0, 2))
    foot = [row[idx] for row in cushion]
    grid([[p, offset(p, x=-.009, y=-.060, z=-.003 * sign),
           offset(p, x=-.025, y=-.081, z=-.019 * sign)] for p in foot], 'hide_side', (0, -.14, sign), columns=(0, 2), group='jamb')

base = [offset(row[0], x=-.071, z=.013) for row in back]
opposite = [offset(row[-1], x=-.071, z=-.013) for row in back]
for i in (0, 2, 4, 6):
    j = min(i + 2, len(back) - 1)
    face('upholstery', [base[i], opposite[i], opposite[j], base[j]], (-1, .1, 0))
for j, k in ((0, 3), (3, 6)):
    a, b = back[-1][j], back[-1][k]
    face('hide_side', [a, b, offset(b, x=-.071), offset(a, x=-.071)], (0, 1, 0),
         [unit((.40, .92, -.10)), unit((.40, .92, .10)), (-.2, .98, 0), (-.2, .98, 0)])

# Sculpted headrests
head_rows = [
    (-.595, .365, .063, .021), (-.593, .378, .103, .030), (-.599, .404, .125, .032),
    (-.614, .463, .128, .031), (-.630, .491, .112, .024), (-.640, .505, .085, .019),
    (-.644, .510, .049, .011),
]
head = [[(x - depth * f * f, y + .007 * (1 - f * f), seat_z + w * f) for f in (-1, -.5, 0, .5, 1)]
        for x, y, w, depth in head_rows]
grid(head, 'bolster', (1, .1, 0))
for idx, sign in ((0, -1), (-1, 1)):
    edge = [r[idx] for r in head]
    grid([[p, offset(p, x=-.036, z=-.011 * sign)] for p in edge], 'hide_side', (0, 0, sign))
for i in (0, 2, 4):
    j = i + 2
    face('upholstery', [offset(head[i][0], x=-.036, z=.011), offset(head[i][-1], x=-.036, z=-.011),
                        offset(head[j][-1], x=-.036, z=-.011), offset(head[j][0], x=-.036, z=.011)], (-1, .1, 0))
a, b = head[-1][0], head[-1][-1]
face('hide_side', [a, b, offset(b, x=-.035, z=-.01), offset(a, x=-.035, z=.01)], (0, 1, 0),
     [(.20, .98, 0), (.20, .98, 0), (-.25, .97, 0), (-.25, .97, 0)])

# Dashboard, metallic trim rail, center console & screen
def dash(x, y, z): return (x - .035 * (z / .73)**2, y - .032 * (z / .73)**2, z)
for a, b in ((0, .31), (.31, .71)):
    face('dash', [dash(.30, .143, a), dash(.30, .143, b), dash(.69, .181, b), dash(.69, .181, a)], (0, 1, 0))
    face('upholstery', [dash(.30, -.26, a), dash(.30, -.26, b), dash(.30, -.044, b), dash(.30, -.044, a)], (-1, 0, 0))
    face('upholstery', [dash(.30, -.045, a), dash(.30, -.045, b), dash(.30, .143, b), dash(.30, .143, a)], (-1, 0, 0))
    face('steel', [dash(.296, .045, a), dash(.296, .045, b), dash(.296, .058, b), dash(.296, .058, a)], (-1, 0, 0))
face('lining', [(-.56, -.104, 0), (.40, .043, 0), (.40, .043, .102), (-.56, -.104, .102)], (0, 1, 0))
face('upholstery', [(-.56, -.265, .115), (.41, -.235, .123), (.40, .043, .102), (-.56, -.104, .102)], (0, .2, 1))
face('gunmetal', [(-.23, -.041, 0), (.145, .016, 0), (.145, .016, .065), (-.23, -.041, .065)], (0, 1, 0))
face('steel', [(-.083, -.012, 0), (-.024, .049, 0), (-.024, .049, .03), (-.083, -.012, .03)], (0, .8, 1))
face('display', [(.265, .056, 0), (.265, .056, .119), (.285, .131, .119), (.285, .131, 0)], (-1, .3, 0))

# Driver steering wheel
part = 'driver'
def steering(r, t):
    y = r * sin(t)
    return (.154 + .23 * y, .075 + y, .404 + r * cos(t))
for i in range(12):
    a, b = i * pi / 6, (i + 1) * pi / 6
    na = unit((-0.85, 0.25 + 0.35 * sin(a), 0.35 * cos(a)))
    nb = unit((-0.85, 0.25 + 0.35 * sin(b), 0.35 * cos(b)))
    face('gunmetal', [steering(.147, a), steering(.147, b), steering(.121, b), steering(.121, a)], (-1, .23, 0), [na, nb, nb, na])
for angle in (pi / 6, pi * 5 / 6, pi * 1.5):
    face('upholstery', [steering(.017, angle - .5), steering(.13, angle - .09),
                        steering(.13, angle + .09), steering(.017, angle + .5)], (-1, .23, 0))
face('lining', [steering(.049, i * pi / 4) for i in range(8)], (-1, .2, 0))

# Door card & courtesy light
part = 'liner'
def card(x, frac, depth=.102):
    s = section(x)
    a, b = s[1], s[5]
    return inward(lerp(a, b, frac), depth + .016 * sin(pi * frac))
for x, z in zip(door_stations, door_stations[1:]):
    a, b = section(x), section(z)
    for f, g, mat in ((0, .24, 'upholstery'), (.24, .62, 'lining'), (.62, .83, 'leather_shadow'), (.83, 1, 'upholstery')):
        face(mat, [card(x, f), card(z, f), card(z, g), card(x, g)], (0, 0, -1))
    face('lining', [a[1], b[1], card(z, 0), card(x, 0)], (0, -1, 0))
    face('gasket', [a[6], b[6], card(z, 1), card(x, 1)], (0, 1, 0))
for x, sign in ((-0.64, -1), (0.66, 1)):
    row = section(x)
    for j, k, f, g in ((1, 3, 0, .62), (3, 5, .62, 1)):
        face('lining', [row[j], row[k], card(x, g), card(x, f)], (sign, 0, 0))
face('door_hide', [card(-.48, .51, .107), card(.38, .67, .107), card(.29, .80, .107), card(-.40, .69, .107)], (0, .2, -1))
face('upholstery', [card(-.42, .52, .150), card(.30, .64, .143), card(.38, .67, .107), card(-.48, .51, .107)], (0, 1, -.1))
face('steel', [card(.15, .80, .119), card(.39, .84, .119), card(.33, .885, .119), card(.17, .85, .119)], (0, .2, -1))
face('warm', [card(-.49, .21, .12), card(-.22, .25, .12), card(-.22, .271, .12), card(-.49, .234, .12)], (0, .1, -1))

# Wheels: crisp 24-segment circular geometry + sculpted metallic normals!
part = 'tire'
def wheel(r, a, z):
    rad = a * pi / 180.0
    return (r * cos(rad), wheel_y + r * sin(rad), z)

def wheel_disk(r, z, name, segments=24, outward=1, smooth_radial=0.0):
    # Emit compact convex quads directly (avoid 8-gon fan splitting bloat)
    for first in range(1, segments - 1, 2):
        last = min(first + 2, segments - 1)
        angs = [0.0] + [i * 360.0 / segments for i in range(first, last + 1)]
        pts = [wheel(r, a, z) for a in angs]
        if smooth_radial > 0.0:
            ns = [unit((smooth_radial * cos(a * pi / 180.0), smooth_radial * sin(a * pi / 180.0), outward)) for a in angs]
            face(name, pts, (0, 0, outward), ns)
        else:
            face(name, pts, (0, 0, outward))

def annulus(a, b, name, segments=24, tilt_a=0.55, tilt_b=0.22):
    for i in range(segments):
        t = i * 360.0 / segments
        u = (i + 1) * 360.0 / segments
        rt, ru = t * pi / 180.0, u * pi / 180.0
        mid = 0.5 * (rt + ru)
        toward = (0.45 * cos(mid), 0.45 * sin(mid), 1.0)
        na_t = unit((tilt_a * cos(rt), tilt_a * sin(rt), 1.0))
        nb_t = unit((tilt_b * cos(rt), tilt_b * sin(rt), 1.0))
        nb_u = unit((tilt_b * cos(ru), tilt_b * sin(ru), 1.0))
        na_u = unit((tilt_a * cos(ru), tilt_a * sin(ru), 1.0))
        face(name, [wheel(a[0], t, a[1]), wheel(b[0], t, b[1]),
                    wheel(b[0], u, b[1]), wheel(a[0], u, a[1])], toward, [na_t, nb_t, nb_u, na_u])

tire_segments = 24
for i in range(tire_segments):
    t = i * 360.0 / tire_segments
    u = (i + 1) * 360.0 / tire_segments
    rt, ru = t * pi / 180.0, u * pi / 180.0
    mid = 0.5 * (rt + ru)
    nt_in = unit((cos(rt), sin(rt), -0.18))
    nu_in = unit((cos(ru), sin(ru), -0.18))
    nt_out = unit((cos(rt), sin(rt), 0.25))
    nu_out = unit((cos(ru), sin(ru), 0.25))
    face('tire', [wheel(.417, t, .69), wheel(.417, u, .69), wheel(.417, u, .899), wheel(.417, t, .899)],
         (cos(mid), sin(mid), 0), [nt_in, nu_in, nu_out, nt_out])
annulus((.417, .899), (.382, .942), 'sidewall', tire_segments, tilt_a=0.72, tilt_b=0.22)
wheel_disk(.417, .69, 'tire', 16, -1)

part = 'wheel'
wheel_disk(.382, .942, 'tire', tire_segments, 1, smooth_radial=0.14)
wheel_disk(.302, .946, 'recess', 16)
wheel_disk(.238, .949, 'rotor', 16, 1, smooth_radial=0.22)
wheel_disk(.113, .951, 'carbon', 12)
annulus((.307, .952), (.286, .957), 'bright', tire_segments, tilt_a=0.45, tilt_b=-0.18)

# Sculpted copper brake caliper with curved metallic normals
cal_pts = [wheel(.222, 126, .958), wheel(.236, 132, .958), wheel(.238, 167, .958),
           wheel(.215, 180, .958), wheel(.170, 171, .958), wheel(.177, 137, .958)]
cal_ns = [unit((0.35 * cos(a * pi / 180), 0.35 * sin(a * pi / 180), 0.92)) for a in (126, 132, 167, 180, 171, 137)]
face('copper', cal_pts, (0, 0, 1), cal_ns)

# 5 forked machined alloy spokes with crowned/chamfered metallic normals
def spoke_norm(deg, tilt_r, tilt_t):
    rad = deg * pi / 180.0
    cr, sr = cos(rad), sin(rad)
    return unit((tilt_r * cr - tilt_t * sr, tilt_r * sr + tilt_t * cr, 1.0))

for i in range(5):
    a = i * 72.0
    def wp(r, da, z=.964): return wheel(r, a + da, z)
    face('gunmetal', [wp(.057, -11), wp(.17, -4), wp(.18, 13), wp(.072, 15)], (0, 0, 1),
         [spoke_norm(a - 11, -0.1, -0.25), spoke_norm(a - 4, 0.15, -0.25),
          spoke_norm(a + 13, 0.15, 0.35), spoke_norm(a + 15, -0.1, 0.35)])
    face('bright', [wp(.060, -14, .969), wp(.174, -9, .969), wp(.178, 4, .969), wp(.060, 12, .969)], (0, 0, 1),
         [spoke_norm(a - 14, -0.12, -0.28), spoke_norm(a - 9, 0.12, -0.22),
          spoke_norm(a + 4, 0.12, 0.24), spoke_norm(a + 12, -0.12, 0.26)])
    face('bright', [wp(.168, -9, .968), wp(.294, -21, .968), wp(.294, -12, .968), wp(.177, 4, .968)], (0, 0, 1),
         [spoke_norm(a - 9, 0.05, -0.25), spoke_norm(a - 21, 0.28, -0.22),
          spoke_norm(a - 12, 0.28, 0.22), spoke_norm(a + 4, 0.05, 0.25)])
    face('steel', [wp(.148, -4, .968), wp(.180, 0, .968), wp(.293, 15, .968), wp(.293, 24, .968)], (0, 0, 1),
         [spoke_norm(a - 4, 0.05, -0.25), spoke_norm(a, 0.08, -0.15),
          spoke_norm(a + 15, 0.28, -0.10), spoke_norm(a + 24, 0.28, 0.28)])

wheel_disk(.062, .971, 'steel', 16, 1, smooth_radial=0.35)
wheel_disk(.039, .973, 'carbon', 12)

# The Spider replaces the coupe canopy with a swept windshield, open cockpit,
# padded beltline, twin headrest fairings and polished rollover hoops.
part = 'spider'
for i in range(9, 14):
    a, b = cab[i], cab[i + 1]
    def wind(p):
        return (p[0] + max(0, .825-p[0]) * .17, .215 + (p[1]-.215) * .86, p[2])
    for j in range(4, 7):
        pts = [wind(a[j]), wind(b[j]), wind(b[j+1]), wind(a[j+1])]
        face('glass', pts, (1, 1, 0))
        face('inside_glass', [offset(p, y=-.006) for p in pts], (-1, -1, 0))
    for j in range(4, 7):
        if i != 9:
            continue
        p, q = wind(a[j]), wind(a[j+1])
        face('gasket', [p,q,offset(q,x=.028,y=.003),offset(p,x=.028,y=.003)], (0,1,0))
    p, q = wind(a[4]), wind(b[4])
    face('gasket', [p,q,offset(q,z=-.035),offset(p,z=-.035)], (0,1,0))
    face('paint', [p,q,offset(q,y=-.034,z=.008),offset(p,y=-.034,z=.008)], (0,0,1))
    face('gasket', [p,q,offset(q,y=-.034,z=.008),offset(p,y=-.034,z=.008)], (0,0,-1))
part = 'hatch_spider'
grid([[deck(x,f,.008) for f in (0,.25,.55,.77)]
      for x in (-1.77,-1.50,-1.31,-1.06,-.89,-.76)], 'paint', (0,1,0))
face('upholstery', [(-.76,.235,0),(-.76,.235,.697),(-.86,-.2,.69),(-.86,-.2,0)], (1,0,0), group='spider')
grid([[(x, y+h * sin(pi*t), seat_z + w * (t*2-1)) for t in (0, .15, .3, .5, .7, .85, 1)]
      for x,y,h,w in [(-1.68,.202,.047,.15),(-1.42,.208,.106,.20),(-1.08,.203,.222,.226),
                      (-.89,.201,.256,.227),(-.775,.197,.258,.22)]], 'paint', (0,1,0))
for k in range(6):
    a = k / 6
    b = (k + 1) / 6
    def lip(t):
        return (-.774, .197 + .258*sin(pi*t), seat_z + .22*(2*t-1))
    face('gasket', [lip(a),lip(b),(-.774,.19,lip(b)[2]),(-.774,.19,lip(a)[2])],(1,0,0))
part = 'spider'
hoop = [(.206, -.164, 0)] + [(.394+.164*sin(pi*k/10), -.164*cos(pi*k/10), pi*k/10)
                             for k in range(11)] + [(.206,.164,pi)]
for (ya,za,aa),(yb,zb,ab) in zip(hoop,hoop[1:]):
    def bar(y,z,a,phi):
        return (-.734+.021*cos(phi), y+.021*sin(a)*sin(phi), seat_z+z-.021*cos(a)*sin(phi))
    for j in range(6):
        u, v = pi*j/3, pi*(j+1)/3
        t, a = .5*(u+v), .5*(aa+ab)
        face('steel', [bar(ya,za,aa,u),bar(yb,zb,ab,u),bar(yb,zb,ab,v),bar(ya,za,aa,v)],
             (cos(t),sin(a)*sin(t),-cos(a)*sin(t)))
for i in range(6):
    a, b = cab[i][0], cab[i+1][0]
    face('paint', [a,b,offset(b,z=-.09,y=.014),offset(a,z=-.09,y=.014)], (0,1,0))

# Track package: twin stripes, roof intake, flared sills, front splitter,
# twin dive planes, wing uprights and a separate adjustable rear aerofoil.
part = 'track'
for grp, stations in [('track', (.83,.93,hood_start)), ('hood_track', (hood_start,1.31,1.62,1.86,2.05,hood_end)),
                      ('track', (hood_end,2.27))]:
    grid([[deck(x, f, .011) for f in (.024,.17)] for x in stations], 'carbon', (0,1,0), group=grp)
grid([[offset(cab[i][-1], z=z,y=.009) for z in (.022,.15)] for i in range(5,10)],
     'carbon',(0,1,0))
grid([[(x,y+h*(1-t*t),w*t) for t in (0,.5,.85,1)]
      for x,y,h,w in [(-.78,.734,.03,.15),(-.64,.738,.08,.18),(-.49,.745,.115,.195),
                      (-.22,.741,.118,.188)]], 'carbon',(0,1,0))
face('recess',[(-.22,.74,0),(-.22,.856,0),(-.22,.839,.14),(-.22,.74,.19)], (1,0,0))
def blade(x0,x1,z0,z1,y0,y1,thick,mat):
    p = [(x0,y0,z0),(x0,y0,z1),(x1,y1,z1),(x1,y1,z0)]
    q = [offset(a,y=-thick) for a in p]
    face(mat,p,(0,1,0))
    face('recess',q,(0,-1,0))
    for i,n in enumerate([(-1,0,0),(0,0,1),(1,0,0),(0,0,-1)]):
        j = (i+1)%4
        face('gunmetal',[p[i],q[i],q[j],p[j]],n)
blade(-.92,.88,.82,1.025,-.423,-.428,.044,'carbon')
# The splitter wraps around the nose instead of protruding at the corners.
lip = [(2.37,0), (2.365,.38), (2.315,.71), (2.255,.84), (2.14,.925), (1.94,.97)]
for (xa,za),(xb,zb) in zip(lip, lip[1:]):
    a, b = (xa,-.435,za), (xb,-.435,zb)
    p = [(1.922,-.419,za), a, b, (1.922,-.419,zb)]
    face('carbon',p,(0,1,0))
    face('recess',[offset(q,y=-.037) for q in p],(0,-1,0))
    face('gunmetal',[a,b,offset(b,y=-.037),offset(a,y=-.037)],(1,0,1))
    face('paint',[offset(a,x=.002),offset(b,x=.002),
                  offset(b,x=.002,y=-.011),offset(a,x=.002,y=-.011)],(1,0,1))
for i in (0,1):
    blade(1.96,2.165,.80,.975,-.18+i*.094,-.25+i*.094,.015,'carbon')
for x in (1.06,1.19,1.32,1.45):
    grid([[deck(t,f,.014) for f in (.62,.72,.82)] for t in (x,x+.065)],'carbon',(0,1,0))
for z,normal in ((.525,1),(.476,-1)):
    face('carbon',[(-2.14,.114,z),(-2.18,.537,z),(-2.08,.537,z),(-1.865,.148,z)],(0,0,normal))
face('gunmetal',[(-1.865,.148,.476),(-1.865,.148,.525),(-2.08,.537,.525),(-2.08,.537,.476)],(1,0,0))
part = 'track_wing'
blade(-2.314,-1.98,0,1.065,.594,.54,.05,'carbon')
for z, normal in ((1.067,1),(1.038,-1)):
    face('carbon',[(-2.36,.455,z),(-2.375,.709,z),(-1.958,.637,z),(-1.91,.494,z)], (0,0,normal))
face('paint',[(-2.37,.676,1.069),(-2.36,.706,1.069),(-1.96,.633,1.069),(-1.956,.603,1.069)], (0,0,1))

# The hood rotates about the cowl. The hatch shares the coupe backlight
# or the roadster fairings. Only the revealed wells need extra geometry.
sections = [x for x in xs if hood_start <= x <= hood_end]
part = 'hood'
grid([[deck(x, f, .005) for f in (.529,.54)] for x in sections], 'gasket', (0,1,0))
for x, d in ((hood_start,.012),(hood_end,-.012)):
    grid([[deck(t,f,.006) for f in (0,.30,.54)] for t in (x,x+d)], 'gasket', (0,1,0))

part = 'hood_inner'
grid([[deck(x,f,-.026) for f in (0,.30,.54)] for x in sections], 'carbon', (0,-1,0))
grid([[deck(x,.54,h) for h in (0,-.026)] for x in sections], 'gunmetal', (0,0,1))
grid([[deck(hood_end,f,h) for f in (0,.30,.54)] for h in (0,-.026)], 'gunmetal', (1,0,0))
for f in (.12,.41):
    grid([[deck(x,t,-.037) for t in (f,f+.036)]
          for x in (1.15,1.45,1.73,1.90,2.06)], 'lining', (0,-1,0))

def tray(start, end, side, depth):
    lip = [deck(x,.54) for x in side]
    low = [(p[0],depth,p[2]) for p in lip]
    grid(list(zip(lip,low)), 'lining', (0,0,-1))
    grid([[p,(p[0],depth,0)] for p in low], 'recess', (0,1,0))
    for x, n in [(start,1),(end,-1)]:
        row = [deck(x,f) for f in (0,.30,.54)]
        grid([[p,(p[0],depth,p[2])] for p in row], 'upholstery', (n,0,0))

# Twin cylinder banks with cast ribs and central intake.
part = 'engine'
tray(hood_start,hood_end,sections,-.32)
blade(1.15,1.98,0,.413,-.075,-.16,.14,'gunmetal')
blade(1.17,1.95,0,.121,.091,-.006,.17,'carbon')
blade(1.24,1.85,.16,.373,.069,-.003,.16,'ruby')
blade(1.25,1.84,.335,.366,.075,.002,.018,'steel')
for i in range(4):
    x = 1.28 + i*.145
    y = .069 - .122*(x-1.24)
    blade(x,x+.055,.107,.273,y+.025,y+.019,.038,'steel')
blade(1.152,1.223,.294,.441,.073,.067,.135,'copper')
blade(1.97,2.051,0,.388,-.054,-.075,.116,'carbon')

part = 'hatch_trim'
for a,b in zip(cab[:5],cab[1:6]):
    face('gasket',[a[4],b[4],offset(b[4],y=-.04),offset(a[4],y=-.04)], (0,0,1))
    face('lining',[offset(a[4],y=-.04),offset(b[4],y=-.04),
                   offset(b[5],y=-.018),offset(a[5],y=-.018)], (0,-1,0))
    for j in (5,6):
        face('inside_glass', [offset(p,y=-.007) for p in (a[j],b[j],b[j+1],a[j+1])], (1,-1,0))
part = 'spider_trim'
grid([[deck(x,f,-.025) for f in (0,.30,.55,.77)]
      for x in (-1.77,-1.50,-1.31,-1.06,-.89,-.76)], 'carbon', (0,-1,0))

# A strapped leather weekend case rests in the lined cargo compartment.
part = 'cargo'
tray(-1.79,-1.015,[-1.79,-1.60,-1.31,-1.015],-.28)
blade(-1.685,-1.15,0,.41,.028,.028,.29,'leather')
blade(-1.684,-1.15,.235,.282,.045,.045,.022,'leather_shadow')
blade(-1.588,-1.533,.232,.285,.052,.052,.016,'copper')
blade(-1.48,-1.425,0,.12,.114,.114,.026,'carbon')
blade(-1.48,-1.425,.094,.131,.094,.094,.065,'steel')
face('leather_shadow',[(-1.689,-.27,.235),(-1.689,-.27,.282),
                       (-1.689,.04,.282),(-1.689,.04,.235)],(-1,0,0))

def render():
    out = ['/* Generated by tools/model_aero_gt.py. Positions are in metres. */']
    out.append('static const vec3_t paint_normals[] = {')
    def fl(x): return f'{x:.5f}f'
    out.extend('    {' + ', '.join(fl(v) for v in n) + '},' for n in normals)
    out.append('};\nstatic const car_vertex_t vertices[] = {')
    out.extend('    {{' + ', '.join(fl(v) for v in p[:3]) + '}, ' + str(p[3]) + ', ' + str(p[4]) + '},' for p in vertices)
    out.append('};\nstatic const material_t materials[] = {')
    out.extend(f'    {{0x{rgb:06X}, {mode}}}, /* {name} */' for name, (rgb, mode) in material.items())
    out.append('};')
    planes, plane_ids, program = [], {}, []
    def face_plane(points, sign):
        a, b, c = points[:3]
        n = cross(sub(b, a), sub(c, a))
        length = sqrt(dot(n, n))
        if length < 1e-10:
            return (0, 0, 0, 0)
        n = tuple(sign * v / length for v in n)
        return (*n, -dot(n, a))
    for grp, mat, ids in faces:
        pts = [vertices[v][:3] for v in ids]
        planes_of_face = []
        for pts_order, sign in ((pts, 1), (pts[::-1], -1)):
            plane = tuple(round(v, 5) for v in face_plane(pts_order, sign))
            planes_of_face.append(index(plane_ids, planes, plane))
        program.append((grp, [len(ids) | list(material).index(mat) << 4, *planes_of_face, *ids]))
    out.append('static const face_plane_t planes[] = {')
    out.extend('    {' + ', '.join(fl(v) for v in q) + '},' for q in planes)
    out.append('};\nstatic const uint16_t commands[] = {')
    off = 0
    boundaries = []
    for group in ('body', 'nose', 'tail', 'lamp', 'front_lights', 'door', 'window', 'window_back', 'liner', 'jamb', 'interior', 'driver',
                  'tire', 'wheel', 'rear_deck', 'wing_well', 'wing', 'wing_under', 'wing_arm', 'wing_follower',
                  'roof', 'spider', 'track', 'track_wing', 'hood', 'hood_track', 'hood_inner', 'engine',
                  'hatch', 'hatch_roof', 'hatch_spider', 'hatch_trim', 'spider_trim', 'shelf', 'cargo'):
        boundaries.append(f'{group.upper()}_BEGIN = {off}')
        for grp, command in program:
            if grp == group:
                out.append('    ' + ', '.join(map(str, command)) + ',')
                off += len(command)
    assert off == sum(len(cmd) for _,cmd in program)
    out.append('};\nenum { ' + ', '.join(boundaries) + ' };')
    (ROOT / 'main/apps/desk/supercar/car_geometry.inc').write_text('\n'.join(out) + '\n')
    print(f'{len(normals)} normals, {len(vertices)} vertices, {len(faces)} indexed faces, {off} command words.')

if __name__ == '__main__':
    render()
