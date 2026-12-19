#include "Display.h"

namespace stdc
{

namespace
{
    /** Warm white a little lighter: lines and names on the dark display. */
    juce::Colour accentInk (float white) { return st::Theme::get().accent.interpolatedWith (juce::Colours::white, white); }

    /** Pill handle: dark, outlined and faintly filled in warm white, with a light dash. `lit` 0..1 = pointed at or dragged. */
    void paintPill (juce::Graphics& g, juce::Rectangle<float> r, float lit)
    {
        const auto& t = st::Theme::get();
        const float rad = r.getHeight() * 0.5f;
        st::paint::softShadow (g, r.translated (0.0f, 2.0f), rad, 5.0f, 0.5f);
        g.setColour (t.bg1.interpolatedWith (t.bg2, 0.6f));
        g.fillRoundedRectangle (r, rad);
        g.setColour (t.accent.withAlpha (0.24f + 0.14f * lit));
        g.fillRoundedRectangle (r, rad);
        g.setColour (accentInk (0.4f * lit));
        g.drawRoundedRectangle (r, rad, 1.45f);
        g.setColour (t.curve);
        g.fillRoundedRectangle (juce::Rectangle<float> (r.getWidth() * 0.36f, 1.6f).withCentre (r.getCentre()), 0.8f);
    }

    /** Where a component's top left falls between two device pixels, at `scale` device pixels to a px of its own. */
    juce::Point<float> pixelPhase (const juce::Component& c, float scale)
    {
        auto* top = c.getTopLevelComponent();
        const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
        if (top == nullptr || own <= 0.0f) return {};
        const auto p = top->getLocalPoint (&c, juce::Point<float>()) * (scale / own);
        auto part = [] (float v) { const float f = std::round ((v - std::floor (v)) * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
        return { part (p.x), part (p.y) };
    }

    float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

    /** An opaque colour laid over a premultiplied pixel with opacity `a` (0..256); two channels at a time. */
    inline void blend (juce::uint32& p, juce::uint32 colour, juce::uint32 a) noexcept
    {
        constexpr juce::uint32 odd = 0x00ff00ffu, half = 0x00800080u;
        const juce::uint32 keep = 256u - a;
        p = ((((colour & odd) * a + (p & odd) * keep + half) >> 8) & odd)
          | (((((colour >> 8) & odd) * a + ((p >> 8) & odd) * keep + half)) & ~odd);
    }

    /** Draws a line given as one y per pixel column (premultiplied ARGB, all in image px). `across` = its opacity per
        column, `down` = per row (or none). */
    void strokeColumns (juce::Image::BitmapData& bd, const std::vector<float>& y, float width, juce::Colour colour, float alpha,
                        const std::vector<float>& across, const std::vector<float>* down = nullptr)
    {
        const int w = bd.width, h = bd.height;
        const float half = 0.5f * width, full = juce::jmin (1.0f, 2.0f * half), beside = juce::jlimit (0.0f, 1.0f, half - 0.5f);
        const juce::uint32 ink = colour.getARGB() | 0xff000000u;
        const int rowStep = bd.lineStride / 4;
        auto at = [&] (int x) { return y[(size_t) juce::jlimit (0, w - 1, x)]; };

        // how far the line runs up or down within a column
        struct Span
        {
            float centre, reach, weight;   // weight: 0 = level, 1 = steep
            float cover (float yy) const noexcept { return weight * clamp01 (reach + 0.5f - std::abs (yy - centre)); }
        };
        auto span = [&] (int x)
        {
            const float y1 = at (x), y0 = 0.5f * (at (x - 1) + y1), y2 = 0.5f * (y1 + at (x + 1));   // halfway to its neighbours
            const float lo = juce::jmin (y0, y1, y2), hi = juce::jmax (y0, y1, y2);
            return Span { 0.5f * (lo + hi), 0.5f * (hi - lo), clamp01 (0.5f * (hi - lo) - 0.5f) };
        };

        Span left = span (0), here = left;
        for (int x = 0; x < w; ++x)
        {
            const auto right = span (x + 1);
            const auto i = (size_t) x;
            const float a = alpha * across[i];
            if (a >= 0.003f)
            {
                const float yc = here.centre, stretch = std::sqrt (1.0f + 4.0f * here.reach * here.reach);
                const float reach = juce::jmin ((half + 0.5f) * stretch, half + 0.5f + here.reach);
                float top = yc - reach, bottom = yc + reach;
                // a steep stretch in the next column is wider than that column: it covers part of this one
                const bool steep = beside > 0.0f && (left.weight > 0.0f || right.weight > 0.0f);
                if (steep)
                    for (const auto& n : { left, right })
                        if (n.weight > 0.0f) { top = juce::jmin (top, n.centre - n.reach - 0.5f); bottom = juce::jmax (bottom, n.centre + n.reach + 0.5f); }

                const int y0 = juce::jlimit (0, h - 1, (int) std::floor (top - 0.5f)), y1 = juce::jmin (h - 1, (int) std::ceil (bottom - 0.5f));
                if (down != nullptr && (*down)[(size_t) y0] <= 0.0f) { left = here; here = right; continue; }   // faded out from here down
                const float perRow = 1.0f / stretch, strength = 256.0f * a;
                auto* px = reinterpret_cast<juce::uint32*> (bd.getPixelPointer (x, y0));
                for (int row = y0; row <= y1; ++row, px += rowStep)
                {
                    const float yy = (float) row + 0.5f, off = std::abs (yy - yc);
                    float cover = juce::jmin (full, half + 0.5f - off * perRow, reach - off);
                    if (steep) cover = juce::jmax (cover, beside * juce::jmax (left.cover (yy), right.cover (yy)));
                    if (down != nullptr) cover *= (*down)[(size_t) row];
                    if (cover > 0.0f) blend (*px, ink, (juce::uint32) (strength * cover + 0.5f));
                }
            }
            left = here;
            here = right;
        }
    }
}

//==============================================================================
bool HistoryRaster::Layout::operator== (const Layout& o) const noexcept
{
    auto same = [] (float a, float b) { return juce::exactlyEqual (a, b); };
    return area == o.area && same (zeroY, o.zeroY) && same (pxPerDb, o.pxPerDb) && same (threadFloor, o.threadFloor)
        && same (fadeFrom, o.fadeFrom) && same (fadeTo, o.fadeTo) && same (bodyTop, o.bodyTop) && same (bodyBottom, o.bodyBottom)
        && same (gainDepth, o.gainDepth) && same (leftFade, o.leftFade) && same (rightFade, o.rightFade) && same (unit, o.unit)
        && same (columnPx, o.columnPx) && outputThreads == o.outputThreads && gainThreads == o.gainThreads
        && same (gridStepDb, o.gridStepDb) && same (rangeDb, o.rangeDb);
}

void HistoryRaster::set (const st::HistoryReader& r, double pos, double fpp, const Layout& l)
{
    if (reader == &r && juce::exactlyEqual (pos, position) && juce::exactlyEqual (fpp, framesPerPixel) && l == layout) return;
    const bool moved = l.area != layout.area;
    reader = &r;
    position = pos;
    framesPerPixel = fpp;
    layout = l;
    if (moved) image = {};
    dirty = true;
}

void HistoryRaster::prepare (juce::Graphics& g, const juce::Component& owner)
{
    const float wanted = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    if (image.isNull() || std::abs (wanted - scale) > 0.001f || where != phase)
    {
        scale = wanted;
        phase = where;
        const auto device = (layout.area * scale + phase).getSmallestIntegerContainer();
        origin = device.getPosition();
        const int w = juce::jmax (1, device.getWidth()), h = juce::jmax (1, device.getHeight());
        if (image.isNull() || image.getWidth() != w || image.getHeight() != h) image = juce::Image (juce::Image::ARGB, w, h, false);
        for (auto* v : { &in, &out, &gain, &presence, &edge, &gridEdge, &softIn, &softGain, &line, &glowRow[0], &glowRow[1] })
            v->assign ((size_t) w, 0.0f);
        rowFade.resize ((size_t) h);
        glowCell = 3.0f * layout.unit * scale;   // the glow is blurred by two of these
        glowW = (int) std::ceil ((float) w / glowCell) + 1;
        dirty = true;
    }
    if (dirty) render();
    dirty = false;
}

void HistoryRaster::draw (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
    g.setOpacity (1.0f);
    g.drawImageAt (image, 0, 0);
}

void HistoryRaster::drawSoft (juce::Graphics& g, const juce::Component& owner)
{
    if (reader == nullptr || layout.area.isEmpty()) return;
    prepare (g, owner);

    // blocks of about 4 px, only those in the clip
    const int f = juce::jmax (2, juce::roundToInt (4.0f * scale));
    const auto clip = (g.getClipBounds().toFloat() * scale + phase).getSmallestIntegerContainer().translated (-origin.x, -origin.y);
    const int bx0 = juce::jmax (0, clip.getX() / f - 1), by0 = juce::jmax (0, clip.getY() / f - 1);
    const int bx1 = juce::jmin (image.getWidth() / f, clip.getRight() / f + 2), by1 = juce::jmin (image.getHeight() / f, clip.getBottom() / f + 2);
    if (bx1 <= bx0 || by1 <= by0) return;

    juce::Image small (juce::Image::ARGB, bx1 - bx0, by1 - by0, false, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData src (image, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dst (small, juce::Image::BitmapData::writeOnly);
        std::vector<juce::uint32> sums ((size_t) (bx1 - bx0) * 4);
        const auto area = (juce::uint32) (f * f);
        for (int by = by0; by < by1; ++by)
        {
            std::fill (sums.begin(), sums.end(), 0u);
            for (int y = by * f; y < (by + 1) * f; ++y)
            {
                const auto* p = src.getPixelPointer (bx0 * f, y);
                for (auto* s = sums.data(); s != sums.data() + sums.size(); s += 4)
                    for (int i = 0; i < f; ++i, p += 4)
                        for (int c = 0; c < 4; ++c) s[c] += p[c];
            }
            auto* d = dst.getLinePointer (by - by0);
            for (size_t i = 0; i < sums.size(); ++i) d[i] = (juce::uint8) (sums[i] / area);
        }
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (small, juce::AffineTransform::translation ((float) bx0, (float) by0).scaled ((float) f)
                                       .translated ((float) origin.x - phase.x, (float) origin.y - phase.y).scaled (1.0f / scale));
}

bool HistoryRaster::sample()
{
    const int w = image.getWidth();
    const auto& a = layout.area;
    const float lowest = (layout.fadeTo + 4.0f - layout.zeroY) / layout.pxPerDb;   // below the fade, so silence shows nothing
    points.clear();

    // whole frames to a point, and points at multiples of that (absolute index): the shape never shimmers as it scrolls
    const int64_t per = juce::jmax ((int64_t) 1, (int64_t) std::llround (framesPerPixel * (double) layout.columnPx));
    const int64_t newest = juce::jmin ((int64_t) reader->end() - 1, (int64_t) std::floor (position));
    const int64_t oldest = (int64_t) std::floor (position - (double) a.getWidth() * framesPerPixel);
    const int64_t b1 = newest / per;
    const int64_t b0 = juce::jmax (((int64_t) reader->begin() + per - 1) / per, juce::jmax ((int64_t) 0, oldest) / per - 2);
    if (reader->size() >= 2 && newest >= (int64_t) reader->begin())
        for (int64_t b = b0; b <= b1; ++b)
        {
            st::LevelHistory::Frame agg;
            for (int64_t f = b * per; f < (b + 1) * per && f <= newest; ++f)
            {
                const auto& x = reader->at ((uint32_t) f);
                agg.inDb = juce::jmax (agg.inDb, x.inDb);
                agg.outDb = juce::jmax (agg.outDb, x.outDb);
                agg.grDb = st::LevelHistory::strongerGain (agg.grDb, x.grDb);
            }
            auto yOf = [&] (float down) { return toImageY (layout.zeroY + down * layout.pxPerDb); };
            points.push_back ({ yOf (juce::jlimit (0.0f, lowest, -agg.inDb)), yOf (juce::jlimit (0.0f, lowest, -agg.outDb)),
                                yOf (juce::jlimit (0.0f, layout.rangeDb, std::abs (agg.grDb))) });
        }
    const bool any = points.size() >= 2;
    const size_t n = points.size();

    // a soft curve through the points that never overshoots them (monotone cubic)
    slopes.assign (n, {});
    for (size_t i = 1; i + 1 < n; ++i)
        for (auto m : { &Point::in, &Point::out, &Point::gain })
        {
            const float d0 = points[i].*m - points[i - 1].*m, d1 = points[i + 1].*m - points[i].*m;
            slopes[i].*m = d0 * d1 > 0.0f ? 2.0f * d0 * d1 / (d0 + d1) : 0.0f;
        }

    const float right = a.getRight(), pxPerPoint = (float) ((double) per / framesPerPixel);
    const float none = toImageY (layout.zeroY + lowest * layout.pxPerDb), zero = toImageY (layout.zeroY), opens = 3.2f * layout.unit * scale;
    for (int x = 0; x < w; ++x)
    {
        const auto i = (size_t) x;
        const float px = ((float) (origin.x + x) + 0.5f - phase.x) / scale;
        gridEdge[i] = juce::jmin (clamp01 ((px - a.getX()) / layout.leftFade), clamp01 ((right - px) / layout.rightFade));
        if (! any)
        {
            in[i] = out[i] = none;
            gain[i] = zero;
            presence[i] = edge[i] = 0.0f;
            continue;
        }
        const double frame = position - (double) (right - px) * framesPerPixel;
        const float u = (float) (frame / (double) per - 0.5 - (double) b0);
        const float c = juce::jlimit (0.0f, (float) (n - 1), u);
        const size_t k = juce::jmin ((size_t) c, n - 2);
        const float s = c - (float) k, s2 = s * s, s3 = s2 * s;
        const float h0 = 2.0f * s3 - 3.0f * s2 + 1.0f, h1 = s3 - 2.0f * s2 + s, h2 = 1.0f - h0, h3 = s3 - s2;
        auto at = [&] (float Point::* m) { return h0 * points[k].*m + h1 * slopes[k].*m + h2 * points[k + 1].*m + h3 * slopes[k + 1].*m; };
        in[i] = at (&Point::in);
        out[i] = at (&Point::out);
        gain[i] = at (&Point::gain);
        const float p = clamp01 ((gain[i] - zero) / opens);   // glow and threads open up with the reduction; the line itself rests on 0 dB
        presence[i] = p * p * (3.0f - 2.0f * p);
        edge[i] = gridEdge[i] * clamp01 (u * pxPerPoint / 30.0f);   // eases in where a fresh history starts
    }

    // each column shows the stretch of the line halfway to its neighbours: centre it on that, so steep edges end where they should
    for (auto* v : { &in, &out, &gain })
    {
        float before = v->front();
        for (size_t i = 0; i < v->size(); ++i)
        {
            const float here = (*v)[i], after = (*v)[juce::jmin (i + 1, v->size() - 1)];
            (*v)[i] = 0.25f * (before + after) + 0.5f * here;
            before = here;
        }
    }
    return any;
}

float HistoryRaster::levelFade (float imageY) const noexcept
{
    const float y = (imageY - phase.y + (float) origin.y) / scale;
    return clamp01 ((layout.fadeTo - y) / (layout.fadeTo - layout.fadeFrom));
}

void HistoryRaster::renderGlow()
{
    const int w = image.getWidth();
    const float deepest = *std::max_element (gain.begin(), gain.end());
    glowH = juce::jlimit (1, (int) std::ceil ((float) image.getHeight() / glowCell) + 1, (int) std::ceil (deepest / glowCell) + 7);
    const auto cells = (size_t) glowW * (size_t) glowH;
    glow.assign (cells, 0.0f);
    glowScratch.resize (cells);

    // a wide stroke along the line at low resolution ...
    auto column = [&] (int c) { return (size_t) juce::jlimit (0, w - 1, (int) (((float) c + 0.5f) * glowCell)); };
    for (int c = 0; c < glowW; ++c)
    {
        const float yc = gain[column (c)] / glowCell, half0 = 0.5f * (yc + gain[column (c - 1)] / glowCell), half1 = 0.5f * (yc + gain[column (c + 1)] / glowCell);
        const float lo = juce::jmin (yc, half0, half1) - 1.5f, hi = juce::jmax (yc, half0, half1) + 1.5f;   // the stretch of the line in this column
        const float stretch = std::sqrt (1.0f + juce::square (half1 - half0)), strength = 0.3f * presence[column (c)];
        for (int y = juce::jmax (0, (int) (lo - 0.5f)); y <= juce::jmin (glowH - 1, (int) (hi + 0.5f)); ++y)
        {
            const float at = (float) y + 0.5f;
            glow[(size_t) y * (size_t) glowW + (size_t) c] = strength * clamp01 (juce::jmin (1.5f - std::abs (at - yc) / stretch, at - lo, hi - at));
        }
    }

    // ... blurred with two boxes of five cells
    constexpr int r = 2;
    constexpr float share = 1.0f / (float) (2 * r + 1);
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int y = 0; y < glowH; ++y)
        {
            const float* s = &glow[(size_t) y * (size_t) glowW];
            float* d = &glowScratch[(size_t) y * (size_t) glowW];
            for (int x = 0; x < glowW; ++x)
            {
                float sum = 0.0f;
                for (int k = -r; k <= r; ++k) sum += s[juce::jlimit (0, glowW - 1, x + k)];
                d[x] = sum * share;
            }
        }
        std::fill (glow.begin(), glow.end(), 0.0f);
        for (int y = 0; y < glowH; ++y)
            for (int k = juce::jmax (0, y - r); k <= juce::jmin (glowH - 1, y + r); ++k)
            {
                const float* s = &glowScratch[(size_t) k * (size_t) glowW];
                float* d = &glow[(size_t) y * (size_t) glowW];
                for (int x = 0; x < glowW; ++x) d[x] += s[x] * share;
            }
    }
}

void HistoryRaster::render()
{
    const auto& t = st::Theme::get();
    const int w = image.getWidth(), h = image.getHeight();
    const bool any = sample();
    const float zero = toImageY (layout.zeroY);

    // a steep edge crosses several rows within one column: spread it over as many
    auto softness = [w] (const std::vector<float>& y, std::vector<float>& s)
    {
        for (int x = 0; x < w; ++x)
            s[(size_t) x] = 1.0f / juce::jmax (1.0f, 0.5f * std::abs (y[(size_t) juce::jmin (w - 1, x + 1)] - y[(size_t) juce::jmax (0, x - 1)]));
    };
    for (int y = 0; y < h; ++y) rowFade[(size_t) y] = levelFade ((float) y + 0.5f);
    softness (in, softIn);
    softness (gain, softGain);
    constexpr int block = 32;   // columns
    bodyStart.assign ((size_t) (w / block + 1), (float) h);
    for (int x = 0; x < w; ++x)   // where the input body begins in each block
        bodyStart[(size_t) (x / block)] = juce::jmin (bodyStart[(size_t) (x / block)], in[(size_t) x] - 0.5f / softIn[(size_t) x]);
    glowH = 0;
    if (any) renderGlow();
    const int glowEnd = juce::jmin (h, (int) ((float) glowH * glowCell));

    juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
    const auto body = t.textFaint, purple = style::grColour();
    const float br = body.getFloatRed(), bg = body.getFloatGreen(), bb = body.getFloatBlue();
    const float pr = purple.getFloatRed(), pg = purple.getFloatGreen(), pb = purple.getFloatBlue();
    const float bodyTop = toImageY (layout.bodyTop), bodyBottom = toImageY (layout.bodyBottom), depth = layout.gainDepth * scale;
    const float gridHalf = 0.5f * layout.unit * scale;
    int rowHeld[2] = { -1, -1 };

    // one glow row stretched to the full width
    auto stretchRow = [&] (int slot, int row)
    {
        if (rowHeld[slot] == row) return;
        rowHeld[slot] = row;
        const float* s = &glow[(size_t) juce::jlimit (0, glowH - 1, row) * (size_t) glowW];
        float* d = glowRow[slot].data();
        const float step = 1.0f / glowCell;
        for (int x = 0; x < w; ++x)
        {
            const float c = juce::jmax (0.0f, ((float) x + 0.5f) * step - 0.5f);
            const int i = juce::jmin (glowW - 2, (int) c);
            d[x] = s[i] + (s[i + 1] - s[i]) * (c - (float) i);
        }
    };

    for (int y = 0; y < h; ++y)
    {
        const float yy = (float) y + 0.5f;
        float grid = 0.0f;
        if (layout.gridStepDb > 0.0f)
            for (float db = 0.0f; db < layout.rangeDb - 0.1f; db += layout.gridStepDb)
                grid = juce::jmax (grid, (db > 0.0f ? 0.035f : 0.12f) * clamp01 (gridHalf + 0.5f - std::abs (yy - toImageY (layout.zeroY + db * layout.pxPerDb))));
        const float bodyAlpha = rowFade[(size_t) y] * juce::jmap (clamp01 ((yy - bodyTop) / (bodyBottom - bodyTop)), 0.30f, 0.05f);
        const float gainAlpha = juce::jmap (clamp01 ((yy - zero) / depth), 0.20f, 0.06f) * clamp01 (yy - zero + 0.5f);

        auto* px = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y));   // premultiplied 0xAARRGGBB, JUCE's layout on macOS and Windows
        const float *pin = in.data(), *sin = softIn.data(), *e = edge.data(), *ge = gridEdge.data();
        auto pack = [] (float a, float r, float g, float b)
        {
            return ((juce::uint32) (int) (a * 255.0f + 0.5f) << 24) | ((juce::uint32) (int) (r * 255.0f + 0.5f) << 16)
                 | ((juce::uint32) (int) (g * 255.0f + 0.5f) << 8) | (juce::uint32) (int) (b * 255.0f + 0.5f);
        };
        if (y >= glowEnd)
        {
            for (int from = 0; from < w; from += block)
            {
                const int to = juce::jmin (w, from + block);
                if (grid <= 0.0f && (bodyAlpha <= 0.0f || yy <= bodyStart[(size_t) (from / block)]))   // nothing here: most of the picture
                {
                    std::fill (px + from, px + to, 0u);
                    continue;
                }
                for (int x = from; x < to; ++x)
                {
                    const float c = clamp01 ((yy - pin[x]) * sin[x] + 0.5f) * bodyAlpha * e[x], l = grid * ge[x] * (1.0f - c);
                    px[x] = pack (l + c, l + br * c, l + bg * c, l + bb * c);
                }
            }
            continue;
        }

        const float row = juce::jmax (0.0f, yy / glowCell - 0.5f), mix = row - std::floor (row);
        const int r0 = (int) row;
        stretchRow (r0 & 1, r0);
        stretchRow ((r0 + 1) & 1, r0 + 1);
        const float *g0 = glowRow[r0 & 1].data(), *g1 = glowRow[(r0 + 1) & 1].data(), *pga = gain.data(), *sga = softGain.data(), *pre = presence.data();
        for (int x = 0; x < w; ++x)
        {
            const float c = clamp01 ((yy - pin[x]) * sin[x] + 0.5f) * bodyAlpha * e[x], l = grid * ge[x] * (1.0f - c);
            const float fill = clamp01 ((pga[x] - yy) * sga[x] + 0.5f) * gainAlpha * pre[x], shine = g0[x] + (g1[x] - g0[x]) * mix;
            const float p = (fill + shine - fill * shine) * e[x], k = 1.0f - p;
            px[x] = pack ((l + c) * k + p, (l + br * c) * k + pr * p, (l + bg * c) * k + pg * p, (l + bb * c) * k + pb * p);
        }
    }
    if (! any) return;

    const float fine = layout.unit * scale;
    for (size_t x = 0; x < edge.size(); ++x) presence[x] *= edge[x];
    strokeColumns (bd, in, fine, t.spectrum, 0.28f, edge, &rowFade);

    const float floorY = toImageY (layout.threadFloor);
    static constexpr float outAlpha[] = { 0.75f, 0.22f, 0.16f, 0.11f, 0.08f, 0.05f };
    strokeColumns (bd, out, 1.5f * fine, t.spectrum, outAlpha[0], edge, &rowFade);
    for (int k = 1; k <= layout.outputThreads; ++k)
    {
        const float pos = 5.0f * (float) k / (float) layout.outputThreads, lean = 0.1f * pos;
        for (size_t x = 0; x < out.size(); ++x) line[x] = out[x] + (floorY - out[x]) * lean;
        strokeColumns (bd, line, fine, t.spectrum, outAlpha[juce::jlimit (1, 5, juce::roundToInt (pos))], edge, &rowFade);
    }

    strokeColumns (bd, gain, 1.8f * fine, purple, 1.0f, edge);
    for (int k = 1; k <= layout.gainThreads; ++k)
    {
        const float part = (float) k / (float) (layout.gainThreads + 1);
        for (size_t x = 0; x < gain.size(); ++x) line[x] = gain[x] + (zero - gain[x]) * part;
        strokeColumns (bd, line, fine, purple, 0.4f - 0.3f * part, presence);
    }
}

//==============================================================================
void EdgedText::set (const juce::Font& font, const juce::String& s)
{
    if (s == text && juce::exactlyEqual (font.getHeight(), height)) return;
    text = s;
    height = font.getHeight();
    juce::GlyphArrangement line;
    line.addLineOfText (font, text, 0.0f, 0.0f);
    width = line.getBoundingBox (0, -1, true).getWidth();
    middle = height * 0.3f;   // half the height of a digit
    glyphs.clear();
    line.createPath (glyphs);
    edge.clear();
    juce::PathStrokeType (3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (edge, glyphs);
}

void EdgedText::draw (juce::Graphics& g, float x, float centreY, juce::Colour ink, float opacity) const
{
    const auto place = juce::AffineTransform::translation (x, centreY + middle);
    g.setColour (st::Theme::get().bg1.withMultipliedAlpha (opacity));
    g.fillPath (edge, place);
    g.setColour (ink.withMultipliedAlpha (opacity));
    g.fillPath (glyphs, place);
}

//==============================================================================
namespace
{
    // The drawing, in design px from the component's top left (see getDesignBounds()).
    constexpr float liveX = 920.0f;                              // the live edge
    constexpr float plotTop = 21.0f, plotHeight = 440.0f;        // 0 dB, and the height of the whole dB range
    constexpr float levelFadeFrom = 311.4f;                      // the levels fade from here to the bottom
    constexpr float gainFillDepth = 100.0f;
    constexpr float leftFadePx = 82.8f, rightFadePx = 36.8f;
    constexpr float lineUnit = 0.8f;
    constexpr float scaleRight = 948.8f;                         // the dB numbers end here
    constexpr float pillX = 864.0f, pillWidth = 48.0f, pillHeight = 17.6f, valueFromPill = 20.0f;
    constexpr float pillBesideKnee = 728.0f;                     // where the handle goes when the knee card would cover it
    constexpr float chipX = 19.2f, chipY = 32.2f, chipHeight = 24.0f;
}

HistoryView::HistoryView (StDcProcessor& p) : proc (p), reader (p.getEngine().history, 4096, 260.0f)
{
    setTooltip (juce::String ("Level history: input (soft body), output (line) and gain reduction (purple). Drag the threshold handle; double-click it to type a value, ")
                + st::platform::kCmdKey + "-click resets.");
}

void HistoryView::repaintPlot()
{
    repaint (getLocalBounds().withWidth ((int) std::ceil (liveX) + 1));   // the numbers beside it stay as they are
}

void HistoryView::tick (double dt)
{
    reader.update();
    const double before = scroll.getPosition();
    bool changed = std::abs (scroll.update (dt, reader.end(), reader.getFrameRate()) - before) > 1.0e-3 || dragging;

    const float th = threshold();
    const bool first = shownEngine < 0;
    lit.setTarget (hoverHandle || dragging ? 1.0f : 0.0f);
    valueAbove.setTarget (dbToY (th) + valueFromPill + 5.0f > plotTop + plotHeight + 8.0f ? 1.0f : 0.0f);
    if (first) valueAbove.snap (valueAbove.target);
    changed |= lit.tick (dt, 18.0f);
    changed |= valueAbove.tick (dt, 18.0f);

    const int engine = (int) proc.getAlgorithm();
    changed |= ! juce::exactlyEqual (th, shownThreshold) || engine != shownEngine;
    shownThreshold = th;
    shownEngine = engine;
    if (changed) repaintPlot();
}

float HistoryView::threshold() const { return proc.apvts.getRawParameterValue (ids::threshold)->load(); }

float HistoryView::dbToY (float db) const
{
    return plotTop + plotHeight * juce::jlimit (0.0f, 1.0f, -db / rangeDb);
}

juce::Rectangle<float> HistoryView::handleBounds() const
{
    // low down the knee card lies over the usual place: step aside on the way there
    const float y = dbToY (threshold());
    const float cardTop = (float) (KneeView::getDesignBounds().getY() - getDesignBounds().getY());
    const float part = juce::jlimit (0.0f, 1.0f, (y - (cardTop - 78.0f)) / 48.0f);
    const float x = pillX + (pillBesideKnee - pillX) * part * part * (3.0f - 2.0f * part);
    return juce::Rectangle<float> (pillWidth, pillHeight).withCentre ({ x, y });
}

void HistoryView::updateRaster()
{
    HistoryRaster::Layout l;
    l.area = { 0.0f, 0.0f, liveX, plotTop + plotHeight + 2.0f };
    l.zeroY = plotTop;
    l.pxPerDb = plotHeight / rangeDb;
    l.threadFloor = l.fadeTo = l.bodyBottom = plotTop + plotHeight;
    l.fadeFrom = levelFadeFrom;
    l.bodyTop = plotTop;
    l.gainDepth = gainFillDepth;
    l.leftFade = leftFadePx;
    l.rightFade = rightFadePx;
    l.unit = lineUnit;
    l.gridStepDb = gridStep();
    l.rangeDb = rangeDb;
    raster.set (reader, scroll.getPosition(), juce::jmax (0.05, (double) seconds * reader.getFrameRate() / (double) liveX), l);
}

void HistoryView::paintScene (juce::Graphics& g)
{
    updateRaster();
    raster.drawSoft (g, *this);
}

void HistoryView::paint (juce::Graphics& g)
{
    updateRaster();
    raster.draw (g, *this);

    // the dB scale beside the live edge
    if (g.getClipBounds().getRight() > (int) liveX + 4)
    {
        g.setFont (st::fonts::medium (11.6f));
        g.setColour (st::Theme::get().textFaint);
        for (float db = -gridStep(); db > -rangeDb + 0.1f; db -= gridStep())
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (liveX, dbToY (db) - 8.0f, scaleRight - liveX, 16.0f), juce::Justification::centredRight, false);
    }
    paintEngine (g);
    paintThreshold (g);
}

void HistoryView::paintThreshold (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float th = threshold(), y = dbToY (th);

    const auto ink = accentInk (0.25f).withAlpha (0.75f + 0.25f * lit);
    juce::ColourGradient fade (ink.withAlpha (0.0f), 0.0f, 0.0f, ink.withAlpha (0.0f), liveX, 0.0f, false);
    fade.addColour (leftFadePx / liveX, ink);
    fade.addColour (1.0 - rightFadePx / liveX, ink);
    g.setGradientFill (fade);
    g.fillRect (juce::Rectangle<float> (0.0f, y - 0.6f - 0.15f * lit, liveX, 1.2f + 0.3f * lit));

    const auto pill = handleBounds();
    paintPill (g, pill, lit);

    value.set (st::fonts::semibold (12.1f), st::params::formatDb (th));
    const auto valueInk = t.silkInk.interpolatedWith (juce::Colours::white, 0.6f * lit);
    const float x = pill.getCentreX() - 0.5f * value.getWidth();
    if (valueAbove < 0.99f) value.draw (g, x, y + valueFromPill, valueInk, 1.0f - valueAbove);
    if (valueAbove > 0.01f) value.draw (g, x, y - valueFromPill, valueInk, valueAbove);
}

void HistoryView::paintEngine (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto& info = getAlgorithmInfo ((int) proc.getAlgorithm());
    const juce::String name (info.name), about (info.character);
    const auto nameFont = st::fonts::semibold (13.6f), aboutFont = st::fonts::medium (12.6f);
    constexpr float pad = 11.2f, gap = 8.4f;
    const float nameW = st::fonts::stringWidth (nameFont, name), aboutW = st::fonts::stringWidth (aboutFont, about);
    const juce::Rectangle<float> chip (chipX, chipY, 2.0f * pad + nameW + gap + aboutW, chipHeight);

    g.setColour (t.bg1.withAlpha (0.82f));
    g.fillRoundedRectangle (chip, 8.0f);
    g.setColour (juce::Colours::white.withAlpha (0.09f));
    g.drawRoundedRectangle (chip.reduced (0.4f), 7.6f, 0.8f);
    g.setFont (nameFont);
    g.setColour (accentInk (0.2f));
    g.drawText (name, chip.withX (chipX + pad).withWidth (nameW + 4.0f), juce::Justification::centredLeft, false);
    g.setFont (aboutFont);
    g.setColour (t.silkInkQuiet);
    g.drawText (about, chip.withX (chipX + pad + nameW + gap).withWidth (aboutW + 4.0f), juce::Justification::centredLeft, false);
}

void HistoryView::mouseMove (const juce::MouseEvent& e)
{
    hoverHandle = handleBounds().expanded (6.0f, 5.0f).contains (e.position);   // tick() eases to it
    setMouseCursor (hoverHandle ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void HistoryView::mouseDown (const juce::MouseEvent& e)
{
    if (! handleBounds().expanded (6.0f, 5.0f).contains (e.position)) return;
    if (e.mods.isCommandDown() || e.mods.isAltDown()) { resetThreshold(); return; }
    dragging = true;
    dragStartDb = threshold();
    dragStartY = e.position.y;
    proc.param (ids::threshold).beginChangeGesture();
    proc.undoManager.beginNewTransaction ("Threshold");
}

void HistoryView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const float dbPerPx = rangeDb / plotHeight * (e.mods.isShiftDown() ? 0.2f : 1.0f);
    const float db = juce::jlimit (-60.0f, 0.0f, dragStartDb - (e.position.y - dragStartY) * dbPerPx);
    auto& p = proc.param (ids::threshold);
    p.setValueNotifyingHost (p.convertTo0to1 (db));
    repaintPlot();
}

void HistoryView::mouseUp (const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    proc.param (ids::threshold).endChangeGesture();
    repaintPlot();
}

void HistoryView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isCommandDown() || e.mods.isAltDown()) return;   // the two clicks have reset it
    if (onTypeThreshold && handleBounds().expanded (6.0f, 5.0f).contains (e.position)) onTypeThreshold();
}

void HistoryView::resetThreshold()
{
    auto& p = proc.param (ids::threshold);
    proc.undoManager.beginNewTransaction ("Threshold");
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.getDefaultValue());
    p.endChangeGesture();
}

void HistoryView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! handleBounds().expanded (10.0f, 8.0f).contains (e.position)) return;
    auto& p = proc.param (ids::threshold);
    const float db = threshold() + (w.deltaY > 0 ? 0.5f : -0.5f);
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 (juce::jlimit (-60.0f, 0.0f, db)));
    p.endChangeGesture();
}

//==============================================================================
namespace
{
    st::SpectrumAnalyzer::Options spectrumOptions()
    {
        st::SpectrumAnalyzer::Options o;
        o.fftOrder = 12;
        o.hopSize = 0;   // a fresh FFT every display frame (in step with the monitor)
        o.numDisplayPoints = 320;
        o.minHz = 20.0f;
        o.maxHz = 20000.0f;
        o.slopeDbPerOct = 4.5f;
        o.releaseDbPerSec = 36.0f;
        o.nonConsuming = true;
        return o;
    }

    // the side-chain handle in the card, design px
    constexpr float scHandleY = 20.8f, scHandleWidth = 22.4f, scHandleHeight = 12.8f, scNameFromHandle = 16.0f;
}

SpectrumView::SpectrumView (StDcProcessor& p)
    : proc (p), input (p.preAnalyzer, spectrumOptions()), live (p.getEngine().history)
{
    setTooltip ("Input spectrum. Purple: what the compressor takes away right now. Drag the SC HPF handle to high-pass the side-chain; double-click turns it off.");
}

float SpectrumView::frequency() const { return proc.apvts.getRawParameterValue (ids::scHighPass)->load(); }

juce::Rectangle<float> SpectrumView::plot() const
{
    return getLocalBounds().toFloat().withTrimmedTop (9.6f).withTrimmedBottom (22.4f).reduced (12.8f, 0.0f);
}

float SpectrumView::hzToX (float hz) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * std::log (hz / minHz) / std::log (maxHz / minHz);
}

float SpectrumView::xToHz (float x) const
{
    const auto r = plot();
    return minHz * std::pow (maxHz / minHz, (x - r.getX()) / r.getWidth());
}

juce::Rectangle<float> SpectrumView::handleBounds() const
{
    return juce::Rectangle<float> (scHandleWidth, scHandleHeight)
        .withCentre ({ juce::jmax (plot().getX() + 12.8f, hzToX (juce::jmax (minHz, frequency()))), scHandleY });
}

bool SpectrumView::overHandle (juce::Point<float> p) const
{
    const auto h = handleBounds();
    if (h.expanded (6.0f).contains (p)) return true;
    // off, the name stands where the handle comes out: it counts as the handle
    return ! isOn() && h.withRight (h.getCentreX() + scNameFromHandle + name.getWidth() + value.getWidth() + 4.0f).expanded (4.0f).contains (p);
}

void SpectrumView::tick (double dt)
{
    bool changed = input.update (dt);
    changed |= live.update (dt, 0.2f);
    const bool first = shownHz <= 0.0f;
    lit.setTarget (hover || dragging ? 1.0f : 0.0f);
    out.setTarget (hover || dragging || isOn() ? 1.0f : 0.0f);
    if (first) out.snap (out.target);
    changed |= lit.tick (dt, 18.0f);
    changed |= out.tick (dt, 18.0f);
    changed |= ! juce::exactlyEqual (shownHz, frequency());
    shownHz = frequency();
    if (changed) repaint();
}

/** What stands still: the frequency grid and its marks. */
void SpectrumView::renderScale (float scale)
{
    scaleOfImages = scale;
    scaleImage = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                              juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), true);
    juce::Graphics g (scaleImage);
    g.addTransform (juce::AffineTransform::scale (scale));
    const auto& t = st::Theme::get();
    const auto r = plot();
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = hzToX (hz);
        st::paint::fadedLine (g, { x, r.getY() }, { x, r.getBottom() }, juce::Colours::white.withAlpha (0.04f), 0.8f, 0.15f);
    }
    g.setFont (st::fonts::medium (11.1f));
    g.setColour (t.textFaint);
    for (auto [hz, label] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
        g.drawText (label, juce::Rectangle<float> (40.0f, 14.0f).withCentre ({ hzToX (hz), r.getBottom() + 8.4f }), juce::Justification::centred, false);
}

/** The moving part, written column by column into an image: the input's outline with the purple band of what is taken
    away hanging below it, and a soft body with two threads under that. */
void SpectrumView::renderSpectrum (float scale)
{
    const auto& t = st::Theme::get();
    const auto r = plot();
    const int w = juce::jmax (1, juce::roundToInt (r.getWidth() * scale)), h = juce::jmax (1, juce::roundToInt (r.getHeight() * scale));
    if (image.getWidth() != w || image.getHeight() != h) image = juce::Image (juce::Image::ARGB, w, h, true);
    const auto columns = (size_t) w;
    top.assign (columns, (float) h + 2.0f);
    for (auto* v : { &reduced, &line, &across, &softTop, &softReduced }) v->resize (columns);

    // the analyser's soft line, read off at every pixel column
    const juce::Rectangle<float> box (0.0f, 4.8f * scale, (float) w, (float) h - 4.8f * scale);
    const auto path = input.createPath (box, minDb, maxDb, minHz, maxHz, false);
    for (juce::PathFlatteningIterator i (path, {}, 0.3f); i.next();)
        for (int x = juce::jmax (0, (int) std::ceil (i.x1 - 0.5f)); x < w && (float) x + 0.5f <= i.x2; ++x)
            top[(size_t) x] = juce::jmap ((float) x + 0.5f, i.x1, i.x2, i.y1, i.y2);

    const float taken = juce::jmax (0.0f, -live.grDb), amount = clamp01 (taken / 0.5f);
    const float shift = taken * box.getHeight() / (maxDb - minDb), floorY = (float) h;
    for (size_t x = 0; x < columns; ++x)
    {
        reduced[x] = juce::jmax (top[x], juce::jmin (floorY - 0.5f * scale, top[x] + shift));
        const float part = ((float) x + 0.5f) / (float) w;
        across[x] = clamp01 (juce::jmin (part, 1.0f - part) / 0.03f);
    }
    auto softness = [columns] (const std::vector<float>& y, std::vector<float>& s)
    {
        for (size_t x = 0; x < columns; ++x)
            s[x] = 1.0f / juce::jmax (1.0f, 0.5f * std::abs (y[juce::jmin (x + 1, columns - 1)] - y[x > 0 ? x - 1 : 0]));
    };
    softness (top, softTop);
    softness (reduced, softReduced);

    const auto body = t.textFaint, purple = style::grColour();
    const float br = body.getFloatRed(), bg = body.getFloatGreen(), bb = body.getFloatBlue();
    const float pr = purple.getFloatRed(), pg = purple.getFloatGreen(), pb = purple.getFloatBlue();
    {
        juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y)
        {
            const float yy = (float) y + 0.5f, strength = 255.0f * juce::jmap (clamp01 (yy / (float) h), 0.34f, 0.05f);
            auto* px = reinterpret_cast<juce::uint32*> (bd.getLinePointer (y));   // premultiplied 0xAARRGGBB
            for (size_t x = 0; x < columns; ++x)
            {
                const float under = clamp01 ((yy - reduced[x]) * softReduced[x] + 0.5f), all = clamp01 ((yy - top[x]) * softTop[x] + 0.5f);
                const float c = strength * under * across[x], p = 255.0f * 0.3f * juce::jmax (0.0f, all - under) * across[x];
                px[x] = ((juce::uint32) (int) (c + p + 0.5f) << 24) | ((juce::uint32) (int) (c * br + p * pr + 0.5f) << 16)
                      | ((juce::uint32) (int) (c * bg + p * pg + 0.5f) << 8) | (juce::uint32) (int) (c * bb + p * pb + 0.5f);
            }
        }
        const float fine = 0.8f * scale;
        for (float part : { 0.62f, 0.33f })
        {
            for (size_t x = 0; x < columns; ++x) line[x] = reduced[x] + (floorY - reduced[x]) * part;
            strokeColumns (bd, line, fine, t.spectrum, part > 0.5f ? 0.08f : 0.13f, across);
        }
        if (shift > 3.0f * scale)
            for (float part : { 0.25f, 0.5f, 0.75f })
            {
                for (size_t x = 0; x < columns; ++x) line[x] = top[x] + (reduced[x] - top[x]) * part;
                strokeColumns (bd, line, fine, purple, 0.28f * clamp01 (shift / (3.0f * scale) - 1.0f), across);
            }
        strokeColumns (bd, top, fine, t.spectrum, 0.4f, across);
        if (amount > 0.0f) strokeColumns (bd, reduced, 1.7f * fine, purple, amount, across);
    }
}

void SpectrumView::paintFilter (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = plot();
    const auto handle = handleBounds();
    const float hz = frequency();

    // the response as a dotted curve, up to the handle
    if (isOn())
    {
        auto yAt = [&] (float x)
        {
            const float down = 20.0f * std::log10 (1.0f + std::pow (hz / xToHz (x), 4.0f));   // dB, as in Engine::updateSidechainFilter
            return scHandleY + (r.getBottom() - scHandleY) * clamp01 (down / 30.0f);
        };
        juce::Path dots;
        float since = 4.4f;
        for (float x = r.getX() + 1.0f, before = yAt (x); x <= hzToX (hz); x += 0.25f)
        {
            const float y = yAt (x);
            since += std::sqrt (0.0625f + juce::square (y - before));
            before = y;
            if (since < 4.4f || y > r.getBottom() - 1.0f || y < handle.getBottom() + 3.0f) continue;
            since = 0.0f;
            dots.addEllipse (juce::Rectangle<float> (1.3f, 1.3f).withCentre ({ x, y }));
        }
        g.setColour (accentInk (0.15f).withAlpha (0.8f));
        g.fillPath (dots);
    }

    if (out > 0.01f)
    {
        const bool fading = out < 0.99f;
        juce::Graphics::ScopedSaveState state (g);
        if (fading)
        {
            g.reduceClipRegion (handle.expanded (10.0f).getSmallestIntegerContainer());
            g.beginTransparencyLayer (out);
        }
        paintPill (g, handle, lit);
        if (fading) g.endTransparencyLayer();
    }

    name.set (st::fonts::medium (11.1f), "SC HPF");
    value.set (st::fonts::semibold (11.1f), isOn() ? juce::String (juce::roundToInt (hz)) + " Hz" : juce::String ("Off"));
    const float x = r.getX() + scNameFromHandle + (handle.getCentreX() - r.getX()) * out;
    name.draw (g, x, scHandleY, t.textFaint.interpolatedWith (t.text, 0.5f * lit));
    value.draw (g, x + name.getWidth() + 3.2f, scHandleY, t.silkInk.interpolatedWith (juce::Colours::white, 0.6f * lit));
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = plot();

    const float scale = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (scaleImage.isNull() || std::abs (scale - scaleOfImages) > 0.001f) renderScale (scale);
    g.setOpacity (1.0f);
    g.drawImage (scaleImage, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);

    if (input.getNumPoints() > 1)
    {
        renderSpectrum (scale);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (1.0f / scale));   // pixel for pixel
        g.drawImageAt (image, juce::roundToInt (r.getX() * scale), juce::roundToInt (r.getY() * scale));
    }

    paintFilter (g);

    g.setFont (st::fonts::semibold (11.6f));
    g.setColour (live.grDb < -0.05f ? style::grColour() : t.textFaint);
    g.drawText ("GR " + juce::String (juce::jmax (0.0f, -live.grDb), 1), juce::Rectangle<float> (r.getRight() - 70.0f, scHandleY - 8.0f, 70.0f, 16.0f),
                juce::Justification::centredRight, false);
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    hover = overHandle (e.position);   // tick() eases to it
    setMouseCursor (hover ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    if (! overHandle (e.position)) return;
    dragging = true;
    grabX = e.position.x - hzToX (juce::jmax (minHz, frequency()));
    proc.undoManager.beginNewTransaction ("Side-chain high-pass");
    proc.param (ids::scHighPass).beginChangeGesture();
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    auto& p = proc.param (ids::scHighPass);
    p.setValueNotifyingHost (p.convertTo0to1 (juce::jlimit (20.0f, 500.0f, xToHz (e.position.x - grabX))));
    repaint();
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    proc.param (ids::scHighPass).endChangeGesture();
    repaint();
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! overHandle (e.position)) return;
    auto& p = proc.param (ids::scHighPass);
    p.beginChangeGesture();
    p.setValueNotifyingHost (0.0f);
    p.endChangeGesture();
}

//==============================================================================
KneeView::KneeView (StDcProcessor& p) : proc (p), live (p.getEngine().history)
{
    setTooltip ("Transfer curve of the running engine. The dot is the level the detector hears right now.");
}

void KneeView::tick (double dt)
{
    const auto s = proc.getCompSettings();
    auto differs = [] (float a, float b) { return std::abs (a - b) > 1.0e-4f; };
    const bool changed = s.algorithm != lastSettings.algorithm || differs (s.thresholdDb, lastSettings.thresholdDb)
                         || differs (s.ratio, lastSettings.ratio) || differs (s.kneeDb, lastSettings.kneeDb)
                         || differs (s.rangeDb, lastSettings.rangeDb);
    if (changed) { lastSettings = s; curve.clear(); }
    const bool moved = live.update (dt, 0.25f);
    liveDb = live.detDb;
    if (changed || moved) repaint();
}

void KneeView::rebuild (juce::Rectangle<float> a)
{
    curve.clear();
    constexpr float lo = -60.0f;
    for (int i = 0; i <= 160; ++i)
    {
        const float in = lo + (0.0f - lo) * (float) i / 160.0f;
        const float out = in + Compressor::staticGainDb (in, lastSettings);
        const float x = juce::jmap (in, lo, 0.0f, a.getX(), a.getRight());
        const float y = juce::jmap (juce::jlimit (lo - 6.0f, 6.0f, out), lo, 0.0f, a.getBottom(), a.getY());
        if (i == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
    }
}

void KneeView::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat();
    const auto a = r.withTrimmedTop (28.8f).withTrimmedBottom (11.2f).reduced (11.2f, 0.0f);
    constexpr float lo = -60.0f;

    g.setColour (juce::Colours::white.withAlpha (0.05f));
    for (int i = 1; i < 4; ++i)
    {
        g.fillRect (juce::Rectangle<float> (a.getX() + a.getWidth() * (float) i * 0.25f - 0.4f, a.getY(), 0.8f, a.getHeight()));
        g.fillRect (juce::Rectangle<float> (a.getX(), a.getY() + a.getHeight() * (float) i * 0.25f - 0.4f, a.getWidth(), 0.8f));
    }
    g.setColour (juce::Colours::white.withAlpha (0.16f));
    g.drawLine (a.getX(), a.getBottom(), a.getRight(), a.getY(), 0.8f);

    if (curve.isEmpty()) rebuild (a);
    const float tx = juce::jmap (juce::jlimit (lo, 0.0f, lastSettings.thresholdDb), lo, 0.0f, a.getX(), a.getRight());
    st::paint::fadedLine (g, { tx, a.getY() }, { tx, a.getBottom() }, t.accent.withAlpha (0.5f), 1.0f, 0.08f);

    g.saveState();
    g.reduceClipRegion (a.expanded (2.0f).toNearestInt());
    g.setColour (t.curve);
    g.strokePath (curve, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.restoreState();

    // live dot
    if (liveDb > lo)
    {
        const float out = liveDb + Compressor::staticGainDb (liveDb, lastSettings);
        const juce::Point<float> p (juce::jmap (juce::jmin (liveDb, 0.0f), lo, 0.0f, a.getX(), a.getRight()),
                                    juce::jmap (juce::jlimit (lo, 0.0f, out), lo, 0.0f, a.getBottom(), a.getY()));
        g.setColour (t.accent.withAlpha (0.22f));
        g.fillEllipse (juce::Rectangle<float> (11.2f, 11.2f).withCentre (p));
        g.setColour (t.accent);
        g.fillEllipse (juce::Rectangle<float> (5.4f, 5.4f).withCentre (p));
    }

    const auto head = r.withHeight (29.6f).reduced (11.2f, 0.0f);
    g.setFont (st::fonts::semibold (12.1f));
    g.setColour (t.silkInk);
    g.drawText ("Knee", head, juce::Justification::centredLeft, false);
    g.setColour (t.text);
    g.drawText (st::params::formatRatio (lastSettings.ratio).replace (".0:", ":"), head, juce::Justification::centredRight, false);
}

//==============================================================================
MeterView::MeterView (StDcProcessor& p) : proc (p), live (p.getEngine().history)
{
    setTooltip ("Input, gain reduction and output (peak). Click to reset the hold values.");
}

void MeterView::mouseDown (const juce::MouseEvent&)
{
    inHold = outHold = -120.0f;
    grHold = 0.0f;
    repaint();
}

void MeterView::tick (double dt)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float fall = (float) dt * 26.0f;
    auto rin = proc.inputMeter.read(), rout = proc.outputMeter.read();
    for (int c = 0; c < 2; ++c)
    {
        const int ci = juce::jmin (c, rin.numChannels - 1), co = juce::jmin (c, rout.numChannels - 1);
        in[(size_t) c] = juce::jmax (st::dsp::gainToDb (rin.peak[(size_t) ci]), in[(size_t) c] - fall);
        out[(size_t) c] = juce::jmax (st::dsp::gainToDb (rout.peak[(size_t) co]), out[(size_t) c] - fall);
    }
    live.update (dt, 0.12f);
    gr = live.grDb;
    const float i = juce::jmax (in[0], in[1]), o = juce::jmax (out[0], out[1]);
    if (i >= inHold || now - inHoldT > 2.0) { inHold = i; inHoldT = now; }
    if (o >= outHold || now - outHoldT > 2.0) { outHold = o; outHoldT = now; }
    if (gr <= grHold || now - grHoldT > 2.0) { grHold = gr; grHoldT = now; }

    // meters that stand still cost nothing
    const auto v = visible();
    if (v.level != shown.level || v.text != shown.text || ! juce::exactlyEqual (v.gr, shown.gr) || ! juce::exactlyEqual (v.grHold, shown.grHold))
        repaint();
}

juce::Rectangle<float> MeterView::barArea() const { return getLocalBounds().toFloat().withTrimmedTop (22.6f).withTrimmedBottom (24.0f); }

/** What the picture depends on: bar ends and hold marks in quarter px, numbers as they are written. */
MeterView::Shown MeterView::visible() const
{
    const auto b = barArea();
    auto snap = [] (float px) { return std::round (px * 4.0f) * 0.25f; };
    auto level = [&] (float db) { return snap (juce::jmap (juce::jlimit (-60.0f, 6.0f, db), -60.0f, 6.0f, 0.0f, b.getHeight())) * (db > 0.0f ? -1.0f : 1.0f); };   // negative = over
    auto depth = [&] (float db) { return snap (b.getHeight() * juce::jlimit (0.0f, 1.0f, -db / 24.0f)); };
    auto number = [] (float v) { return v > -99.0f ? juce::roundToInt (v * 10.0f) : -10000; };
    Shown s;
    s.level = { level (in[0]), level (in[1]), level (out[0]), level (out[1]), level (inHold), level (outHold) };
    s.gr = depth (gr);
    s.grHold = depth (grHold);
    s.text = { number (inHold), number (grHold), number (outHold) };
    return s;
}

void MeterView::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto b = barArea();
    constexpr float inX = 19.2f, grX = 45.6f, outX = 72.0f;
    shown = visible();

    auto track = [&] (juce::Rectangle<float> r)
    {
        g.setColour (juce::Colours::black.withAlpha (0.42f));
        g.fillRoundedRectangle (r, r.getWidth() * 0.5f);
    };
    auto write = [&] (const juce::String& s, float x, float y, float size, juce::Colour c)
    {
        g.setFont (st::fonts::semibold (size));
        g.setColour (c);
        g.drawText (s, juce::Rectangle<float> (40.0f, 16.0f).withCentre ({ x, y }), juce::Justification::centred, false);
    };
    const float numberY = b.getY() - 13.4f, nameY = b.getBottom() + 12.4f;

    // input and output: two slim grey bars each with a hold mark, coral when over 0 dB
    const juce::ColourGradient grey (t.spectrum.withAlpha (0.92f), 0.0f, b.getY(), t.textFaint.withAlpha (0.4f), 0.0f, b.getBottom(), false);
    auto pair = [&] (size_t first, float held, float hold, int text, float x, const char* name)
    {
        for (size_t c = 0; c < 2; ++c)
        {
            const auto slot = juce::Rectangle<float> (x - 6.4f + 8.0f * (float) c, b.getY(), 4.8f, b.getHeight());
            track (slot);
            const float height = std::abs (shown.level[first + c]);
            if (height >= 0.5f)
            {
                g.setGradientFill (grey);
                if (shown.level[first + c] < 0.0f) g.setColour (t.danger);
                g.fillRoundedRectangle (slot.withTop (slot.getBottom() - height), juce::jmin (2.4f, height * 0.5f));
            }
            if (std::abs (held) >= 1.0f)
            {
                g.setColour (held < 0.0f ? t.danger : t.curve);
                g.fillRoundedRectangle (juce::Rectangle<float> (6.4f, 1.6f).withCentre ({ slot.getCentreX(), juce::jmax (slot.getY() + 0.8f, slot.getBottom() - std::abs (held)) }), 0.8f);
            }
        }
        write (text > -10000 ? juce::String (hold, 1) : juce::String ("-inf"), x, numberY, 11.1f, hold > 0.0f ? t.danger : t.silkInk);
        write (name, x, nameY, 11.6f, t.textFaint);
    };
    pair (0, shown.level[4], inHold, shown.text[0], inX, "In");
    pair (2, shown.level[5], outHold, shown.text[2], outX, "Out");

    // gain reduction: one purple bar from the top, 0..24 dB, with a hold mark
    const auto slot = juce::Rectangle<float> (grX - 4.8f, b.getY(), 9.6f, b.getHeight());
    track (slot);
    g.setColour (style::grColour());
    if (shown.gr >= 0.5f) g.fillRoundedRectangle (slot.withHeight (shown.gr), juce::jmin (4.8f, shown.gr * 0.5f));
    if (shown.grHold >= 1.0f)
        g.fillRoundedRectangle (juce::Rectangle<float> (11.2f, 1.6f).withCentre ({ grX, juce::jmin (slot.getBottom() - 0.8f, slot.getY() + shown.grHold) }), 0.8f);
    write (grHold < -0.05f ? juce::String (grHold, 1) : juce::String ("0.0"), grX, numberY, 11.1f, grHold < -0.05f ? style::grColour() : t.silkInk);
    write ("GR", grX, nameY, 11.6f, t.textFaint);
}

} // namespace stdc
