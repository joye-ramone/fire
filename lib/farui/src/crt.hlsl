// Puts a window's picture on the screen as an old monitor would show it.

cbuffer Crt : register(b0) {
    float2 blur_step;  // one pixel of the glow, as a part of its picture
    float  sigma;      // how far the glow goes, in its pixels
    float  period;     // of the scanlines, in whole pixels of the window
    float  scanlines;
    float  glow;
    float  corners;
    float  curve;      // how far the glass bends the corners, as curved_px in crt_screen.cpp
    float  stripes;
    float2 fringes;    // at the sides, as a part of the picture
    float  flicker;
    float  band;
    float  noise;
    float2 wobble;     // the same for the lines; y is how many lines there are
    float  time;       // in seconds, below 64
    float  power;      // from 0 when the monitor is switched on to 1
    float  fade;       // how much of the last picture is left
    float  flames;
    float2 flame;      // how wide and high one is, as a part of the picture
    float  shine;
    float  frost;
    float  cracks;
    float  broken;     // from 0 when the glass is hit to 1, when the cracks are at the edges
    float2 hit;        // where, as a part of the window
    float2 pixel;      // what is one pixel without scaling, as a part of the window
    float  aspect;     // how much wider than high the window is
    float  shade;
    float2 lamp;       // where the mouse is, as a part of the window
    float  lit;        // how bright the lamp is
    int    box_count;
    float4 focus;      // left, top, right and bottom, in pixels without scaling; also the boxes
    float4 boxes[4];   // what is raised, from the lowest to the highest
    float4 falls[4];   // x and y: how far the shadow of each is from it
    float  glint_at;   // from 0 to 1 over the focus
    float  glint;
    float2 unused;
};

Texture2D    source : register(t0);
Texture2D    light : register(t1);
Texture2D    heat : register(t2);
Texture2D    drawn_lines : register(t3);
SamplerState linear_clamp : register(s0);

struct Pixel {
    float4 at : SV_Position;
    float2 uv : TEXCOORD0;
};

// One triangle over the whole window.
Pixel corner(uint id : SV_VertexID) {
    Pixel p;
    p.uv = float2((id << 1) & 2, id & 2);
    p.at = float4(p.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return p;
}

// Only bright things give light. Otherwise the background would lighten itself.
float3 bright(float3 c) {
    return c * smoothstep(0.3, 0.9, max(c.r, max(c.g, c.b)));
}

float4 blur(float2 uv, float2 direction, bool only_bright) {
    int    reach = min((int)ceil(sigma * 2.5), 16);
    float3 sum = 0;
    float  weights = 0;
    [loop] for (int i = -reach; i <= reach; ++i) {
        float  w = exp(-0.5 * i * i / (sigma * sigma));
        float3 c = source.SampleLevel(linear_clamp, uv + direction * i, 0).rgb;
        sum += w * (only_bright ? bright(c) : c);
        weights += w;
    }
    return float4(sum / weights, 1);
}

float4 blur_across(Pixel p) : SV_Target { return blur(p.uv, float2(blur_step.x, 0), true); }
float4 blur_down(Pixel p) : SV_Target { return blur(p.uv, float2(0, blur_step.y), false); }

float random(float2 v) {
    return frac(sin(dot(v, float2(12.9898, 78.233))) * 43758.5453);
}

// The same without jumps between whole numbers.
float soft_random(float2 v) {
    float2 i = floor(v), f = frac(v);
    f *= f * (3 - 2 * f);
    return lerp(lerp(random(i), random(i + float2(1, 0)), f.x),
                lerp(random(i + float2(0, 1)), random(i + float2(1, 1)), f.x), f.y);
}

// How hot it is above the lines, which are white in source.
float4 burn(Pixel p) : SV_Target {
    float2 at = p.uv / flame;
    float  bend = soft_random(float2(at.x * 1.3, at.y * 1.6 + time * 2.5)) +
                  soft_random(float2(at.x * 3.1 + 7, at.y * 3.3 + time * 4.5)) * 0.5 - 0.75;
    float hot = 0;
    [loop] for (int i = 0; i < 24; ++i) {
        float  up = i / 24.0; // 0 on the line, 1 as high as a flame gets
        float2 from = p.uv + flame * float2(bend * up * 1.1, up);
        float  on_line = source.SampleLevel(linear_clamp, from, 0).r;
        float  x = from.x / flame.x;
        float  tall = 0.2 + 0.8 * soft_random(float2(x * 1.7, time * 2.2)) * (0.6 + 0.4 * soft_random(float2(x * 5.3, time * 5)));
        hot = max(hot, on_line * saturate(1 - up / tall));
    }
    hot *= 0.7 + 0.5 * soft_random(float2(at.x * 5, at.y * 3.5 + time * 6));
    return float4(saturate(hot).xxx, 1);
}

// What was bright stays for a while. The small step makes sure that it ends.
float4 trail(Pixel p) : SV_Target {
    int3   at = int3(p.at.xy, 0);
    float3 old = light.Load(at).rgb * fade - 1.0 / 255;
    return float4(max(source.Load(at).rgb, old), 1);
}

struct Shard {
    float2 id;
    float  seam;  // how much of a crack is here
    float  shade; // beside one
    float  dust;  // where it was hit
};

// Cracks run from the hit to the edges, and others join them, the further out the fewer.
Shard shard_at(float2 uv) {
    static const float kRays = 13;
    Shard  s = (Shard)0;
    float  px = pixel.y;                           // lengths are parts of the window's height
    float2 d = (uv - hit) * float2(aspect, 1);
    float  r = max(length(d), 1e-4);
    float  turn = (atan2(d.y, d.x) / 6.2831853 + 0.5) * kRays;
    turn += (soft_random(r * 14 + d / r * 2.5) - 0.5) * min(0.22, 0.03 / r); // not quite straight

    float ray = -2, low = -100, high = 100;
    for (int k = -1; k <= 2; ++k) {
        float n = floor(turn) + k;
        float at = n + 0.75 * random(float2(n - kRays * floor(n / kRays), 3.7)); // the last one is the first again
        if (at <= turn && at > low) { low = at; ray = n - kRays * floor(n / kRays); }
        if (at > turn) high = min(high, at);
    }
    float unit = 6.2831853 / kRays * r; // the length of one turn step here
    float to_ray = min(turn - low, high - turn) * unit;

    float chord = r * cos((turn - (low + high) * 0.5) * 6.2831853 / kRays); // straight from ray to ray
    float ring = log2(1 + chord * 9) * 1.5 + random(float2(ray, 8.1)) * 0.9;
    float to_ring = min(frac(ring), 1 - frac(ring)) * (1 + chord * 9) / (9 * 1.5 * 1.442695);
    s.id = float2(ray, floor(ring));

    float grown = saturate((broken * 2.4 - r) * 12); // the cracks run outward
    float near = min(to_ray, to_ring);
    float width = px * (0.7 + 0.9 * saturate(1 - r * 3));
    s.seam = grown * saturate(1.5 - near / width);
    s.shade = grown * saturate(1 - near / (width * 5));
    s.dust = grown * saturate(1 - r / (px * 16)) * (0.4 + 0.6 * random(floor(d / (px * 1.5))));
    s.id = grown > 0 ? s.id : -1;
    return s;
}

// How much ice is at a place: 1 at the edge, in crystals.
float ice_at(float2 uv) {
    float2 in_px = uv / pixel;
    float2 edge = min(uv, 1 - uv) / pixel;
    float  crystals = soft_random(in_px * 0.035) * 0.55 + soft_random(in_px * 0.11 + 31) * 0.3 + soft_random(in_px * 0.4 + 77) * 0.15;
    float  reach = frost * (26 + 70 * crystals);
    return frost > 0 ? saturate(1 - min(edge.x, edge.y) / reach) * (0.55 + 0.45 * crystals) : 0;
}

// Two bands of light across the glass. Every shard of a broken one lies a bit differently.
float shine_at(float2 uv, float tilt) {
    float s = uv.x * 0.8 + uv.y * 0.45 + tilt;
    float bands = smoothstep(0.16, 0.175, s) * (1 - smoothstep(0.36, 0.375, s)) + 0.7 * smoothstep(0.41, 0.425, s) * (1 - smoothstep(0.46, 0.475, s));
    return (0.35 + bands) * (1 - 0.85 * uv.y);
}

bool is_in(float2 at, float4 box) {
    return all(at >= box.xy) && all(at < box.zw);
}

// A higher box hides the shadows of the lower ones.
float shadow_at(float2 at) {
    float dark = 0;
    [loop] for (int i = 0; i < box_count; ++i) {
        float2 middle = (boxes[i].xy + boxes[i].zw) * 0.5 + falls[i].xy;
        float2 out_by = max(abs(at - middle) - (boxes[i].zw - boxes[i].xy) * 0.5 + 5, 0);
        dark = is_in(at, boxes[i]) ? 0 : max(dark, 1 - smoothstep(0, 22, length(out_by)));
    }
    return dark;
}

float4 screen(Pixel p) : SV_Target {
    int2   at = int2(p.at.xy);
    float2 uv = p.uv;
    float  inside = 1;

    // Switching on: first a line gets wide, then it opens.
    float flash = 0;
    if (power < 1) {
        float wide = smoothstep(0, 0.35, power);
        float high = max(0.006, pow(smoothstep(0.3, 1, power), 2));
        uv = (uv - 0.5) / float2(max(wide, 0.001), high) + 0.5;
        inside = all(abs(uv - 0.5) <= 0.5);
        flash = (1 - power) * (1 - power);
    }
    if (curve > 0) {
        float2 d = uv * 2 - 1;
        d *= 1 + curve * d.yx * d.yx;
        uv = d * 0.5 + 0.5;
        float2 edge = (1 - abs(d)) / max(fwidth(d), 1e-5);
        inside *= saturate(min(edge.x, edge.y) + 0.5);
    }
    float line_y = floor(uv.y * wobble.y);
    uv.x += wobble.x * (sin(line_y * 0.035 + time * 5.890486) * 0.6 + sin(line_y * 0.21 - time * 14.137167) * 0.25 +
                        (random(float2(line_y, floor(time * 20))) - 0.5) * 0.5);

    // What is seen through broken glass or ice is not quite where it is.
    Shard shard = (Shard)0;
    float tilt = 0;
    if (cracks > 0) {
        shard = shard_at(p.uv);
        if (shard.id.x >= 0) {
            float2 lean = float2(random(shard.id + 1.3), random(shard.id + 7.9)) - 0.5;
            uv += lean * pixel * 9 * cracks;
            tilt = lean.x;
        }
    }
    float ice = ice_at(p.uv);
    if (ice > 0) uv += (float2(random(float2(at)), random(float2(at) + 19)) - 0.5) * pixel * 4 * ice;

    float3 c;
    if (cracks > 0 || frost > 0 || curve > 0 || wobble.x > 0 || fringes.x > 0 || power < 1) {
        float2 apart = (uv * 2 - 1) * fringes;
        c.r = source.SampleLevel(linear_clamp, uv + apart, 0).r;
        c.g = source.SampleLevel(linear_clamp, uv, 0).g;
        c.b = source.SampleLevel(linear_clamp, uv - apart, 0).b;
    } else {
        c = source.Load(int3(at, 0)).rgb; // exactly the pixel
    }

    if (flames > 0) { // red, then orange, yellow and nearly white
        float  hot = heat.SampleLevel(linear_clamp, uv, 0).r * (0.5 + 0.5 * flames);
        float3 fire = saturate(float3(hot * 2.4, hot * 1.75 - 0.4, hot * 1.5 - 0.95));
        c = 1 - (1 - c) * (1 - fire);
    }

    // The line is full in its middle, and wider where it is bright.
    float gap = 0.5 + 0.5 * cos(6.2831853 * ((uint)at.y % (uint)period) / period);
    c *= 1 - scanlines * gap * (1 - 0.4 * max(c.r, max(c.g, c.b)));

    if (stripes > 0) {
        uint   which = (uint)at.x % 3;
        float3 own = float3(which == 0, which == 1, which == 2);
        c *= (1 - stripes * 0.65 * (1 - own)) * (1 + stripes * 0.45);
    }

    c = 1 - (1 - saturate(c)) * (1 - glow * light.SampleLevel(linear_clamp, uv, 0).rgb);

    c *= 1 - shade * 0.75 * shadow_at(uv / pixel);

    if (glint > 0 && glint_at < 1 && is_in(uv / pixel, focus)) {
        float2 size = focus.zw - focus.xy, in_it = uv / pixel - focus.xy;
        float  wide = 9 + size.x * 0.02;
        float  from = in_it.x + in_it.y * 0.6 - lerp(-2 * wide, size.x + size.y * 0.6 + 2 * wide, glint_at);
        c += glint * exp(-from * from / (wide * wide)) * (0.2 + 0.6 * c);
    }

    float near_lamp = 0, under_lamp = 0;
    if (lit > 0) {
        float2 to_lamp = (p.uv - lamp) / pixel;
        near_lamp = lit * exp(-dot(to_lamp, to_lamp) / (150.0 * 150.0));
        under_lamp = lit * exp(-dot(to_lamp, to_lamp) / (45.0 * 45.0));
        c = c * (1 + 0.45 * near_lamp) + 0.04 * near_lamp * float3(1, 0.95, 0.85);
        c = lerp(c, 1, 0.6 * near_lamp * drawn_lines.SampleLevel(linear_clamp, uv, 0).r);
    }

    if (noise > 0) c += noise * 0.22 * (random(float2(at) + frac(floor(time * 30) * 0.618034) * 97) - 0.5) * (0.35 + c);
    if (band > 0) {
        float away = frac(uv.y - time * 0.125 + 0.5) - 0.5;
        c += band * exp(-away * away * 60) * (0.05 + 0.35 * c);
    }
    // Slow and weak on purpose: strong flashing is dangerous for some people.
    c *= 1 - flicker * 0.1 * (0.5 + 0.3 * sin(time * 14.137167) + 0.2 * sin(time * 8.246681));

    // The glass itself is before all that.
    if (ice > 0) {
        float grain_of_ice = 0.75 + 0.5 * soft_random(float2(at) * 0.45);
        c = lerp(c, float3(0.62, 0.74, 0.86) * grain_of_ice * (0.35 + 0.65 * ice), ice * 0.6);
    }
    if (shine > 0) {
        c += shine * 0.16 * shine_at(p.uv, tilt * 0.5 * cracks) * float3(0.9, 0.96, 1);
        c += shine * 0.2 * under_lamp;
        float2 from = p.uv / pixel, to = (1 - p.uv) / pixel; // its edge is cut: light above and left, dark below
        c += shine * 0.45 * saturate(1.5 - min(from.x, from.y) * 0.6) * (1 - 0.6 * p.uv.x);
        c *= 1 - shine * 0.6 * saturate(1.5 - min(to.x, to.y) * 0.6);
    }
    if (cracks > 0) {
        c *= 1 + cracks * tilt * 0.7;
        c += cracks * 0.05 * saturate(tilt * 2) * (shard.id.x >= 0);
        c *= 1 - cracks * 0.45 * shard.shade;
        c = lerp(c, float3(0.8, 0.88, 0.92) * (1 + 0.25 * near_lamp), saturate(cracks * 1.2) * max(shard.seam * (0.45 + 0.55 * random(shard.id + 4.2)), shard.dust));
    }

    float2 d = p.uv * 2 - 1;
    d *= d;
    c *= 1 - corners * smoothstep(0.6, 2.0, d.x + d.y);
    c = (c + flash * float3(0.75, 0.8, 0.85)) * inside;

    // Less than one step of a color, against bands in what is dark.
    float grain = frac(52.9829189 * frac(dot(float2(at), float2(0.06711056, 0.00583715)))) - 0.5;
    return float4(c + grain * 0.8 / 255, 1);
}
