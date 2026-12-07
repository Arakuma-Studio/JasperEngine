/**
 * The 3D logo's material, a matcap drawn here in code (no third-party texture, so nothing to
 * license): black chrome lit by a soft cream key light from the upper left, a studio strip across
 * the horizon, a warm cream floor bounce at the bottom (as in the owner's references) and a violet
 * rim that ties it to the site's accent. Each texel is the colour a mirror sphere shows facing the
 * viewer at that point, so the function reflects the view ray off the sphere and looks it up in a
 * small analytic environment.
 */
export function matcapPixels(size: number): Uint8ClampedArray {
    const px = new Uint8ClampedArray(size * size * 4);
    const key = norm(-0.5, 0.72, 0.48);
    const kick = norm(0.82, 0.18, 0.55);
    for (let j = 0; j < size; j++) {
        for (let i = 0; i < size; i++) {
            let x = ((i + 0.5) / size) * 2 - 1;
            let y = 1 - ((j + 0.5) / size) * 2;
            const d = Math.hypot(x, y);
            if (d > 1) {
                // Outside the sphere: the edge colour, so filtering at the rim never pulls in black.
                x /= d;
                y /= d;
            }
            const z = Math.sqrt(Math.max(0, 1 - x * x - y * y));
            // Reflect the view ray (0, 0, -1) off the normal.
            const rx = 2 * z * x;
            const ry = 2 * z * y;
            const rz = 2 * z * z - 1;

            // Black chrome: almost no light of its own, so the reflections carry the shape.
            let r = 0.012;
            let g = 0.011;
            let b = 0.02;
            const k = smooth(0.9, 0.985, rx * key[0] + ry * key[1] + rz * key[2]);
            r += 1.5 * k;
            g += 1.44 * k;
            b += 1.36 * k;
            const k2 = smooth(0.95, 0.995, rx * kick[0] + ry * kick[1] + rz * kick[2]);
            r += 0.7 * k2;
            g += 0.7 * k2;
            b += 0.78 * k2;
            const strip = Math.exp(-(((ry - 0.2) / 0.028) ** 2)) * smooth(-0.4, 0.3, rz);
            r += 0.38 * strip;
            g += 0.38 * strip;
            b += 0.44 * strip;
            const floor = smooth(-0.5, -0.95, ry);
            r += 0.62 * floor;
            g += 0.52 * floor;
            b += 0.4 * floor;
            // The rim, where the side walls look: thin cream arcs up and to the left and along the
            // bottom, a breath of violet all round, dark elsewhere.
            const edge = smooth(0.8, 1, Math.hypot(x, y));
            const arc = smooth(0.15, 0.95, -0.62 * x + 0.78 * y) + 0.7 * smooth(0.45, 0.98, -y);
            r += edge * (0.85 * arc + 0.07);
            g += edge * (0.78 * arc + 0.045);
            b += edge * (0.66 * arc + 0.16);
            const o = (j * size + i) * 4;
            px[o] = toSrgb(r);
            px[o + 1] = toSrgb(g);
            px[o + 2] = toSrgb(b);
            px[o + 3] = 255;
        }
    }
    return px;
}

function norm(x: number, y: number, z: number): [number, number, number] {
    const l = Math.hypot(x, y, z);
    return [x / l, y / l, z / l];
}

function smooth(a: number, b: number, t: number): number {
    const u = Math.min(1, Math.max(0, (t - a) / (b - a)));
    return u * u * (3 - 2 * u);
}

function toSrgb(c: number): number {
    const v = Math.min(1, Math.max(0, c));
    return Math.round(255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * v ** (1 / 2.4) - 0.055));
}
