// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ImageCompare.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace jasperengine::editor::shadercost {

namespace {

    // half floats round a value near 1 by up to 1/4096: not a difference of the shader's
    constexpr double kHalfRounding = 1.0 / 2048.0;
    constexpr double kFlipPi = 3.14159265358979323846;
    constexpr double kPixelsPerDegree = 67.0206;

    using Channel = std::vector<float>;

    struct Color3 {
        double a = 0.0, b = 0.0, c = 0.0;
    };

    double srgbToLinearValue(double v) {
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    }

    // rows of the linear sRGB to XYZ matrix; their sums are the white point
    constexpr double kXyz[3][3] = {{0.4123907993, 0.3575843394, 0.1804807884}, {0.2126390059, 0.7151686788, 0.0721923154}, {0.0193308187, 0.1191947798, 0.9505321522}};
    constexpr double kRgb[3][3] = {{3.2409699419, -1.5373831776, -0.4986107603}, {-0.9692436363, 1.8759675015, 0.0415550574}, {0.0556300797, -0.2039769589, 1.0569715142}};
    constexpr double kWhite[3] = {0.9504559271, 1.0, 1.0890577508};

    Color3 multiply(const double (&m)[3][3], const Color3& v) {
        return {m[0][0] * v.a + m[0][1] * v.b + m[0][2] * v.c, m[1][0] * v.a + m[1][1] * v.b + m[1][2] * v.c, m[2][0] * v.a + m[2][1] * v.b + m[2][2] * v.c};
    }

    // the opponent space the paper filters in: linear, unlike L*a*b*
    Color3 linearToOpponent(const Color3& rgb) {
        const Color3 xyz = multiply(kXyz, rgb);
        const double x = xyz.a / kWhite[0], y = xyz.b / kWhite[1], z = xyz.c / kWhite[2];
        return {116.0 * y - 16.0, 500.0 * (x - y), 200.0 * (y - z)};
    }

    Color3 opponentToLinear(const Color3& v) {
        const double y = (v.a + 16.0) / 116.0, x = y + v.b / 500.0, z = y - v.c / 200.0;
        return multiply(kRgb, {x * kWhite[0], y * kWhite[1], z * kWhite[2]});
    }

    // L*a*b* with the Hunt effect: a colour difference counts less in the dark
    Color3 linearToHuntLab(const Color3& rgb) {
        const Color3 xyz = multiply(kXyz, rgb);
        const auto f = [](double t) { return t > 216.0 / 24389.0 ? std::cbrt(t) : (24389.0 / 27.0 * t + 16.0) / 116.0; };
        const double x = f(xyz.a / kWhite[0]), y = f(xyz.b / kWhite[1]), z = f(xyz.c / kWhite[2]);
        const double lightness = 116.0 * y - 16.0;
        return {lightness, 0.01 * lightness * 500.0 * (x - y), 0.01 * lightness * 200.0 * (y - z)};
    }

    double hyab(const Color3& p, const Color3& q) {
        return std::fabs(p.a - q.a) + std::hypot(p.b - q.b, p.c - q.c);
    }

    // `rows` then `columns`, the border repeated
    Channel convolve(const Channel& in, int width, int height, const std::vector<double>& rowKernel, const std::vector<double>& columnKernel) {
        const int radius = static_cast<int>(rowKernel.size() / 2);
        Channel between(in.size()), out(in.size());
        for (int y = 0; y < height; y++) {
            const float* line = in.data() + static_cast<size_t>(y) * width;
            for (int x = 0; x < width; x++) {
                double sum = 0.0;
                for (int k = -radius; k <= radius; k++) sum += rowKernel[k + radius] * line[std::clamp(x + k, 0, width - 1)];
                between[static_cast<size_t>(y) * width + x] = static_cast<float>(sum);
            }
        }
        std::vector<double> sums(width);
        for (int y = 0; y < height; y++) {
            std::fill(sums.begin(), sums.end(), 0.0);
            for (int k = -radius; k <= radius; k++) {
                const float* line = between.data() + static_cast<size_t>(std::clamp(y + k, 0, height - 1)) * width;
                for (int x = 0; x < width; x++) sums[x] += columnKernel[k + radius] * line[x];
            }
            for (int x = 0; x < width; x++) out[static_cast<size_t>(y) * width + x] = static_cast<float>(sums[x]);
        }
        return out;
    }

    // One Gaussian of the contrast sensitivity: exp(-pi^2 x^2 / b), x in degrees
    std::vector<double> sensitivityKernel(double b, int radius, double& sum) {
        std::vector<double> kernel(2 * radius + 1);
        sum = 0.0;
        for (int k = -radius; k <= radius; k++) {
            const double x = k / kPixelsPerDegree;
            kernel[k + radius] = std::exp(-kFlipPi * kFlipPi * x * x / b);
            sum += kernel[k + radius];
        }
        for (double& value : kernel) value /= sum;
        return kernel;
    }

    std::array<Channel, 3> sensitivityFilter(const std::array<Channel, 3>& in, int width, int height) {
        // the paper's contrast sensitivity of the achromatic, red-green and blue-yellow channels
        constexpr double kAchromatic = 0.0047, kRedGreen = 0.0053;
        constexpr double kBlueYellow[2][2] = {{34.1, 0.04}, {13.5, 0.025}};
        const int radius = static_cast<int>(std::ceil(3.0 * std::sqrt(0.04 / (2.0 * kFlipPi * kFlipPi)) * kPixelsPerDegree));
        double sum = 0.0;
        const std::vector<double> achromatic = sensitivityKernel(kAchromatic, radius, sum), redGreen = sensitivityKernel(kRedGreen, radius, sum);
        double wideSum = 0.0, narrowSum = 0.0;
        const std::vector<double> wide = sensitivityKernel(kBlueYellow[0][1], radius, wideSum), narrow = sensitivityKernel(kBlueYellow[1][1], radius, narrowSum);
        const double wideWeight = kBlueYellow[0][0] * std::sqrt(kFlipPi / kBlueYellow[0][1]) * wideSum * wideSum;
        const double narrowWeight = kBlueYellow[1][0] * std::sqrt(kFlipPi / kBlueYellow[1][1]) * narrowSum * narrowSum;
        std::array<Channel, 3> out = {convolve(in[0], width, height, achromatic, achromatic), convolve(in[1], width, height, redGreen, redGreen),
                                      convolve(in[2], width, height, wide, wide)};
        const Channel second = convolve(in[2], width, height, narrow, narrow);
        for (size_t i = 0; i < second.size(); i++)
            out[2][i] = static_cast<float>((wideWeight * out[2][i] + narrowWeight * second[i]) / (wideWeight + narrowWeight));
        return out;
    }

    // Edges (first derivative) and points (second) of the achromatic channel, their strength per pixel
    void features(const Channel& achromatic, int width, int height, Channel& edges, Channel& points) {
        const double deviation = 0.5 * 0.082 * kPixelsPerDegree;
        const int radius = static_cast<int>(std::ceil(3.0 * deviation));
        std::vector<double> blur(2 * radius + 1), first(2 * radius + 1), second(2 * radius + 1);
        double blurSum = 0.0, firstSum = 0.0, above = 0.0, below = 0.0;
        for (int k = -radius; k <= radius; k++) {
            const double g = std::exp(-(k * k) / (2.0 * deviation * deviation));
            blur[k + radius] = g;
            first[k + radius] = -k * g;
            second[k + radius] = (k * k / (deviation * deviation) - 1.0) * g;
            blurSum += g;
            firstSum += std::max(first[k + radius], 0.0);
            (second[k + radius] > 0.0 ? above : below) += second[k + radius];
        }
        for (double& value : blur) value /= blurSum;
        for (double& value : first) value /= firstSum;
        for (double& value : second) value /= value > 0.0 ? above : -below;
        const Channel edgeX = convolve(achromatic, width, height, first, blur), edgeY = convolve(achromatic, width, height, blur, first);
        const Channel pointX = convolve(achromatic, width, height, second, blur), pointY = convolve(achromatic, width, height, blur, second);
        edges.resize(achromatic.size());
        points.resize(achromatic.size());
        for (size_t i = 0; i < achromatic.size(); i++) {
            edges[i] = std::hypot(edgeX[i], edgeY[i]);
            points[i] = std::hypot(pointX[i], pointY[i]);
        }
    }

    struct FlipSide {
        std::array<Channel, 3> filtered;
        Channel edges, points;
    };

    FlipSide flipSide(const FloatImage& image) {
        const size_t count = static_cast<size_t>(image.width) * image.height;
        std::array<Channel, 3> opponent;
        for (Channel& channel : opponent) channel.resize(count);
        Channel achromatic(count);
        for (size_t i = 0; i < count; i++) {
            Color3 rgb;
            double* parts[3] = {&rgb.a, &rgb.b, &rgb.c};
            for (int c = 0; c < 3; c++) *parts[c] = srgbToLinearValue(std::clamp(static_cast<double>(image.rgba[i * 4 + c]), 0.0, 1.0));
            const Color3 v = linearToOpponent(rgb);
            opponent[0][i] = static_cast<float>(v.a);
            opponent[1][i] = static_cast<float>(v.b);
            opponent[2][i] = static_cast<float>(v.c);
            achromatic[i] = static_cast<float>((v.a + 16.0) / 116.0);
        }
        FlipSide side;
        side.filtered = sensitivityFilter(opponent, image.width, image.height);
        features(achromatic, image.width, image.height, side.edges, side.points);
        return side;
    }

    bool finiteImage(const FloatImage& image) {
        return std::all_of(image.rgba.begin(), image.rgba.end(), [](float v) { return std::isfinite(v); });
    }

    // a limit, or what the drawing itself moves by between two renders of one shader
    double similarShare(const ImageDifference& difference, const ImageDifference& noise) {
        return std::max({difference.flipMean / std::max(kSimilarMean, 2.0 * noise.flipMean), difference.flipP99 / std::max(kSimilarP99, 2.0 * noise.flipP99),
                         difference.flipPeak / std::max(kSimilarPeak, 2.0 * noise.flipPeak)});
    }

}

const char* toleranceName(ImageTolerance tolerance) {
    return tolerance == ImageTolerance::Identical ? "identical" : "similar";
}

std::vector<float> flipMap(const FloatImage& before, const FloatImage& after) {
    constexpr double kColorExponent = 0.7, kFeatureExponent = 0.5, kKnee = 0.4, kKneeValue = 0.95;
    const FlipSide a = flipSide(before), b = flipSide(after);
    const double largest = std::pow(hyab(linearToHuntLab({0.0, 1.0, 0.0}), linearToHuntLab({0.0, 0.0, 1.0})), kColorExponent);
    const double knee = kKnee * largest;
    const auto lab = [](const FlipSide& side, size_t i) {
        const Color3 rgb = opponentToLinear({side.filtered[0][i], side.filtered[1][i], side.filtered[2][i]});
        return linearToHuntLab({std::clamp(rgb.a, 0.0, 1.0), std::clamp(rgb.b, 0.0, 1.0), std::clamp(rgb.c, 0.0, 1.0)});
    };
    std::vector<float> map(a.edges.size());
    for (size_t i = 0; i < map.size(); i++) {
        double color = std::pow(hyab(lab(a, i), lab(b, i)), kColorExponent);
        color = color < knee ? color * kKneeValue / knee : kKneeValue + (color - knee) / (largest - knee) * (1.0 - kKneeValue);
        const double feature = std::pow(std::max(std::fabs(a.edges[i] - b.edges[i]), std::fabs(a.points[i] - b.points[i])) / std::sqrt(2.0), kFeatureExponent);
        map[i] = static_cast<float>(std::clamp(std::pow(color, 1.0 - std::min(feature, 1.0)), 0.0, 1.0));
    }
    return map;
}

ImageDifference compareImages(const FloatImage& before, const FloatImage& after, bool flip) {
    ImageDifference difference;
    if (before.empty() || before.width != after.width || before.height != after.height || before.rgba.size() != after.rgba.size()) {
        difference.problem = "the two images have different sizes";
        return difference;
    }
    const bool finiteBefore = finiteImage(before), finiteAfter = finiteImage(after);
    if (!finiteBefore || !finiteAfter) {
        difference.problem = std::string("the ") + (finiteAfter ? "old" : finiteBefore ? "new" : "old and the new") + " version writes NaN or infinity";
        return difference;
    }
    difference.comparable = true;
    for (size_t i = 0; i < before.rgba.size(); i++) {
        if (i % 4 == 3) continue;
        const double a = before.rgba[i], b = after.rgba[i];
        const double amount = std::fabs(a - b) / std::max({1.0, std::fabs(a), std::fabs(b)});
        if (amount <= difference.largest) continue;
        difference.largest = amount;
        difference.x = static_cast<int>(i / 4 % static_cast<size_t>(before.width));
        difference.y = static_cast<int>(i / 4 / static_cast<size_t>(before.width));
    }
    if (!flip || difference.largest == 0.0) return difference;
    std::vector<float> map = flipMap(before, after);
    double sum = 0.0;
    for (float value : map) sum += value;
    difference.flipMean = sum / static_cast<double>(map.size());
    const auto p99 = map.begin() + static_cast<std::ptrdiff_t>((map.size() - 1) * 99 / 100);
    std::nth_element(map.begin(), p99, map.end());
    difference.flipP99 = *p99;
    difference.flipPeak = *std::max_element(p99, map.end());
    return difference;
}

double toleranceShare(const ImageDifference& difference, const ImageDifference& noise, ImageTolerance tolerance) {
    if (!difference.comparable) return HUGE_VAL;
    if (tolerance == ImageTolerance::Similar) return similarShare(difference, noise);
    return difference.largest / (std::max(kIdenticalLargest, noise.largest) + kHalfRounding);
}

bool withinTolerance(const ImageDifference& difference, const ImageDifference& noise, ImageTolerance tolerance) {
    return toleranceShare(difference, noise, tolerance) <= 1.0;
}

std::vector<unsigned char> toRgba8(const FloatImage& image) {
    std::vector<unsigned char> out(image.rgba.size());
    for (size_t i = 0; i < out.size(); i++) {
        const float v = image.rgba[i];
        out[i] = i % 4 == 3 ? 255 : static_cast<unsigned char>(std::lround((std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f) * 255.0f));
    }
    return out;
}

std::vector<unsigned char> differenceRgba8(const FloatImage& before, const FloatImage& after) {
    std::vector<unsigned char> out(before.rgba.size(), 255);
    if (after.rgba.size() != before.rgba.size()) return out;
    for (size_t i = 0; i < out.size(); i++) {
        if (i % 4 == 3) continue;
        const float d = std::fabs(before.rgba[i] - after.rgba[i]) * 8.0f;
        out[i] = static_cast<unsigned char>(std::lround((std::isfinite(d) ? std::min(d, 1.0f) : 1.0f) * 255.0f));
    }
    return out;
}

}
