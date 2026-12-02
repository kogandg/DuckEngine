#include <Duck/RayTraceCpu/Sampler.h>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace Duck;
using namespace Duck::RayTraceCpu;

namespace
{
    // fraction of the unit square below a tilted line through it, sampled with the pixel dimension
    float EstimateEdgeCoverage(ISampler& sampler, IVec2 pixel, int sampleCount)
    {
        int inside = 0;
        for (int i = 0; i < sampleCount; i++)
        {
            sampler.StartPixelSample(pixel, i);
            const Vec2 p = sampler.GetPixel2D();
            inside += (p.y < 0.2f + 0.6f * p.x) ? 1 : 0; // exact area is 0.5
        }
        return static_cast<float>(inside) / static_cast<float>(sampleCount);
    }

    float RmsEdgeError(ISampler& sampler, int sampleCount)
    {
        double sum = 0.0;
        constexpr int PixelCount = 256;
        for (int i = 0; i < PixelCount; i++)
        {
            const double error = EstimateEdgeCoverage(sampler, {i, 3 * i}, sampleCount) - 0.5;
            sum += error * error;
        }
        return static_cast<float>(std::sqrt(sum / PixelCount));
    }

    // every use a bounce can draw. the pixel is drawn once per sample, before any bounce
    constexpr std::array ShadingUses = {SampleUse::MaterialMetallic, SampleUse::MaterialTransmission,
                                        SampleUse::LightChoice,      SampleUse::LightPoint,
                                        SampleUse::BsdfLobe,         SampleUse::BsdfDir,
                                        SampleUse::Roulette};

    // one point in every cell of every 2^k x 2^(m-k) grid: the (0,2)-sequence property
    void CheckElementaryIntervals(const std::vector<Vec2>& points, int m)
    {
        const int count = 1 << m;
        REQUIRE(static_cast<int>(points.size()) == count);
        for (int k = 0; k <= m; k++)
        {
            const int columns = 1 << k;
            const int rows = 1 << (m - k);
            std::vector<int> cells(static_cast<size_t>(count), 0);
            for (const Vec2& p : points)
            {
                const int column = static_cast<int>(p.x * static_cast<float>(columns));
                const int row = static_cast<int>(p.y * static_cast<float>(rows));
                cells[static_cast<size_t>(row * columns + column)]++;
            }
            for (const int cell : cells)
            {
                CHECK(cell == 1);
            }
        }
    }
}

TEST_CASE("Samplers return values in [0, 1)", "[sampler]")
{
    IndependentSampler independent(3u);
    SobolSampler sobol(3u);
    for (ISampler* sampler : {static_cast<ISampler*>(&independent), static_cast<ISampler*>(&sobol)})
    {
        for (int sample = 0; sample < 256; sample++)
        {
            sampler->StartPixelSample({sample % 7, sample % 5}, sample);
            const Vec2 pixel = sampler->GetPixel2D();
            CHECK(pixel.x >= 0.0f);
            CHECK(pixel.x < 1.0f);
            CHECK(pixel.y >= 0.0f);
            CHECK(pixel.y < 1.0f);
            for (int bounce = 0; bounce < 8; bounce++)
            {
                sampler->StartBounce(bounce);
                for (const SampleUse use : ShadingUses)
                {
                    const float u = sampler->Get1D(use);
                    const Vec2 v = sampler->Get2D(use);
                    CHECK(u >= 0.0f);
                    CHECK(u < 1.0f);
                    CHECK(v.x >= 0.0f);
                    CHECK(v.x < 1.0f);
                    CHECK(v.y >= 0.0f);
                    CHECK(v.y < 1.0f);
                }
            }
        }
    }
}

TEST_CASE("Sobol sampler is deterministic and clones match", "[sampler]")
{
    SobolSampler a(9u);
    const std::unique_ptr<ISampler> b = a.Clone();
    a.StartPixelSample({12, 34}, 5);
    b->StartPixelSample({12, 34}, 5);
    for (int bounce = 0; bounce < 6; bounce++)
    {
        a.StartBounce(bounce);
        b->StartBounce(bounce);
        for (const SampleUse use : ShadingUses)
        {
            CHECK(a.Get1D(use) == b->Get1D(use));
            const Vec2 va = a.Get2D(use);
            const Vec2 vb = b->Get2D(use);
            CHECK(va.x == vb.x);
            CHECK(va.y == vb.y);
        }
    }
}

TEST_CASE("Sobol sampler gives different pixels different points", "[sampler]")
{
    SobolSampler sampler;
    sampler.StartPixelSample({0, 0}, 0);
    const Vec2 first = sampler.GetPixel2D();
    sampler.StartPixelSample({1, 0}, 0);
    const Vec2 second = sampler.GetPixel2D();
    sampler.StartPixelSample({0, 1}, 0);
    const Vec2 third = sampler.GetPixel2D();
    CHECK((first.x != second.x || first.y != second.y));
    CHECK((first.x != third.x || first.y != third.y));
}

TEST_CASE("Sobol 2D samples are stratified for every power of two prefix", "[sampler]")
{
    // any aligned block of 2^m samples is stratified in every grid shape, for every (bounce, use) pair.
    // checked for several pixels, bounces, uses and blocks
    SobolSampler sampler(7u);
    for (int pixel = 0; pixel < 8; pixel++)
    {
        for (int bounce = 0; bounce < 3; bounce++)
        {
            for (const SampleUse use : {SampleUse::Pixel, SampleUse::LightPoint, SampleUse::BsdfDir})
            {
                for (const int m : {2, 4, 6})
                {
                    const int count = 1 << m;
                    for (const int block : {0, 1, 3})
                    {
                        std::vector<Vec2> points;
                        for (int i = 0; i < count; i++)
                        {
                            sampler.StartPixelSample({pixel, 2 * pixel}, block * count + i);
                            sampler.StartBounce(bounce);
                            points.push_back(sampler.Get2D(use));
                        }
                        CheckElementaryIntervals(points, m);
                    }
                }
            }
        }
    }
}

TEST_CASE("Sobol 1D samples are stratified for every power of two prefix", "[sampler]")
{
    SobolSampler sampler(11u);
    constexpr int Count = 32;
    for (int bounce = 0; bounce < 3; bounce++)
    {
        for (const SampleUse use : {SampleUse::LightChoice, SampleUse::BsdfLobe, SampleUse::Roulette})
        {
            std::vector<int> cells(Count, 0);
            for (int i = 0; i < Count; i++)
            {
                sampler.StartPixelSample({5, 6}, i);
                sampler.StartBounce(bounce);
                cells[static_cast<size_t>(sampler.Get1D(use) * Count)]++;
            }
            for (const int cell : cells)
            {
                CHECK(cell == 1);
            }
        }
    }
}

TEST_CASE("Sobol values depend only on the pixel, sample, bounce and use", "[sampler]")
{
    // the reason for named uses: skipping a draw (no light sampling on a mirror, no roulette yet) must not shift
    // any later number, so the same use gets the same stratified sequence in every sample of a pixel
    SobolSampler sampler(13u);
    for (int sample = 0; sample < 16; sample++)
    {
        sampler.StartPixelSample({3, 4}, sample);
        sampler.StartBounce(2);
        const Vec2 alone = sampler.Get2D(SampleUse::BsdfDir);

        sampler.StartPixelSample({3, 4}, sample);
        (void)sampler.GetPixel2D();
        sampler.StartBounce(0);
        (void)sampler.Get1D(SampleUse::LightChoice);
        (void)sampler.Get2D(SampleUse::LightPoint);
        sampler.StartBounce(1);
        (void)sampler.Get1D(SampleUse::Roulette);
        sampler.StartBounce(2);
        (void)sampler.Get1D(SampleUse::BsdfLobe);
        const Vec2 afterOthers = sampler.Get2D(SampleUse::BsdfDir);

        CHECK(alone.x == afterOthers.x);
        CHECK(alone.y == afterOthers.y);
    }
}

TEST_CASE("Sobol gives each bounce and each use its own numbers", "[sampler]")
{
    // a collision would correlate two decisions, e.g. which light and which BSDF lobe
    SobolSampler sampler(17u);
    sampler.StartPixelSample({1, 2}, 3);
    std::vector<float> values;
    for (int bounce = 0; bounce < 4; bounce++)
    {
        sampler.StartBounce(bounce);
        for (const SampleUse use : ShadingUses)
        {
            values.push_back(sampler.Get1D(use));
        }
    }
    for (size_t i = 0; i < values.size(); i++)
    {
        for (size_t j = i + 1; j < values.size(); j++)
        {
            CHECK(values[i] != values[j]);
        }
    }
}

TEST_CASE("Sobol repeats a use drawn twice in the same bounce", "[sampler]")
{
    // documents the rule callers rely on: a second draw of the same use is the same number, so anything that
    // needs two independent numbers in one bounce must use two uses
    SobolSampler sampler(19u);
    sampler.StartPixelSample({0, 0}, 7);
    sampler.StartBounce(1);
    const float first = sampler.Get1D(SampleUse::LightChoice);
    const float second = sampler.Get1D(SampleUse::LightChoice);
    CHECK(first == second);
}

TEST_CASE("Starting a pixel sample resets the bounce", "[sampler]")
{
    // the pixel position is drawn before Li calls StartBounce(0). if the bounce carried over from the last path,
    // the pixel dimension would drift with path length
    SobolSampler sampler(23u);
    sampler.StartPixelSample({8, 9}, 4);
    const Vec2 fresh = sampler.GetPixel2D();

    sampler.StartPixelSample({8, 9}, 3);
    sampler.StartBounce(5); // a long previous path
    sampler.StartPixelSample({8, 9}, 4);
    const Vec2 afterLongPath = sampler.GetPixel2D();

    CHECK(fresh.x == afterLongPath.x);
    CHECK(fresh.y == afterLongPath.y);
}

TEST_CASE("Sobol sampler antialiases an edge with less error than independent", "[sampler]")
{
    // at 64 samples Owen scrambled Sobol is typically 3-4x more accurate on an edge
    IndependentSampler independent(1u);
    SobolSampler sobol(1u);
    const float independentError = RmsEdgeError(independent, 64);
    const float sobolError = RmsEdgeError(sobol, 64);
    CHECK(sobolError * 2.0f < independentError);
}
