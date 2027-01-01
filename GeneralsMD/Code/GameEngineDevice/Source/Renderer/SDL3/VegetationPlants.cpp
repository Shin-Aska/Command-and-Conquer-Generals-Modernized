// Regional plants are built once per form, in unit coordinates. A site supplies
// scale, orientation, light and motion through the same stream as other shrubs.
#include "Vegetation/VegetationCover.h"
#include <utility>

namespace veg::artwork {
namespace {
using art::normalized;
Vec along(float a) {
    return {cosf(a), sinf(a), 0};
}
Vec normal(Vec a, Vec b) {
    Vec n{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    return normalized(n * (n.z < 0 ? -1.f : 1.f));
}
constexpr Vec z = {0, 0, 1};
Vec mix(Vec a, Vec b, float t) {
    return a * (1.f - t) + b * t;
}
Vec axis(Vec d) {
    return {-d.y, d.x, 0};
}
float noise(int i, int j) {
    return art::randomAt(i, j, 1648);
}
// Folded leaves use cutouts. Ribbons, petals and stems keep their actual
// outlines and sample the opaque textures in the same atlas.
struct PlantMesh {
    Mesh m;
    struct Reduction {
        std::vector<uint16_t> fine, coarse;
    };
    std::array<Reduction, CoverDetail::Steps> groups;
    CoverDetail* detail;
    explicit PlantMesh(CoverDetail* lod) : detail(lod) {}

    // A part has two triangulations of the same vertices. Scatter the changes
    // through the crown, so no distance threshold replaces a whole canopy.
    void reduce(unsigned start, unsigned base, std::initializer_list<unsigned> coarse) {
        if (!detail) return;
        auto& group = groups[fp::hash(base, 0, 623) % groups.size()];
        group.fine.insert(group.fine.end(), m.indices.begin() + start, m.indices.end());
        m.indices.resize(start);
        for (unsigned index : coarse)
            group.coarse.push_back(uint16_t(base + index));
    }

    Mesh finish() {
        if (!detail) return std::move(m);
        std::vector<uint16_t> indices;
        for (const auto& group : groups)
            indices.insert(indices.end(), group.fine.begin(), group.fine.end());
        indices.insert(indices.end(), m.indices.begin(), m.indices.end());
        detail->ranges[0] = {0, unsigned(indices.size())};
        unsigned first = 0;
        for (unsigned i = 0; i < groups.size(); ++i) {
            const auto& group = groups[i];
            first += unsigned(group.fine.size());
            indices.insert(indices.end(), group.coarse.begin(), group.coarse.end());
            detail->ranges[i + 1] = {first, unsigned(indices.size()) - first};
        }
        m.indices = std::move(indices);
        return std::move(m);
    }
    void blade(Vec a, Vec b, Vec r, Vec s, Vec c, Vec d, float lift = .38f, float t0 = 0, float t1 = 1) {
        Vec n = normal(b - a, r);
        n = normalized(n + z * lift);
        m.vertices.push_back(plantPoint(a - r, n, c, Pattern::Fibre, 0, t0));
        m.vertices.push_back(plantPoint(a + r, n, c, Pattern::Fibre, 1, t0));
        m.vertices.push_back(plantPoint(b + s, n, d, Pattern::Fibre, 1, t1));
        m.vertices.push_back(plantPoint(b - s, n, d, Pattern::Fibre, 0, t1));
        m.quad(false);
    }
    void leaf(Vec a, Vec b, float w, float curl, Vec lo, Vec hi, Pattern pattern = Pattern::Broad) {
        Vec d = normalized(axis(b - a)), out = normalized(b - a);
        Vec n = normalized(normal(b - a, d) + z * .78f + out * .25f);
        unsigned start = unsigned(m.vertices.size());
        const float roll = noise(start, 827), warmth = noise(start, 828) - .5f;
        const float twist = .75f * (roll - .5f);
        const float cup = .16f + .25f * noise(start, 829);
        curl *= .78f + .55f * noise(start, 830);
        w *= .85f + .30f * noise(start, 831);
        for (int j = 0; j <= 2; j++) {
            float t = j * .5f;
            Vec p = mix(a, b, t) + (j == 1 ? z * curl + d * (twist * w * .5f) : Vec{});
            for (int i = -1; i <= 1; i++) {
                float side = float(i);
                const float tilt = twist * (1.6f * t - .3f);
                Vec at = p + d * (w * side) + z * (w * (cup * side * side + tilt * side))
                         + out * (w * .4f * twist * side);
                Vec norm = normalized(n - d * (side * cup + tilt) + out * ((t - .5f) * .48f));
                Vec col = mix(lo, hi, t) * (1.045f - .06f * side * side + .065f * side);
                col.x *= 1.f + .35f * warmth;
                col.z *= 1.f - .37f * warmth;
                m.vertices.push_back(plantPoint(at, norm, col, pattern, .5f + (roll < .5f ? -.5f : .5f) * side, t));
            }
        }
        const unsigned first = m.indices.size();
        for (unsigned row = 0; row < 2; row++)
            for (unsigned col = 0; col < 2; col++) {
                unsigned n0 = start + row * 3 + col;
                for (unsigned i : {0, 1, 4, 0, 4, 3})
                    m.indices.push_back(uint16_t(n0 + i));
            }
        reduce(first, start, {0, 2, 8, 0, 8, 6});
    }
    void stem(Vec a, Vec b, float w, float w2, Vec lo, Vec hi) {
        Vec dir = normalized(b - a);
        Vec u = normalized(Vec{dir.z, 0, -dir.x});
        Vec v = normalized(Vec{0, dir.z, -dir.y});
        blade(a, b, u * w, u * w2, lo, hi, .35f);
        blade(a, b, v * w, v * w2, lo, hi, .35f);
    }
    void bud(Vec p, float w, float h, Vec c) {
        unsigned base = unsigned(m.vertices.size());
        constexpr int sides = 7;
        for (int j = 0; j <= 4; j++) {
            float a = (j - 2) * .777f, rr = cosf(a), rise = sinf(a);
            for (int k = 0; k < sides; k++) {
                Vec axis = along(float(k) * art::Tau / sides);
                Vec n = axis * rr + z * rise;
                Vec tint = c * (.86f + .17f * rise + .065f * axis.x);
                Vec point = p + axis * (rr * w) + z * (h * .88f * rise);
                m.vertices.push_back(plantPoint(point, n, tint, Pattern::Fibre, .5f + .5f * n.x, .5f + .5f * rise));
            }
        }
        const unsigned first = m.indices.size();
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < sides; k++) {
                unsigned a = base + j * sides + k, b = base + j * sides + (k + 1) % sides;
                for (unsigned i : {a, b, b + sides, a, b + sides, a + sides})
                    m.indices.push_back(uint16_t(i));
            }
        // Use the two poles and four points on the equator at distance.
        reduce(first, base,
               {0, 14, 16, 0, 16, 18, 0, 18, 19, 0, 19, 14, 28, 16, 14, 28, 18, 16, 28, 19, 18, 28, 14, 19});
    }
    // Four shallow lobes and a recessed throat, on the same triangle
    // budget as a berry. Distant bells keep their base, shoulders and lip.
    void bell(Vec root, Vec dir, float size, Vec c) {
        const unsigned base = unsigned(m.vertices.size()), first = unsigned(m.indices.size());
        Vec across = normalized(axis(dir));
        Vec up = normalized(z - dir * dir.z);
        for (int ring = 0; ring < 4; ++ring) {
            for (int k = 0; k < 8; ++k) {
                float angle = art::Tau * k / 8;
                Vec radial = across * cosf(angle) + up * sinf(angle);
                float t = ring == 0 ? 0 : ring == 1 ? .42f : ring == 2 ? .81f : (k % 2 ? .91f : 1.f);
                float r = ring == 0 ? .18f : ring == 1 ? 1.f : ring == 2 ? .78f : (k % 2 ? .79f : 1.04f);
                Vec p = root + (dir * (2.52f * t) + radial * r) * size;
                Vec n = normalized(radial + dir * (ring == 0 ? -.75f : ring == 3 ? .78f : .19f));
                Vec tint = c * (.56f + .64f * t + .075f * (k % 2));
                m.vertices.push_back(plantPoint(p, n, tint, Pattern::Fibre, .5f + .5f * cosf(angle), t));
                if (ring) {
                    unsigned a = base + 8 * (ring - 1) + k, b = base + 8 * (ring - 1) + (k + 1) % 8;
                    for (unsigned index : {a, b, b + 8, a, b + 8, a + 8}) m.indices.push_back(uint16_t(index));
                }
            }
        }
        m.vertices.push_back(plantPoint(root + dir * (size * 1.95f), dir, c * .4f, Pattern::Fibre, .5f, .76f));
        for (unsigned k = 0; k < 8; ++k)
            for (unsigned index : {24 + k, 24 + (k + 1) % 8, 32u}) m.indices.push_back(uint16_t(base + index));
        reduce(first, base, {0, 8, 10, 0, 10, 12, 0, 12, 14, 0, 14, 8,
                             32, 10, 8, 32, 12, 10, 32, 14, 12, 32, 8, 14});
    }

    // The outer fronds arch back down. The inner ones are still unfurling.
    Mesh bracken() {
        Vec stalk = {.54f, .32f, .105f};
        for (int i = 0; i < 12; ++i) {
            Vec d = along(i * 2.39996f + .38f * noise(i, 2)), side = axis(d);
            float spread = (i + .5f) / 12.f;
            float reach = (.33f + .78f * spread) * (.87f + .25f * noise(i, 3));
            float rise = (.84f - .61f * spread) * (.83f + .24f * noise(i, 4));
            auto arch = [&](float t) {
                return d * (.07f + reach * t * (.48f + .52f * t)) +
                       z * (rise * t + (.10f + .25f * spread) * sinf(3.14159f * t) - .045f);
            };
            Vec gold = mix({.77f, .325f, .057f}, {1.f, .78f, .22f}, noise(i, 5));
            for (int j = 0; j < 8; ++j) {
                float t = j * .125f;
                Vec a = arch(t), b = arch(t + .125f);
                stem(a, b, .018f - .014f * t, .016f - .014f * t, stalk, gold);
                if (!j) continue;
                Vec forward = normalized(b - a);
                for (float sign : {-1.f, 1.f}) {
                    float size = (.13f + .21f * sinf(3.14159f * t)) * (1.05f - .38f * t);
                    Vec dir = normalized(forward * (.44f + .63f * t) + side * sign + z * (noise(i, j + 8) - .46f) * .5f);
                    Vec p = mix(a, b, sign > 0 ? .15f : .42f);
                    leaf(p, p + dir * size, size * .235f, .036f, gold * .59f, gold * (1.f + .18f * t), Pattern::Pinna);
                }
            }
            leaf(arch(.91f), arch(1.f) + d * .095f, .039f, .018f, gold * .76f, gold);
        }
        return finish();
    }
    Mesh bunch(Model type) {
        const bool reed = type == Reeds || type == Cattails;
        const bool desert = type == Bunchgrass;
        const bool coast = type == SeaOats, farm = type == Wheat;
        Vec deep = reed ? Vec{.145f, .31f, .072f} : desert ? Vec{.48f, .34f, .18f} : Vec{.265f, .32f, .08f};
        Vec pale = reed     ? Vec{.54f, .78f, .195f}
                   : coast  ? Vec{.76f, .80f, .41f}
                   : desert ? Vec{1.f, .805f, .41f}
                   : farm   ? Vec{.95f, .855f, .39f}
                            : Vec{.65f, .77f, .25f};
        for (int i = 0; i < (reed ? 45 : 59); ++i) {
            float e = noise(i, 0), q = noise(i, 1);
            Vec d = along(i * 2.39996f + e * .38f), s = axis(d);
            Vec base = d * (.04f + .18f * q) - z * .035f;
            float reach = (.24f + .58f * q) * (reed ? .76f : 1.f),
                  height = (.83f + .24f * e - .53f * q) * (reed    ? 1.35f
                                                           : coast ? 1.03f
                                                                   : .9f);
            float width = (.026f + .027f * noise(i, 2)) * (reed ? 1.19f : 1.f);
            Vec p = base;
            Vec side = s * width;
            Vec c = deep * (.80f + .43f * e);
            for (int j = 1; j <= 4; j++) {
                float t = .25f * j;
                Vec b = base + d * (reach * t * (.25f + .75f * t)) +
                        z * (height * t + (.12f + .15f * q) * sinf(t * 3.14159f)) + s * (.14f * (e - .5f) * t);
                Vec r = (s + d * (.46f * t)) * ((1.f - t * t * .98f) * width);
                Vec h = mix(deep, pale, t * (.63f + .37f * noise(i, 3))) * (1.f + .28f * noise(i, 4));
                blade(p, b, side, r, c, h, .48f, t - .25f, t);
                p = b;
                side = r;
                c = h;
            }
        }
        for (int i = 0; i < (reed ? 5 : 10); ++i) {
            Vec d = along(i * 2.412f), s = axis(d);
            float q = noise(i, 6), e = noise(i, 7);
            Vec base = d * (.04f + .155f * e);
            Vec v = z * (reed ? 1.17f + .44f * q : .79f + .39f * q) + d * (.16f + e * .26f);
            Vec tip = base + v, unit = normalized(v);
            Vec stemTint = reed ? Vec{.58f, .68f, .28f} : Vec{.84f, .72f, .36f};
            stem(base, tip, .015f, .009f, deep, stemTint);
            if (reed) {
                Vec head = tip + unit * (.20f + .06f * e);
                stem(tip, head, .046f, .038f, Vec{.25f, .13f, .062f}, Vec{.52f, .29f, .105f});
                stem(head, head + unit * .07f, .011f, .005f, stemTint, stemTint);
            } else {
                Vec gold = coast ? Vec{.965f, .86f, .59f} : Vec{1.f, .865f, .51f};
                stem(tip, tip + unit * .20f, .012f, .004f, stemTint, gold);
                for (int l = 0; l < 5; l++) {
                    float w = 1 - l * .096f;
                    Vec a = tip + unit * (l * .035f);
                    Vec b = a + unit * (.086f * w) + s * ((l & 1 ? 1.f : -1.f) * .045f * w);
                    blade(a, b, d * (.021f * w), d * .004f, gold * .87f, gold);
                    blade(a, b, s * (.023f * w), s * .003f, gold * .89f, gold);
                }
            }
        }
        return finish();
    }
    Mesh low(Model type) {
        const bool winter = type == Winterberry || type == LowJuniper;
        const bool snow = type == FrostedJuniper, dry = type == Sagebrush;
        const bool pine = winter || snow || type == AlpineJuniper;
        const bool pink = type == Heather, berry = type == Winterberry || type == Hawthorn;
        const bool flowers = berry || pink || type == WildRose;
        Vec deep = pine ? Vec{.105f, .247f, .202f} : dry ? Vec{.41f, .53f, .45f} : Vec{.112f, .305f, .065f};
        Vec light = pine ? Vec{.42f, .68f, .57f} : dry ? Vec{.80f, 1.f, 1.f} : Vec{.62f, .835f, .29f};
        Vec bark = berry ? Vec{.45f, .205f, .09f} : Vec{.29f, .23f, .13f};
        const int count = dry ? 21 : 16;
        for (int i = 0; i < count; i++) {
            float u = noise(i, 72), q = (i + .4f) / float(count);
            Vec d = along(i * 2.39996f + u * .4f), s = axis(d);
            float reach = (.19f + q * .68f) * (.76f + noise(i, 62) * .46f);
            float h = (1.f - .62f * q) * (.75f + .37f * noise(i, 5)) *
                      (pink      ? .62f
                       : pine    ? .68f
                       : dry     ? .94f
                       : flowers ? 1.18f
                                 : .83f);
            float drift = .17f * (noise(i, 56) - .5f);
            auto arch = [&](float t) {
                return d * (reach * (.10f + t * .64f + t * t * .34f)) + s * (sinf(5.f * t + u) * drift * t) +
                       z * (h * t + (.053f + q * .08f) * sinf(t * 3.14f) - .041f);
            };
            for (int j = 0; j < 3; j++) {
                float q0 = j / 3.f;
                stem(arch(q0), arch(q0 + .333f), .020f - .012f * q0, .016f - .012f * q0, bark * .88f, bark);
            }
            for (int j = 0; j < 3; j++) {
                float yaw = (j == 0 ? 0.f : j == 1 ? 1.f : -1.f) * (.57f + .48f * noise(i, 39 + j));
                float to = j == 0 ? .47f : .35f + .23f * noise(i, 3 + j);
                Vec start = arch(to);
                Vec axisdir = normalized(d * cosf(yaw) + s * sinf(yaw) + z * (.31f + .53f * (1.f - q)));
                Vec end = (j == 0 ? arch(1.f) : start + axisdir * (.20f + .25f * noise(i, 21 + j)));
                Vec v = normalized(end - start), side = normalized(axis(v));
                if (j) stem(start, end, .012f, .005f, bark, bark);
                float tone = .78f + .34f * noise(i, 83 + j);
                int rows = pine ? 8 : 5;
                if (!(winter && berry))
                    for (int r = 0; r < rows; r++) {
                        float t = (r + .24f) / rows;
                        for (float sign : {-1.f, 1.f}) {
                            float rand = noise(i * 7 + j, 30 + r * 3 + (sign > 0 ? 1 : 0));
                            Vec p = mix(start, end, t + .072f * (rand - .5f));
                            float aspect = pine ? .174f : dry ? .34f : .412f;
                            float size = (.175f + .098f * rand) * (1.f - .35f * t) * (j ? .75f : 1.f) *
                                         (pine  ? .95f
                                          : dry ? .92f
                                                : 1.05f);
                            Vec dir =
                                normalized(v * (.39f + t * .54f) + side * (sign * (.52f + rand * .47f)) +
                                           z * ((pine ? .09f : .22f) + .60f * (noise(i * 8 + j, r + 1) - .43f)));
                            Vec a = mix(deep, light, .21f + .22f * t) * tone;
                            Vec b = mix(deep, light, .60f + .38f * rand) * tone;
                            if (snow || winter) {
                                b = mix(b, {.82f, .9f, .96f}, .42f + .46f * rand);
                                a = mix(a, {.73f, .82f, .87f}, .21f + .30f * t);
                            }
                            leaf(p, p + dir * size, size * aspect, size * (.023f + .10f * rand), a, b,
                                 pine ? Pattern::Needle : Pattern::Broad);
                        }
                    }
                if (winter && berry) {
                    for (int q = 0; q < 3; q++) {
                        float at = .47f + .14f * q;
                        Vec twig = mix(start, end, at);
                        Vec tip = twig + v * (.044f + .1f * noise(j + i, q)) +
                                  side * ((q == 1 ? -.098f : .09f) * (.7f + noise(i, 16 + q))) +
                                  z * (.07f + .07f * noise(j + i, 38 + q));
                        stem(twig, tip, .005f, .002f, bark, bark * .92f);
                        if (noise(j + i, 21 + q) > .5f) bud(mix(twig, tip, .66f), .021f, .022f, {.73f, .07f, .024f});
                    }
                }
                if (berry) {
                    if ((!j && i % 3 != 1) || noise(i, 7 + j) > .77f) {
                        for (int k = 0; k < 3; k++) {
                            Vec target = end + along(k * 2.19f + i) * (.027f + .041f * noise(i, k + 57)) +
                                         z * (.025f + .057f * noise(i, k + 27));
                            stem(end, target, .005f, .005f, bark, bark);
                            float r = .029f + .010f * noise(i, k + 83);
                            bud(target, r, r * 1.14f, {.93f, .125f, .051f});
                        }
                    }
                } else if (pink && (!j || noise(i, 26 + j) > .70f)) {
                    Vec wand = z * (.24f + .14f * noise(i, 3 + j)) + d * .074f;
                    stem(end, end + wand, .007f, .005f, bark, bark);
                    for (int l = 0; l < 6; l++) {
                        Vec c = mix(Vec{.66f, .28f, .69f}, Vec{.97f, .69f, 1.f}, l / 6.f);
                        const float age = noise(i * 3 + j, 110 + l);
                        const float size = (.86f + .27f * age) * (1.f - .065f * l);
                        Vec base = end + wand * ((l + .25f * (age - .5f)) / 5.f);
                        Vec dir = normalized(along(l * 2.4f + u) + z * (.44f + .21f * l + .44f * age));
                        bell(base, dir, .043f * size, c * (.85f + .26f * age));
                    }
                } else if (flowers && (!j || noise(i, 26 + j) > .74f)) {
                    float r = .091f + .027f * noise(i, 42 + j);
                    Vec tip = end + z * .063f;
                    for (int k = 0; k < 5; k++) {
                        Vec dir = along(1.2566f * k + u);
                        Vec p = tip + dir * r + z * (.055f * noise(i, k + 49) + .031f);
                        Vec c = pink ? Vec{.95f, .55f, .975f} : Vec{1.f, .99f, .955f};
                        leaf(tip, p, r * .475f, .012f, c * .93f, c * 1.16f);
                    }
                    bud(tip + z * .034f, .034f, .046f, {1.f, .75f, .17f});
                } else if (!berry) {
                    leaf(end - v * .034f, end + v * .132f, pine ? .027f : .044f, .02f, deep, light,
                         pine ? Pattern::Needle : Pattern::Broad);
                }
            }
        }
        return finish();
    }
    Mesh palm() {
        for (int i = 0; i < 10; i++) {
            float q = i / 9.f, e = noise(i, 155);
            Vec d = along(2.39996f * i + e * .28f), side = axis(d);
            float reach = .34f + .70f * q;
            float rise = (1.32f - .79f * q) * (.81f + .30f * e);
            auto mid = [&](float t) {
                return d * (reach * (.42f * t + .58f * t * t)) + z * (rise * t + .32f * sinf(t * 3.14159f) - .05f);
            };
            for (int j = 0; j < 11; j++) {
                float t = j / 11.f;
                Vec p = mid(t), p1 = mid(t + 1.f / 11.f);
                Vec shaft = {.42f, .504f, .145f};
                stem(p, p1, .019f - .012f * t, .017f - .011f * t, shaft * .83f, shaft);
                if (j < 3) continue;
                for (float s : {-1.f, 1.f}) {
                    float size =
                        (.19f + .16f * sinf(t * 3.142f)) * (.78f + .31f * noise(i, 7 * j + (s > 0 ? 8 : 10)));
                    Vec tip =
                        p + (side * (s * (1.f - t * .45f)) + d * (.25f + .35f * t) + z * (.17f - .34f * t)) * size;
                    Vec c = Vec{.55f, .764f, .213f} * (.65f + .42f * noise(i, 54 + j));
                    leaf(p, tip, size * .139f, size * .205f, c * .72f, c * 1.32f, Pattern::Needle);
                }
            }
        }
        return finish();
    }
    Mesh fan() {
        for (int i = 0; i < 9; i++) {
            Vec d = along(i * 2.404f), s = axis(d);
            float q = noise(i, 32), slope = .36f + 1.05f * noise(i, 33);
            Vec stalk = d * (.25f + .18f * q) + z * (.28f + .38f * slope), low = {.22f, .34f, .076f};
            stem(z * (-.03f), stalk, .041f, .016f, low, {.45f, .56f, .18f});
            for (int k = -6; k <= 6; k++) {
                float a = k * .18f + .035f * noise(i, k + 42);
                Vec out = d * cosf(a) + s * sinf(a);
                float extent = (.384f + .31f * q + .19f * noise(i, k + 42)) * (1.f - .14f * fabsf(a));
                Vec p = stalk + out * extent + z * ((slope - .53f) * extent * .79f - .10f * fabsf(a));
                Vec mid = mix(stalk, p, .55f) + z * .12f;
                Vec hi = Vec{.53f, .80f, .26f} * (.72f + .35f * noise(i, k + 73));
                blade(stalk, mid, axis(out) * .018f, axis(out) * (.063f * extent + .008f), low, hi * .77f, .38f, 0, .55f);
                blade(mid, p, axis(out) * (.063f * extent + .008f), axis(out) * .006f, hi * .77f, hi, .38f, .55f, 1);
            }
        }
        return finish();
    }
};

struct Cultivar : PlantMesh {
    static constexpr float turn = 2.39996323f;
    bool full;
    int seed;
    // Reuse a form seed within each palette, independent of the map's load order.
    Cultivar(Model model, bool alternate, CoverDetail* lod)
        : PlantMesh(lod), full(alternate), seed(77 + 31 * (2 * ((model - SeaGrape) % 3) + int(alternate))) {}
    float r(int a, int b) { return art::randomAt(a, b, seed); }
    Vec radial(int i, int b = 1) { return along(i * turn + .65f * r(i, b) + .45f * seed); }

    void tri(unsigned a, unsigned b, unsigned c) {
        for (unsigned idx : {a, b, c})
            m.indices.push_back(uint16_t(idx));
    }

    void pipe(Vec a, Vec b, float w, float w2, Vec c, Vec c2, int sides = 6) {
        Vec u = normalized(b - a);
        Vec h = normalized(Vec{u.z, 0, -u.x});
        if (dot(h, h) < .9f) h = {1, 0, 0};
        Vec v = {u.y * h.z - u.z * h.y, u.z * h.x - u.x * h.z, u.x * h.y - u.y * h.x};
        unsigned first = m.vertices.size();
        for (int j = 0; j < sides; ++j) {
            float t = art::Tau * j / sides;
            Vec n = h * cosf(t) + v * sinf(t);
            float across = .5f + .5f * cosf(t);
            m.vertices.push_back(plantPoint(a + n * w, normalized(n + z * .14f), c, Pattern::Fibre, across, 0));
            m.vertices.push_back(plantPoint(b + n * w2, normalized(n + z * .16f), c2, Pattern::Fibre, across, 1));
        }
        for (int j = 0; j < sides; ++j) {
            unsigned i = first + 2 * j, k = first + 2 * ((j + 1) % sides);
            tri(i, k, k + 1);
            tri(i, k + 1, i + 1);
        }
    }
    // Blade, leaf or petal with a raised midrib and curved shoulders.

    void lobed(Vec a, Vec v, Vec s, float w, float arc, float fold, Vec dark, Vec bright, int kind = 0, int steps = 6,
               float twist = .02f) {
        unsigned base = m.vertices.size();
        const float roll = noise(base, 916) - .5f;
        twist += .24f * roll;
        arc += .19f * roll * w;
        const Pattern pattern = kind == 1 || kind == 2 ? Pattern::Fibre : Pattern::Veined;
        const unsigned first = m.indices.size();
        Vec n = normal(v, s);
        n = normalized(n + z * .42f);
        for (int j = 0; j <= steps; j++) {
            float t = float(j) / steps, sw = sinf(3.14159f * t);
            float width = kind == 1   ? (.09f + .95f * powf(sw, .52f)) * (.72f + .42f * t)
                          : kind == 2 ? (1.f - t) * (.84f + .95f * t) + .053f
                          : kind == 3 ? .15f + .87f * powf(sw, .5f)
                          : kind == 4 ? .04f + .96f * sqrtf(4.f * t * (1.f - t))
                          : kind == 5 ? .04f + .94f * powf(sw, .38f) * (j % 2 ? .895f : 1.f)
                                      : .045f + .94f * powf(sw, .65f);
            Vec p = a + v * t + z * (arc * sw);
            for (int k = -1; k <= 1; k++) {
                float sign = float(k), bend = w * width * (sign * sign * fold + sign * twist * (t - .5f));
                Vec pt = p + s * (w * width * sign) + z * bend;
                Vec nn =
                    n - s * (sign * fold * 1.4f + twist * (t - .5f)) + (normalized(v) * ((t - .5f) * arc * 1.9f));
                Vec co = mix(dark, bright, t) * (.96f + .075f * sign + .075f * (k == 0));
                m.vertices.push_back(plantPoint(pt, normalized(nn), co, pattern,
                                                .5f + (roll > 0 ? .5f : -.5f) * sign, t));
            }
            if (j)
                for (int side = 0; side < 2; side++) {
                    auto k = base + 3 * (j - 1) + side;
                    tri(k, k + 1, k + 4);
                    tri(k, k + 4, k + 3);
                }
        }
        // Preserve the widest cross-section of a curved petal.
        const unsigned mid = 3 * (steps / 2), end = 3 * steps;
        reduce(first, base, {0, 2, mid + 2, 0, mid + 2, mid, mid, mid + 2, end + 2, mid, end + 2, end});
    }

    void flower(Vec root, Vec center, float size, Vec lo, Vec hi, Vec eye, int petals, float flare, int id) {
        float angle = 5.9f * r(id, 39);
        Vec tilt = normalized(center - root);
        for (int k = 0; k < petals; k++) {
            Vec dir = along(angle + art::Tau * k / petals);
            Vec end = (dir + tilt * flare + z * ((r(id + k, 77) - .5f) * .32f)) * size;
            lobed(center, end, axis(dir), size * (3.36f / petals), -.14f * size, .31f, lo,
                  hi * (.86f + .21f * r(k + id, 81)), 1, 4, .31f);
        }
        bud(center + tilt * size * .14f, .245f * size, .235f * size, eye);
    }

    void sprays(Vec stem0, Vec end, float width, Vec base, Vec tip, int id, int amount = 8) {
        Vec forward = normalized(end - stem0), side = normalized(axis(end - stem0));
        stem(stem0, end, width * .048f, width * .012f, base, tip);
        for (int i = 0; i < amount; i++) {
            float t = (i + .14f) / amount;
            Vec a = mix(stem0, end, t);
            for (float sign : {-1.f, 1.f}) {
                float v = r(i + id, sign < 0 ? 51 : 58);
                Vec dir = normalized(forward * (.68f + .55f * t) + side * (sign * (.66f + v * .42f)) +
                                     z * (v * .67f - .22f));
                float size = width * (.72f + .35f * v) * (1.f - t * .48f);
                leaf(a, a + dir * size, size * (r(id, 92) * .064f + .151f), size * .094f, base,
                     tip * (.9f + .15f * v), Pattern::Needle);
            }
        }
    }

    // A mat of evergreen shoots with small bells near the frosted tips.
    void winterHeath() {
        Vec dark = {.105f, .235f, .18f}, green = {.34f, .58f, .4f}, frost = {.88f, .94f, 1.f};
        int shoots = full ? 17 : 12;
        for (int i = 0; i < shoots; ++i) {
            float spread = (i + .5f) / shoots;
            Vec d = radial(i), side = axis(d);
            float reach = (.13f + .72f * spread) * (.83f + .28f * r(i, 2));
            float rise = (.62f - .29f * spread) * (full ? 1.f : .85f) * (.81f + .3f * r(i, 3));
            Vec foot = d * .055f - z * .04f, tip = d * reach + z * rise;
            Vec knee = mix(foot, tip, .55f) + d * .08f + z * .04f;
            sprays(foot, knee, .18f, dark, green, i, 5);
            for (int j = -1; j <= 1; ++j) {
                int id = i * 3 + j + 1;
                Vec end = tip + side * (.18f * j) + z * (.13f * r(id, 4) - (j ? .095f : 0.f));
                Vec light = mix(green, frost, .25f + .58f * r(id, 5));
                sprays(knee, end, .19f, dark * 1.4f, light, id, 6);
                if (r(id, 6) < .45f) {
                    for (int k = 0; k < 3; ++k) {
                        Vec p = mix(knee, end, .69f + k * .14f) + side * (k % 2 ? .036f : -.036f);
                        bud(p, .032f, .052f, mix({.79f, .33f, .51f}, {1.f, .84f, .93f}, r(id, k + 8)));
                    }
                }
            }
        }
    }

    // Many short shoots from the ground, with russet leaves on the outer twigs.
    void blueberry() {
        Vec bark = {.48f, .21f, .085f};
        int shoots = full ? 13 : 9;
        for (int i = 0; i < shoots; ++i) {
            float spread = (i + .5f) / shoots;
            Vec d = radial(i), side = axis(d);
            float rise = (.67f - .35f * spread) * (full ? 1.f : .86f) * (.8f + .33f * r(i, 2));
            float reach = (.19f + .62f * spread) * (.82f + .32f * r(i, 3));
            Vec root = d * .085f - z * .045f, tip = d * reach + z * rise;
            stem(root, tip, .021f, .006f, bark * .64f, bark);
            for (int j = 0; j < 5; ++j) {
                int id = i * 5 + j;
                Vec a = mix(root, tip, .21f + .18f * j);
                Vec v = d * .11f + side * (j % 2 ? .19f : -.19f) + z * (.08f + .12f * r(id, 4));
                Vec red = mix({.66f, .085f, .064f}, {1.f, .54f, .095f}, r(id, 5));
                stem(a, a + v, .009f, .003f, bark, red);
                for (int k = 0; k < 5; ++k) {
                    Vec dir = normalized(v + radial(id * 5 + k) * .26f - z * (.21f * r(id, k + 8)));
                    Vec p = a + v * (.16f + .205f * k);
                    float size = .18f + .1f * r(id, 21 + k);
                    leaf(p, p + dir * size, .42f * size, .034f, red * .57f, red * (1.f + .31f * r(id, k + 15)));
                }
            }
        }
    }

    void fir(Model type) {
        const bool ice = type == WindBentPine;
        Vec bark = {.47f, .249f, .108f}, green = ice ? Vec{.24f, .43f, .38f} : Vec{.37f, .62f, .24f};
        Vec frost = {.93f, 1.f, 1.f};
        int count = ice ? (full ? 3 : 2) : (full ? 6 : 4);
        for (int limb = 0; limb < count; limb++) {
            Vec push = ice ? Vec{.79f, -.27f, 0} * (1.f - limb * .14f) + along(limb * 2.45f) * .37f
                           : radial(limb) * (.71f + .21f * r(limb, 2));
            float height = (ice ? (full ? 1.06f : .7f) : (full ? .88f : .6f)) * (.77f + .28f * r(limb, 19));
            auto core = [&](float t) {
                return push * (t * t * .68f + .32f * t) + axis(push) * (.145f * sinf(t * 7.45f + limb) * t) +
                       z * (-.05f + t * height);
            };
            int levels = ice ? 4 : 3;
            for (int l = 0; l <= levels; l++) {
                float t = .18f + .82f * l / levels;
                Vec here = core(t), past = core(l ? t - .82f / levels : 0);
                pipe(past, here, .056f * (1.05f - t + .82f / levels), .056f * (1.05f - t), bark * .64f, bark);
                if (l == levels) {
                    sprays(past, here + z * .12f, .136f, green * .4f, green * 1.2f, l, 6);
                    continue;
                }
                int branches = ice ? 5 : 4;
                for (int j = 0; j < branches; j++) {
                    int id = limb * 111 + l * 8 + j;
                    Vec d = along(j * (6.2832f / branches) + l * 2.13f + r(id, 14) * .63f);
                    float len = (ice ? .63f : .61f) * (1.14f - t * .93f) * (.74f + r(id, 3) * .41f);
                    Vec arm = d * len + push * .12f;
                    Vec end = here + arm + z * (.08f + (.31f * r(id, 4) - .27f) * len);
                    stem(here, end, .023f, .008f, bark * .62f, bark);
                    constexpr int off = 3;
                    for (int side = 0; side < off; side++) {
                        Vec base = mix(here, end, .18f + side * .172f);
                        Vec tip = side == off - 1
                                      ? end + z * .078f
                                      : base + (d * .63f + axis(d) * (side % 2 ? .73f : -.73f)) * (.62f * len) +
                                            z * (.1f + .065f * r(id, side + 7));
                        float snow = ice ? .36f + .48f * r(id, 14 + side) : 0.f;
                        Vec tone = mix(green * (.92f + .26f * r(id, 9)), frost, snow);
                        sprays(base, tip, .121f + .275f * len, green * .56f, tone * (1.1f + t * .26f), id + side, 6);
                        if (ice && r(id + side, 11) > .33f)
                            sprays(base + z * .09f, tip + z * .066f, .086f + .17f * len, green, frost, id * 8 + side,
                                   5);
                    }
                }
            }
        }
    }

    void sedge() {
        Vec dry = {.95f, .735f, .39f}, rim = {1.f, .94f, .78f};
        int num = full ? 82 : 49;
        for (int i = 0; i < num; i++) {
            float t = i / float(num), q = r(i, 2), spread = .14f + .83f * t;
            Vec d = radial(i), s = axis(d);
            float h = (.80f - .46f * t) * (full ? 1.26f : .94f) * (.65f + .51f * q);
            float w = .021f + .024f * r(i, 14);
            Vec p = d * (.165f * r(i, 5)) - z * .047f;
            Vec tint = mix(dry, rim, .61f * r(i, 13));
            auto line = [&](float u) {
                return p + d * (spread * (u * u * .81f + .19f * u)) + s * (.08f * sinf(u * 5 + i) * u) +
                       z * (h * (u + .42f * sinf(u * 3.142f)) - .26f * u * u * t);
            };
            for (int j = 0; j < 5; j++) {
                float a = j / 5.f, b = a + .2f;
                blade(line(a), line(b), s * w * (1.05f - a), s * w * (1.05f - b), tint * (.47f + .66f * a),
                      tint * (.47f + .66f * b));
            }
            if (i % 11 == 0) {
                Vec tip = p + z * ((full ? .93f : .66f) + .52f * r(i, 91)) + d * (.27f + .45f * r(i, 82));
                stem(p, tip, .009f, .005f, dry * .62f, dry);
                for (int l = 0; l < 5; l++) {
                    Vec shoot =
                        tip + z * (l * .034f) + d * (l * .023f) + s * ((l % 2 ? .029f : -.029f) * (1 - l * .12f));
                    bud(shoot, .022f, .05f, rim * (.74f + .24f * r(i, l + 44)));
                }
            }
        }
    }

    void twig(Model type) {
        const bool red = type == RedTwigDogwood;
        int stems = red ? (full ? 10 : 6) : (full ? 5 : 3);
        Vec base = red ? Vec{.43f, .13f, .082f} : Vec{.44f, .36f, .29f};
        Vec bark = red ? Vec{.715f, .135f, .10f} : Vec{.96f, .904f, .797f};
        Vec tips = red ? Vec{.87f, .29f, .126f} : Vec{.55f, .40f, .26f};
        for (int i = 0; i < stems; i++) {
            Vec d = radial(i), s = axis(d);
            float h = (red ? 1.21f : 1.23f) * (full ? 1.17f : .90f) * (.62f + .49f * r(i, 1));
            float reach = .82f * (.29f + .92f * r(i, 16));
            Vec foot = d * (.12f * r(i, 14)) - z * .065f;
            auto branch = [&](float t) {
                return foot + d * reach * t * (.57f + .45f * t) + s * (.058f * sinf(t * 8 + i)) * t + z * h * t;
            };
            for (int j = 0; j < 6; j++) {
                float a = j / 6.f, b = a + .166667f;
                Vec start = branch(a), end = branch(b);
                float width = red ? .025f : .033f;
                pipe(start, end, width * (1.19f - a), width * (1.19f - b), mix(base, bark, .5f + a * .5f), bark, 5);
                if (!red && j < 5) {
                    pipe(mix(start, end, .44f), mix(start, end, .51f), width * (1.22f - a), width * (1.22f - a),
                         base * .46f, base, 5);
                }
                if (j < 1) continue;
                int id = i * 17 + j;
                Vec v = normalized(d * .44f + s * (j % 2 ? .76f : -.76f) + z * (.42f + .51f * r(id, 15)));
                Vec finish = end + v * ((.30f + .32f * r(id, 1)) * (1.f - a * .35f));
                stem(end, finish, .012f, .004f, bark, tips);
                for (int k = 0; k < 3; k++) {
                    Vec at = mix(end, finish, .29f + k * .304f);
                    Vec point =
                        at + (v * .64f + axis(v) * (k % 2 ? -.44f : .54f) + z * .45f) * (.12f + .19f * r(id, k + 4));
                    stem(at, point, .006f, .0025f, tips, tips * 1.1f);
                    if (!red && r(id, k + 23) > .46f) {
                        Vec tip = point - z * (.085f + .065f * r(id, 33));
                        pipe(point, tip, .017f, .011f, tips, Vec{.68f, .48f, .22f}, 5);
                    } else if (red && k % 2 == 0)
                        bud(point, .015f, .023f, tips);
                }
            }
        }
    }

    void cotton() {
        Vec tan = {.803f, .682f, .414f}, olive = {.368f, .47f, .224f}, pale = {.939f, .959f, .879f};
        int n = full ? 89 : 53;
        for (int i = 0; i < n; i++) {
            Vec d = radial(i);
            float t = i / float(n);
            Vec a = d * (.07f + .13f * r(i, 11)) - z * .034f;
            Vec delta = d * (.14f + .605f * t) + z * ((1 - t * .87f) * (.35f + .39f * r(i, 6)));
            Vec hue = mix(olive, tan, r(i, 31));
            lobed(a, delta, axis(d), .023f + .016f * r(i, 7), .13f + .08f * r(i, 8), .28f, olive * .53f,
                  mix(hue, pale, .27f * r(i, 6)), 2, 5);
        }
        for (int i = 0; i < (full ? 11 : 5); i++) {
            Vec d = radial(i);
            Vec a = d * .13f - z * .038f, head = d * (.16f + .58f * r(i, 48)) + z * (.72f + .53f * r(i, 42));
            Vec bend = mix(a, head, .63f) + z * .13f - d * .09f;
            stem(a, bend, .010f, .008f, olive * .75f, tan);
            stem(bend, head, .009f, .007f, tan, olive);
            float w = .062f + .029f * r(i, 72);
            bud(head, w, 1.84f * w, pale);
            for (int j = 0; j < 20; j++) {
                Vec dir = radial(j);
                Vec p = head + dir * (w * .61f);
                Vec tip = head + dir * (w * (.77f + .53f * r(i, j + 16))) + z * (w * (-1.43f + .26f * r(j, i)));
                blade(p + z * (1.02f * w), tip, axis(dir) * .016f, axis(dir) * .004f, pale * 1.33f, pale * .85f);
            }
        }
    }

    void fernFan() {
        Vec dry = {.512f, .591f, .163f}, green = {.354f, .72f, .207f}, deep = {.075f, .245f, .073f};
        int n = full ? 16 : 10;
        for (int i = 0; i < n; i++) {
            Vec d = radial(i), s = axis(d);
            float t = (i + .4f) / n, h = (.91f - .63f * t) * (.86f + .29f * r(i, 17));
            auto curve = [&](float a) {
                return d * ((.37f + .77f * t) * a * a + .086f * a) + s * (.083f * sinf(4.62f * a + i) * a) +
                       z * (h * a + .427f * sinf(a * 3.14f) - .065f);
            };
            Vec tone = mix(green, Vec{.698f, .943f, .316f}, r(i, 8));
            int count = 13;
            for (int l = 0; l < count; l++) {
                float q = l / float(count);
                Vec a = curve(q), b = curve(q + 1.f / count);
                stem(a, b, .013f - .008f * q, .012f - .008f * q, dry * .51f, dry);
                if (l < 3) continue;
                Vec v = normalized(b - a), side = normalized(axis(v));
                for (float sign : {-1, 1}) {
                    Vec p = mix(a, b, sign > 0 ? .55f : .099f);
                    float len = (.16f + .11f * r(i, l + 23)) * sinf((q - .05f) * 3.19f) * (.98f + .23f * t);
                    Vec point =
                        normalized(v * (.34f + .19f * q) + side * sign + z * (r(i, 42 + l) * .48f - .168f)) * len;
                    lobed(p, point, normalized(axis(point)), len * .214f, .026f, .14f, mix(deep, green, .36f),
                          tone * (.64f + .44f * q), 5, 5, .18f);
                }
            }
        }
    }

    void rosette(Model type) {
        const bool jade = type == Houseleek, coast = type == ScrewPine;
        int count = full ? (jade ? 6 : coast ? 3 : 2) : 1;
        for (int ro = 0; ro < count; ro++) {
            float scale = (ro ? .55f + .18f * r(ro, 4) : 1.f) *
                          (jade    ? .77f
                           : coast ? 1.13f
                                   : 1.f) *
                          (full ? 1.0f : .82f);
            Vec origin = ro ? radial(ro) * (.46f + .35f * r(ro, 91)) : Vec{0, 0, 0};
            Vec core = origin + z * (coast ? .42f * scale : 0.f);
            if (coast)
                pipe(origin - z * .12f, core + z * .08f, .118f, .151f, Vec{.35f, .215f, .11f}, Vec{.68f, .53f, .25f},
                     8);
            int count = jade ? 36 : coast ? 44 : 61;
            for (int j = 0; j < count; j++) {
                int id = j + ro * 58;
                float a = j / float(count), tone = r(id, 27);
                Vec d = radial(id, 3), s = axis(d);
                float len = (.82f + .28f * tone) * (jade ? .37f + .65f * a : coast ? 1.22f : 1.15f);
                float tilt = 1.50f - (jade ? 1.31f : coast ? 1.87f : 1.54f) * a + (.22f * r(id, 11) - .1f);
                float width = (jade    ? .18f
                               : coast ? .062f
                                       : .043f) *
                              scale * (.71f + .47f * r(id, 92)) * (jade ? len : 1.f);
                Vec start = core + d * (a * .14f * scale) - z * (.044f * a);
                Vec end = (d * cosf(tilt) + z * sinf(tilt)) * len * scale;
                Vec lo = jade ? Vec{.29f, .56f, .343f} : coast ? Vec{.15f, .34f, .037f} : Vec{.25f, .41f, .31f};
                Vec hi = jade    ? mix(Vec{.6f, 1.f, .724f}, Vec{.841f, .36f, .19f}, .04f + .55f * a)
                         : coast ? Vec{.60f, .92f, .18f}
                                 : Vec{.63f, .83f, .697f};
                hi = hi * (.73f + .46f * tone);
                if (!jade && a > .84f && r(id, 7) > .51f) hi = {.88f, .615f, .285f};
                lobed(start, end, s, width,
                      scale * (coast  ? .31f
                               : jade ? .009f
                                      : .078f * a),
                      jade ? .44f : .48f, lo, hi, jade ? 0 : 2, 7, .66f * (tone - .5f));
                if (!jade && j % 2) {
                    Vec line = start + end * .55f + z * (scale * (coast ? .31f : .078f * a) + .005f);
                    stem(start, line, .004f, .005f, hi * .52f, hi);
                    stem(line, start + end, .005f, .001f, hi, hi * 1.1f);
                }
            }
        }
    }

    void acacia() {
        Vec old = {.39f, .231f, .125f}, young = {.74f, .54f, .28f}, sage = {.73f, .84f, .32f};
        // Splay low branches from the root. Alternate trailing outer sprays
        // with upright inner ones to fill the centre and shade the base.
        int stems = full ? 7 : 5;
        for (int n = 0; n < stems; n++) {
            Vec d = radial(n), s = axis(d);
            float h = (full ? .55f : .43f) * (.74f + .42f * r(n, 25));
            Vec root = d * .083f - z * .07f;
            Vec joint = d * .19f + z * .085f;
            Vec arm = d * (.43f + .27f * r(n, 3)) + s * .125f + z * h;
            pipe(root, joint, .034f, .022f, old, young * .73f);
            pipe(joint, arm, .022f, .009f, young * .73f, young);
            for (int j = 0; j < 5; j++) {
                int id = n * 5 + j;
                Vec a = mix(joint, arm, .24f * j);
                Vec v = j == 0 ? d : j == 4 ? d * -.78f : radial(j + n * 9);
                Vec point = a + v * (.32f + .25f * r(id, 8)) + z * (.06f + .16f * r(id, 23));
                Vec knee = mix(a, point, .47f) + z * .044f;
                stem(a, knee, .015f, .01f, old, young);
                stem(knee, point, .01f, .006f, old, young);
                for (int k = 0; k < 4; k++) {
                    Vec start = mix(knee, point, .10f + .27f * k), dir = radial(k, id);
                    Vec finish = start + dir * (.17f + .15f * r(id, 19 + k)) + z * (.115f * r(id, 51 + k));
                    stem(start, start + dir * .075f + z * .082f, .009f, .0008f, young, Vec{1, .95f, .78f});
                    sprays(start, finish, .215f, sage * .59f, sage * (.77f + .45f * r(id, k + 61)), id + k, 5);
                }
            }
        }
    }

    void cactus() {
        Vec deep = {.184f, .414f, .195f}, light = {.61f, .80f, .375f};
        auto pad = [&](Vec base, Vec d, float h, float radius, float a, int n) {
            Vec up = z * cosf(a) + d * sinf(a), side = axis(d), face = d * cosf(a) - z * sinf(a);
            Vec core = base + up * (h * .46f);
            int rows = 8, cols = 12;
            unsigned index = m.vertices.size();
            for (int j = 0; j <= rows; j++) {
                float t = j / float(rows), ang = (t - .50f) * 3.118f, wide = cosf(ang) * (1.f + .16f * sinf(ang));
                for (int k = 0; k < cols; k++) {
                    float v = k * art::Tau / cols;
                    Vec normal = normalized(up * (sinf(ang) * .33f) + side * (cosf(v) * .42f) + face * sinf(v));
                    Vec p = core + up * (h * .5f * sinf(ang)) +
                            (side * cosf(v) + face * (sinf(v) * .34f)) * wide * radius;
                    Vec hue = mix(deep, light, .15f + .73f * t) * (.85f + .22f * r(n, k + 61));
                    m.vertices.push_back(plantPoint(p, normal, hue, Pattern::Fibre, .5f + .5f * cosf(v) * wide, t));
                    if (j) {
                        unsigned p0 = index + (j - 1) * cols + k, p1 = index + (j - 1) * cols + (k + 1) % cols;
                        tri(p0, p1, p0 + cols);
                        tri(p1, p1 + cols, p0 + cols);
                    }
                }
            }
            for (float sideSign : {-1.f, 1.f})
                for (int j = 0; j < 4; j++)
                    for (int k = -1; k <= 1; k++) {
                        float rise = (j - 1.5f) * .44f, t = k * .49f + .096f * (j % 2);
                        Vec spot = core + up * (h * rise * .5f) + side * (t * radius) +
                                   face * (sideSign * .34f * radius * sqrtf(1.f - t * t - rise * rise));
                        Vec sand = {.96f, .854f, .53f};
                        stem(spot - face * .015f * sideSign, spot + face * .046f * sideSign + z * .018f, .012f, .001f,
                             deep, sand);
                    }
            return base + up * (h * .82f);
        };
        int n = full ? 5 : 3;
        for (int i = 0; i < n; i++) {
            Vec d = radial(i), s = axis(d);
            float h = .54f + .26f * r(i, 7);
            Vec a = pad(d * .115f - z * .03f, d, h, .22f, .18f + i * .15f, i);
            for (int j = 0; j < (full ? 2 : 1); j++) {
                Vec u = normalized(d * .55f + s * (j ? .78f : -.68f));
                Vec p = pad(a + s * (j ? .112f : -.105f), u, .51f + .23f * r(i, 50 + j), .217f,
                            .39f + .46f * r(i, 27 + j), 19 + i + j);
                if (full && j == 0) {
                    Vec end = pad(p, u, .43f, .17f, .31f + r(i, 39) * .7f, 31 + i);
                    if (i % 2 == 0) bud(end + z * .07f, .076f, .149f, {.864f, .222f, .144f});
                }
            }
        }
    }

    void shrubby(Model type) {
        const bool grape = type == SeaGrape, hedge = type == Blackberry, pink = type == Oleander;
        int vines = grape ? (full ? 7 : 4) : full ? 11 : 7;
        Vec green = grape   ? Vec{.49f, .85f, .31f}
                    : hedge ? Vec{.445f, .73f, .18f}
                    : pink  ? Vec{.35f, .74f, .19f}
                            : Vec{.52f, .78f, .17f};
        Vec bark = {.515f, .273f, .139f};
        for (int i = 0; i < vines; i++) {
            float j = i / float(vines);
            float size = (full ? 1.05f : .84f) * (.79f + .37f * r(i, 4));
            Vec d = radial(i);
            float height = (hedge ? .96f : grape ? 1.06f : 1.35f) * (1.f - j * .54f) * size;
            auto shoot = [&](float t) {
                return d * (.18f + .75f * t * t) * (.35f + j * .72f) * size +
                       z * (height * (t + (hedge ? .31f : .121f) * sinf(3.1415f * t)) - .082f) +
                       axis(d) * (.088f * t * sinf(i + t * 7.f));
            };
            for (int k = 0; k < 4; k++)
                pipe(shoot(k * .25f), shoot(.25f * k + .25f), .035f - k * .006f, .029f - k * .006f, bark * .68f, bark,
                     5);
            for (int k = 0; k < (grape ? 6 : 8); k++) {
                int id = 13 * i + k;
                Vec a = shoot((grape ? .31f : .28f) + k * (grape ? .135f : .102f));
                float l = (grape ? .47f : pink ? .41f : hedge ? .25f : .334f) * (.77f + .39f * r(id, 13));
                Vec dir = normalized(d * (.4f + r(id, 7)) + axis(d) * (k % 2 ? .92f : -.84f) +
                                     z * (r(id, 24) * .94f - .17f));
                Vec u = normalized(axis(dir)), start = a + dir * l * .22f;
                stem(a, start, .008f, .006f, bark, green);
                Vec c = mix(green, grape ? Vec{.92f, .33f, .10f} : Vec{.78f, .905f, .245f},
                            powf(r(id, 8), grape ? 6 : 2));
                if (hedge && k > 4) c = c * .77f;
                int extra = pink ? 3 : grape ? 1 : 2;
                for (int q = 0; q < extra; q++) {
                    Vec v = normalized(dir * cosf(q * 1.7f) + u * sinf(q * 1.7f) + z * (r(id, 54 + q) * .51f - .20f));
                    Vec vec = v * l * (q ? .84f : 1.f);
                    Vec side = normalized(axis(v));
                    lobed(start, vec, side,
                          l * (grape  ? .46f
                               : pink ? .098f
                                      : .331f),
                          l * .158f, grape ? .145f : .235f, green * .44f, c,
                          grape  ? 4
                          : pink ? 0
                                 : 5,
                          grape ? 12 : 8, .35f * (r(id, q + 7) - .5f));
                    Vec mid = start + vec * .5f + z * (l * .16f);
                    Vec vein = grape ? Vec{.97f, .515f, .202f} : c;
                    if (grape) {
                        for (int tr = 0; tr < 10; tr++) {
                            float t0 = tr / 10.f, t1 = t0 + .10f;
                            auto edge = [&](float tt) {
                                return start + vec * tt + z * (.006f + l * .161f * sinf(tt * 3.14159f));
                            };
                            stem(edge(t0), edge(t1), .005f, .004f, vein * .88f, vein);
                            if (tr % 2 == 0 && tr < 8) {
                                for (float sign : {-1.f, 1.f}) {
                                    Vec a = edge(t0 + .029f),
                                        b = edge(t0 + .237f) + side * (.345f * l * sign) + z * .021f;
                                    stem(a, b, .0032f, .001f, vein * .72f, vein * .88f);
                                }
                            }
                        }
                    }
                    if (!pink && !grape) {
                        stem(start, mid, .006f, .004f, vein * .72f, vein);
                        stem(mid, start + vec, .004f, .001f, vein, vein);
                    }
                }
            }
            Vec top = shoot(1.f);
            if (pink && (i % 3 == 0 || (full && i % 3 == 2))) {
                for (int j = 0; j < (full ? 4 : 2); j++) {
                    Vec dir = radial(i + j) * (.15f + .05f * r(i, j)) + z * (.10f + .10f * r(i, j + 11));
                    stem(top, top + dir, .007f, .004f, bark, green);
                    flower(top, top + dir, .105f, {.95f, .17f, .23f}, {1, .61f, .67f}, {1, .8f, .35f}, 5, .52f,
                           i * 13 + j);
                }
            }
            if (hedge && i % 2 == 0) {
                for (int k = 0; k < 3; k++) {
                    Vec end = top + radial(k) * .117f + z * (.045f + .14f * r(i, k));
                    stem(top, end, .006f, .004f, bark, bark);
                    Vec c = k == 1 ? Vec{.78f, .12f, .084f} : Vec{.24f, .17f, .265f};
                    for (int j = 0; j < 10; j++) {
                        Vec p = end + z * (.024f * j * .42f) + radial(j) * (.036f - .001f * j);
                        bud(p, .024f, .029f, c * (.81f + .30f * r(i + j, 44)));
                    }
                }
            }
        }
    }

    void vine(Model type) {
        const bool clover = type == Clover, red = type == VirginiaCreeper;
        int arms = full ? 9 : 6;
        int count = clover ? 6 : 4;
        for (int i = 0; i < arms; i++) {
            Vec d = radial(i);
            float len = (full ? 1.01f : .79f) * (.64f + .54f * r(i, 7));
            auto curve = [&](float t) {
                return d * (t * len) + z * (.065f + .091f * sinf(3.14f * t)) +
                       axis(d) * (.146f * sinf(i + 6.9f * t) * t);
            };
            Vec stalk = red ? Vec{.48f, .165f, .075f} : Vec{.28f, .514f, .134f};
            stem(z * (-.05f), curve(.11f), .017f, .013f, stalk, stalk);
            for (int n = 0; n < count; n++) {
                int id = i * 13 + n;
                Vec start = curve(float(n) / count), p = curve(float(n + 1) / count);
                stem(start, p, .012f, .011f, stalk, stalk);
                Vec root = p + axis(d) * (n % 2 ? .112f : -.102f) + z * (.068f + .113f * r(id, 91));
                stem(p, root, .011f, .007f, stalk, stalk);
                float radius = (clover ? .149f : red ? .244f : .262f) * (.68f + .53f * r(id, 37));
                int parts = clover ? 3 : red ? 5 : 2;
                Vec c = clover ? mix(Vec{.29f, .57f, .112f}, Vec{.65f, .91f, .234f}, r(id, 41))
                        : red  ? mix(Vec{.65f, .129f, .054f}, Vec{1.f, .52f, .089f}, r(id, 81))
                               : mix(Vec{.195f, .526f, .079f}, Vec{.56f, .816f, .247f}, r(id, 52));
                for (int j = 0; j < parts; j++) {
                    Vec u = along(art::Tau * j / parts + 4.f * r(id, 68));
                    Vec v = u * radius + z * (radius * (.03f + .47f * r(id, j + 47)));
                    lobed(root, v, axis(u),
                          radius * (clover ? .51f
                                    : red  ? .29f
                                           : .52f),
                          radius * .14f, .24f, c * .68f, c, red ? 5 : 4, red ? 7 : 9, .052f);
                    if (clover) {
                        Vec mid = root + v * .59f + z * (radius * .147f);
                        for (float sign : {-1.f, 1.f})
                            stem(mid, mid + v * .12f + axis(u) * (.32f * sign * radius) + z * .008f, .006f, .004f,
                                 c * 1.315f, c);
                    }
                }
                if (type == BeachMorningGlory && n == 1 && (i == 1 || i == 4 || i == 7)) {
                    Vec tip = root + z * .123f;
                    flower(root, tip, .17f, {.76f, .16f, .53f}, {1.f, .723f, .945f}, {1, .74f, .28f}, 6, .52f, id);
                }
            }
        }
    }

    void lupine(bool wet) {
        Vec deep = wet ? Vec{.088f, .344f, .103f} : Vec{.155f, .30f, .112f};
        Vec tip = wet ? Vec{.423f, .881f, .358f} : Vec{.532f, .749f, .424f};
        int ct = full ? 23 : 14;
        for (int i = 0; i < ct; i++) {
            Vec dir = radial(i);
            Vec foot = dir * .163f - z * .057f;
            Vec start = foot + dir * (.16f + .36f * r(i, 35)) + z * (.20f + .33f * r(i, 41));
            stem(foot, start, .017f, .009f, deep, tip * .79f);
            if (wet) {
                Vec v = dir * (.212f + .21f * r(i, 11)) + z * (.224f + .41f * r(i, 2));
                lobed(start, v, axis(dir), .152f, .108f, .31f, deep, tip, 0, 7, .32f);
            } else
                for (int j = 0; j < 7; j++) {
                    Vec u = along(art::Tau * j / 7 + .4f * r(i, 29));
                    lobed(start, u * .25f + z * (.03f + .14f * r(i, j + 53)), axis(u), .049f, .04f, .33f, deep, tip,
                          0, 4);
                }
        }
        int peaks = full ? (wet ? 5 : 7) : 3;
        for (int i = 0; i < peaks; i++) {
            Vec d = radial(i), start = d * (.25f * r(i, 18)) - z * .065f;
            float h = (.66f + .39f * r(i, 2)) * (full ? 1.02f : .82f);
            Vec a = d * .235f + z * h, b = a + z * ((wet ? .42f : .61f) * (.72f + .35f * r(i, 7))) + d * .072f;
            stem(start, a, .018f, .012f, deep, tip);
            stem(a, b, .013f, .006f, tip, deep);
            int ct = wet ? 35 : 44;
            for (int k = 0; k < ct; k++) {
                float t = k / float(ct), sz = (.066f - .029f * t) * (wet ? .79f : 1.04f);
                Vec dir = radial(k, i);
                Vec p = mix(a, b, t) + dir * sz * .77f;
                Vec b0 = wet ? Vec{.40f, .20f, .89f} : Vec{.197f, .298f, .947f};
                Vec col = mix(b0, Vec{.86f, .75f, 1.f}, .55f * t + .20f * r(k, i + 56));
                lobed(p - dir * sz * .75f, (dir * .99f + z * .57f) * sz, axis(dir), sz * .64f, -.01f, .31f,
                      col * .71f, col, 1, 3);
                bud(p + z * .025f, sz * .43f, sz * .52f, col * 1.24f);
            }
        }
    }

    void gentian() {
        for (int i = 0; i < (full ? 19 : 11); i++) {
            Vec d = radial(i), base = d * (.7f * sqrtf(i / (full ? 19.f : 11.f))) - z * .033f;
            Vec top = base + z * (.23f + .28f * r(i, 74)) + d * .124f;
            stem(base, top, .022f, .013f, {.124f, .315f, .18f}, {.38f, .63f, .22f});
            for (int j = 0; j < 7; j++) {
                Vec dir = radial(j, i);
                Vec a = mix(base, top, .154f + .112f * j);
                lobed(a, dir * .225f + z * .09f, axis(dir), .067f, .031f, .24f, {.133f, .337f, .17f},
                      {.35f, .73f, .301f}, 0, 5);
            }
            if (i % 3 == 0 || i == 5)
                flower(base, top, .137f, {.14f, .16f, .648f}, {.253f, .472f, 1.0f}, {.93f, .756f, .35f}, 5, 1.47f, i);
        }
    }

    void poppy() {
        Vec green = {.54f, .734f, .175f};
        int count = full ? 12 : 7;
        for (int i = 0; i < count; i++) {
            Vec d = radial(i);
            Vec start = d * (.53f * r(i, 16)) - z * .06f;
            Vec middle = start + d * (.12f + r(i, 2) * .14f) + z * (.35f + .27f * r(i, 6));
            Vec end = middle + z * (.28f + .57f * r(i, 31)) + axis(d) * (.12f * r(i, 2) - .06f);
            stem(start, middle, .013f, .009f, green * .36f, green);
            stem(middle, end, .01f, .007f, green, green * .6f);
            for (int j = 0; j < 4; j++) {
                Vec dir = radial(j, i);
                Vec p = mix(start, middle, .26f + j * .19f);
                sprays(p, p + dir * .28f + z * .14f, .117f, green * .52f, green, i + j, 4);
            }
            if (i % 3 == 1)
                bud(end, .04f, .088f, green);
            else
                flower(middle, end, .131f + .048f * r(i, 18), {.637f, .064f, .045f}, {1, .231f, .109f},
                       {.125f, .08f, .072f}, 5, .43f, i);
        }
    }

    void thistle() {
        Vec deep = {.17f, .31f, .11f}, pale = {.58f, .778f, .41f}, purple = {.86f, .302f, .761f};
        for (int j = 0; j < (full ? 5 : 3); j++) {
            Vec start = radial(j) * .31f - z * .025f;
            Vec tip = start + z * (.82f + .57f * r(j, 41)) + radial(j) * .29f;
            stem(start, tip, .027f, .013f, deep, pale);
            for (int i = 0; i < 11; i++) {
                Vec d = radial(i, j);
                Vec p = mix(start, tip, .12f + i * .067f);
                float scale = .52f - i * .032f;
                Vec v = (d + z * .28f) * scale;
                lobed(p, v, axis(d), scale * .21f, scale * .18f, .35f, deep, pale, 5, 8);
                for (int k = 1; k < 6; k++) {
                    Vec a = p + v * (k * .15f) + z * (scale * .18f * sinf(3.14159f * k * .15f));
                    for (float s : {-1, 1})
                        lobed(a, (axis(d) * s + d * .55f + z * .4f) * (.26f * scale), d, .096f * scale, 0, .1f, deep,
                              pale, 2, 3);
                }
            }
            bud(tip, .108f, .155f, deep * 1.24f);
            for (int i = 0; i < 33; i++) {
                Vec d = radial(i);
                Vec p = tip + d * (.076f * r(i, j)) + z * .08f;
                blade(p, p + d * .065f + z * (.094f + .084f * r(i, j + 4)), axis(d) * .019f, axis(d) * .005f,
                      purple * .54f, purple * 1.46f);
            }
        }
    }

    void fungus() {
        int n = full ? 12 : 6;
        for (int i = 0; i < n; i++) {
            float cap = (.091f + .141f * r(i, 63)) * (1.f - .29f * i / n);
            Vec d = radial(i);
            Vec base = d * (.78f * sqrtf(i / float(n))) - z * .057f;
            Vec top = base + z * (.15f + cap * (.8f + .68f * r(i, 39))) + d * .05f;
            Vec tan = {.938f, .792f, .563f};
            pipe(base, top, cap * .28f, cap * .16f, tan * .67f, tan, 8);
            Vec tawny = mix(Vec{.72f, .271f, .092f}, Vec{1, .707f, .303f}, r(i, 77));
            int first = m.vertices.size();
            int cols = 14;
            for (int j = 0; j <= 6; j++) {
                float a = 1.705f * (1.f - j / 6.f);
                for (int k = 0; k < cols; k++) {
                    Vec u = along(k * art::Tau / cols), normal = u * sinf(a) + z * cosf(a);
                    Vec p =
                        top +
                        (u * (sinf(a) * (.971f + .049f * r(k, i))) + z * (.66f * cosf(a) + .08f * dot(d, u))) * cap;
                    Vec hue = j == 0 ? tan : tawny * (.9f + .26f * cosf(a));
                    m.vertices.push_back(plantPoint(p, normal, hue, Pattern::Fibre,
                                                    .5f + .5f * normal.x, .5f + .5f * normal.y));
                    if (j) {
                        int l = first + (j - 1) * cols + k, rr = first + (j - 1) * cols + (k + 1) % cols;
                        tri(l, rr, rr + cols);
                        tri(l, rr + cols, l + cols);
                    }
                }
            }
        }
    }

    void ears() {
        Vec rib = {.63f, .875f, .295f}, green = {.19f, .56f, .17f};
        int num = full ? 12 : 7;
        for (int i = 0; i < num; i++) {
            float t = i / float(num);
            Vec d = radial(i), s = axis(d);
            Vec root = d * .124f - z * .08f;
            float scale = (full ? 1.12f : .92f) * (.82f + .25f * r(i, 42));
            float ht = (1.23f - .74f * t) * scale;
            Vec joint = d * (.09f + t * .23f) + z * ht * .54f;
            Vec start = d * (.15f + t * .45f) + z * ht;
            pipe(root, joint, .029f, .024f, green * .63f, rib * .68f);
            pipe(joint, start, .024f, .017f, rib * .68f, rib * .84f);
            float reach = (.76f + .31f * r(i, 31)) * scale;
            float bend = .085f * r(i, 11) - .05f;
            auto vec = [&](float u, float v) {
                float rise = u * (.35f - .44f * t) - u * u * .57f + .14f * sinf(u * 3.14159f);
                float xy = (.74f * u + .03f * sinf(3.14f * u * 3.1f));
                float flare = .39f * sqrtf(std::max(.001f, 1.f - u * u)) * (1.02f - .88f * u);
                return start + (d * (xy - .175f * (1 - u) * (1 - u) * fabsf(v)) + s * (v * flare) +
                                z * (rise + .117f * v * v + .035f * std::cos(6.28f * u) * v * v + bend * v)) *
                                   reach;
            };
            unsigned first = m.vertices.size();
            Vec hue = mix(green, Vec{.425f, .835f, .176f}, r(i, 59));
            for (int j = 0; j <= 9; j++)
                for (int k = 0; k <= 6; k++) {
                    float u = j / 9.f, v = k / 3.f - 1.f;
                    Vec p = vec(u, v);
                    Vec n = normal(vec(u + .013f, v) - p, vec(u, v + .013f) - p);
                    Vec shade = hue * (.86f + .22f * u + .12f * (k % 2));
                    m.vertices.push_back(plantPoint(p, normalized(n + z * .36f), shade, Pattern::Veined,
                                                    .5f + .5f * v, u));
                    if (j && k) {
                        int point = first + j * 7 + k;
                        tri(point - 8, point - 7, point);
                        tri(point - 8, point, point - 1);
                    }
                }
            for (int j = 0; j < 9; j++) {
                Vec a = vec(j / 9.f, 0) + z * .006f, b = vec((j + 1) / 9.f, 0) + z * .006f;
                stem(a, b, .009f - .0008f * j, .0085f - .0008f * j, rib, rib);
                if (j < 6 && j % 2 == 0)
                    for (float sign : {-1, 1}) {
                        auto vein = [&](float v) { return vec((j + 2.49f * v) / 9.f, sign * .894f * v) + z * .01f; };
                        for (int k = 0; k < 3; k++)
                            stem(vein(k / 3.f), vein((k + 1) / 3.f), .004f, .003f, rib * .91f, rib * .82f);
                    }
            }
        }
    }

    void papyrus() {
        Vec stemc = {.22f, .48f, .052f}, leafc = {.73f, .863f, .248f};
        int count = full ? 11 : 6;
        for (int i = 0; i < count; i++) {
            float level = i / float(count);
            Vec d = radial(i);
            Vec base = d * (.26f * r(i, 33)) - z * .06f;
            Vec top = base + d * (.083f + .584f * level) +
                      z * ((1.76f - .68f * level) * (.80f + .28f * r(i, 33)) * (full ? 1.03f : .85f));
            Vec joint = mix(base, top, .56f) - d * .042f;
            pipe(base, joint, .021f, .018f, stemc * .57f, stemc, 5);
            pipe(joint, top, .018f, .012f, stemc, leafc * .84f, 5);
            float scale = .84f + .36f * r(i, 9);
            for (int j = 0; j < 46; j++) {
                Vec dir = radial(i * 32 + j), s = axis(dir);
                float f = r(j, i + 3);
                float len = scale * (.17f + .279f * f);
                Vec tip = top + dir * len + z * ((.229f - .43f * f) * scale),
                    center = mix(top, tip, .57f) + z * (.15f * scale);
                blade(top, center, s * .005f, s * .008f, stemc, leafc * (.79f + .33f * f));
                blade(center, tip, s * .008f, s * .002f, leafc * (.87f + .15f * f), leafc);
                if (j % 4 == 0) bud(tip, .017f, .024f, {.743f, .575f, .255f});
                if (j < 5) lobed(top, dir * len - z * .095f, s, .044f, .071f, .32f, stemc * .65f, leafc * .91f, 2, 4);
            }
            for (int n = 0; n < 3; n++)
                lobed(base, radial(n, i) * .346f + z * .4f, axis(d), .052f, .087f, .29f, stemc * .59f, leafc, 2, 4);
        }
    }

    void tamarisk() {
        Vec grey = {.447f, .704f, .47f}, bark = {.552f, .241f, .137f};
        int stems = full ? 11 : 6;
        for (int i = 0; i < stems; i++) {
            Vec d = radial(i), s = axis(d);
            float h = (.95f + .54f * r(i, 9)) * (full ? 1.f : .85f);
            Vec base = d * .124f - z * .082f;
            float stretch = .27f + .84f * r(i, 2);
            auto shaft = [&](float u) {
                return base + d * (stretch * (.72f * u + .29f * u * u)) + z * (h * (u + .17f * sinf(3.14f * u))) +
                       s * (.14f * sinf(u * 6.28f) * u);
            };
            for (int j = 0; j < 4; j++)
                pipe(shaft(j * .25f), shaft(.25f + j * .25f), .027f - j * .005f, .022f - j * .005f, bark * .67f, bark,
                     5);
            for (int j = 0; j < 9; j++) {
                Vec a = shaft(.145f + j * .106f);
                Vec v = normalized(d * .52f + s * (j % 2 ? .67f : -.67f) + z * (.93f + r(i, 31 + j)));
                Vec aim = a + v * (.30f + .31f * r(i, j + 2));
                int id = 17 * i + j;
                stem(a, aim, .013f, .006f, bark, grey);
                for (int k = 0; k < 5; k++) {
                    Vec foot = mix(a, aim, .2f * k);
                    Vec dir = normalized(v + axis(v) * (k % 2 ? .76f : -.68f));
                    Vec tip = foot + dir * (.187f + .19f * r(id, 86 + k));
                    sprays(foot, tip, .129f, grey * .51f, grey * (.95f + .51f * r(id, 72 + k)), id * 5 + k, 4);
                }
            }
        }
    }
};
} // namespace

// Stagger the paired leaflets slightly along a curved rib. Their middle
// sections share the regional leaf LOD, so only close views pay for the curl.
Mesh fern(CoverDetail* detail) {
    PlantMesh plant(detail);
    for (int i = 0; i < 7; ++i) {
        auto roll = [i](int k) { return art::randomAt(i, k, 814); };
        Vec d = along(i * 2.4f), side = axis(d);
        float reach = .62f + .39f * roll(0), lift = .15f + .27f * roll(1), arc = .24f + .27f * roll(2);
        Vec green = Vec{.335f, .54f, .16f} * (.76f + .45f * roll(3));
        auto spine = [&](float t) {
            return d * (reach * t * (.52f + .48f * t)) + z * (sinf(t * art::Tau * .5f) * arc + lift * t - .04f)
                 + side * ((roll(4) - .5f) * .18f * t * t);
        };
        // As the rib turns down it covers more distance per step. Space
        // the outer pairs closer in t so the tip doesn't turn into bare stem.
        constexpr int pairs = 11;
        auto spacing = [](float u) { return u * (1.55f - .55f * u); };
        for (int j = 0; j < pairs; ++j) {
            float t = spacing(float(j) / pairs), next = spacing(float(j + 1) / pairs);
            Vec a = spine(t), b = spine(next);
            float radius = .014f - .011f * t;
            plant.blade(a, b, side * radius, side * (.014f - .011f * next), green * .75f, green * .91f);
            if (!j) continue;
            for (float sign : {-1.f, 1.f}) {
                int seed = j * 4 + (sign > 0 ? 20 : 22);
                float age = roll(seed);
                float size = (.106f + .174f * sinf(t * art::Tau * .5f)) * (.85f + .29f * age) * (1.1f - .26f * t);
                Vec base = mix(a, b, .16f + .13f * sign + .14f * age);
                Vec tip = base + normalized(side * sign + normalized(b - a) * (.34f + .87f * t)
                                          + z * (.55f * roll(seed + 1) - .26f)) * size;
                plant.leaf(base, tip, size * (.165f + .056f * age), size * (.072f + .095f * age),
                           green * (.64f + .17f * t), green * (1.19f + .33f * age), Pattern::Pinna);
            }
        }
        Vec end = spine(1);
        plant.leaf(end, end + normalized(end - spine(.9f)) * .084f, .018f, .010f,
                   green * .86f, green * 1.38f, Pattern::Pinna);
    }
    return plant.finish();
}

Mesh regionalPlant(Model type, bool alternate, CoverDetail* detail) {
    PlantMesh plant(detail);
    switch (type) {
    case Reeds:
    case Cattails:
    case SeaOats:
    case Bunchgrass:
    case Wheat:
        return plant.bunch(type);
    case Winterberry:
    case LowJuniper:
    case FrostedJuniper:
    case AlpineJuniper:
    case Sagebrush:
    case SpreadingShrub:
    case WildRose:
    case Hawthorn:
    case Heather:
        return plant.low(type);
    case FanPalm:
        return plant.fan();
    case DatePalm:
        return plant.palm();
    case GoldenBracken:
        return plant.bracken();
    case CopperFern: {
        auto mesh = fern(detail);
        for (auto& vertex : mesh.vertices) {
            const float t = std::clamp(vertex.position.z + .22f, .12f, 1.f);
            vertex.position.z *= 1.24f;
            vertex.tint = colour(mix({.41f, .205f, .081f}, {.9f, .65f, .205f}, t), vertex.tint >> 24);
        }
        return mesh;
    }
    default:
        break;
    }

    Cultivar form(type, alternate, detail);
    switch (type) {
    case SeaGrape:
    case Hazel:
    case Blackberry:
    case Oleander:
        form.shrubby(type);
        break;
    case ScrewPine:
    case Yucca:
    case Houseleek:
        form.rosette(type);
        break;
    case BeachMorningGlory:
    case Clover:
    case VirginiaCreeper:
        form.vine(type);
        break;
    case WinterHeath:
        form.winterHeath();
        break;
    case LowbushBlueberry:
        form.blueberry();
        break;
    case WindBentPine:
    case MugoPine:
        form.fir(type);
        break;
    case TawnySedge:
        form.sedge();
        break;
    case RedTwigDogwood:
    case DwarfBirch:
        form.twig(type);
        break;
    case Cottongrass:
        form.cotton();
        break;
    case ThornAcacia:
        form.acacia();
        break;
    case PricklyPear:
        form.cactus();
        break;
    case BlueLupine:
        form.lupine(false);
        break;
    case BlueGentian:
        form.gentian();
        break;
    case Thistle:
        form.thistle();
        break;
    case FieldPoppy:
        form.poppy();
        break;
    case ElephantEars:
        form.ears();
        break;
    case RoyalFern:
        form.fernFan();
        break;
    case Pickerelweed:
        form.lupine(true);
        break;
    case Tamarisk:
        form.tamarisk();
        break;
    case Papyrus:
        form.papyrus();
        break;
    case Mushrooms:
        form.fungus();
        break;
    default:
        break;
    }
    return form.finish();
}
} // namespace veg::artwork
