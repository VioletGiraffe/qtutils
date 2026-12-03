#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QPalette>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <span>

namespace ColorUtils
{
	namespace detail {
		inline double linearized(float channel)
		{
			const double value = static_cast<double>(channel);
			return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
		}

		// The inverse of linearized()
		inline double delinearized(double value)
		{
			return value <= 0.03928 / 12.92 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
		}
	}

	// t = 0 yields `a`, t = 1 yields `b`. Blended in sRGB rather than linear space, unlike the luminance
	// maths below: these are colours picked by eye, and linear mixing shifts them off what was chosen.
	[[nodiscard]] inline QColor mix(const QColor& a, const QColor& b, float t)
	{
		return QColor::fromRgbF(
			std::lerp(a.redF(), b.redF(), t),
			std::lerp(a.greenF(), b.greenF(), t),
			std::lerp(a.blueF(), b.blueF(), t));
	}

	[[nodiscard]] inline double relativeLuminance(const QColor& c)
	{
		return 0.2126 * detail::linearized(c.redF()) + 0.7152 * detail::linearized(c.greenF())
			+ 0.0722 * detail::linearized(c.blueF());
	}

	// The WCAG ratio, from 1 (identical) to 21 (black on white).
	[[nodiscard]] inline double contrastRatio(const QColor& a, const QColor& b)
	{
		const double la = relativeLuminance(a), lb = relativeLuminance(b);
		return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
	}

	// 'preferred' while it keeps 'minContrast' on 'fill', otherwise black or white, whichever contrasts more
	[[nodiscard]] inline QColor readableTextOn(const QColor& fill, const QColor& preferred, double minContrast = 4.5)
	{
		if (contrastRatio(preferred, fill) >= minContrast)
			return preferred;

		return contrastRatio(Qt::black, fill) >= contrastRatio(Qt::white, fill) ? QColor{ Qt::black } : QColor{ Qt::white };
	}

	// 'text' faded into the 'fill' it is drawn on
	[[nodiscard]] inline QColor disabledTextOn(const QColor& fill, const QColor& text)
	{
		return mix(text, fill, 0.45f);
	}

	// Hues spread around the colour wheel, in order of preference: yellow, magenta, green, cyan
	inline constexpr std::array<int, 4> spreadHues{ 60, 300, 120, 180 };

	// The first of 'candidateHues' at least 'minDistance' degrees from every saturated palette accent (Highlight, Accent, Link),
	// or else the candidate furthest from its nearest accent. For marks meant to stand out from the theme. Requires a candidate.
	[[nodiscard]] inline int hueDistinctFromPalette(const QPalette& palette, std::span<const int> candidateHues = spreadHues, int minDistance = 60)
	{
		const auto distanceToNearestAccent = [&palette](int hue) {
			int nearest = 180;
			for (const QPalette::ColorRole role : { QPalette::Highlight, QPalette::Accent, QPalette::Link })
			{
				const QColor color = palette.color(role);
				if (color.hsvSaturation() < 64) // A grey has no hue to clash with
					continue;

				const int distance = std::abs(hue - color.hsvHue());
				nearest = std::min({ nearest, distance, 360 - distance });
			}
			return nearest;
		};

		for (const int hue : candidateHues)
		{
			if (distanceToNearestAccent(hue) >= minDistance)
				return hue;
		}

		return *std::ranges::max_element(candidateHues, {}, distanceToNearestAccent);
	}

	// 'hue' at full saturation, its lightness stepped away from 'background' until it reaches 'targetContrast' against it.
	// Ends at white or black when the contrast is out of reach.
	[[nodiscard]] inline QColor saturatedColorWithContrast(int hue, const QColor& background, double targetContrast)
	{
		const double backgroundLuminance = relativeLuminance(background);
		const bool lighterThanBackground = contrastRatio(background, Qt::white) > contrastRatio(background, Qt::black);

		constexpr int steps = 50;
		QColor color;
		for (int step = 0; step <= steps; ++step)
		{
			const float lightness = static_cast<float>(lighterThanBackground ? step : steps - step) / steps;
			color = QColor::fromHslF(static_cast<float>(hue) / 360.0f, 1.0f, lightness);

			// A colour on the near side of the background's luminance reaches the contrast in the wrong direction
			const double luminance = relativeLuminance(color);
			const bool pastBackground = lighterThanBackground ? luminance > backgroundLuminance : luminance < backgroundLuminance;
			if (pastBackground && contrastRatio(color, background) >= targetContrast)
				break;
		}

		return color;
	}

	// OKLCH, the polar form of OKLab: lightness 0..1, chroma from 0 (grey) to about 0.37, hue in degrees.
	// Perceptually uniform: equal steps look alike across hues, unlike HSL.
	struct Oklch
	{
		double lightness = 0.0;
		double chroma = 0.0;
		double hue = 0.0;
	};

	[[nodiscard]] inline Oklch toOklch(const QColor& color)
	{
		const double r = detail::linearized(color.redF()), g = detail::linearized(color.greenF()), b = detail::linearized(color.blueF());
		const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
		const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
		const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);

		const double labA = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
		const double labB = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
		const double hue = std::atan2(labB, labA) * 180.0 / std::numbers::pi;
		return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, std::hypot(labA, labB), hue < 0.0 ? hue + 360.0 : hue };
	}

	// A chroma beyond the sRGB gamut is reduced, keeping the lightness and hue
	[[nodiscard]] inline QColor fromOklch(const Oklch& color)
	{
		const auto linearRgb = [&color](double chroma) {
			const double hueRadians = color.hue * std::numbers::pi / 180.0;
			const double labA = chroma * std::cos(hueRadians), labB = chroma * std::sin(hueRadians);
			const double l = std::pow(color.lightness + 0.3963377774 * labA + 0.2158037573 * labB, 3);
			const double m = std::pow(color.lightness - 0.1055613458 * labA - 0.0638541728 * labB, 3);
			const double s = std::pow(color.lightness - 0.0894841775 * labA - 1.2914855480 * labB, 3);
			return std::array{
				4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
				-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
				-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s,
			};
		};
		const auto inGamut = [](const std::array<double, 3>& rgb) {
			return std::ranges::all_of(rgb, [](double channel) { return channel >= -1e-6 && channel <= 1.0 + 1e-6; });
		};

		std::array<double, 3> rgb = linearRgb(color.chroma);
		if (!inGamut(rgb))
		{
			double fitting = 0.0, exceeding = color.chroma;
			for (int i = 0; i < 30; ++i)
			{
				const double chroma = (fitting + exceeding) / 2.0;
				if (inGamut(linearRgb(chroma)))
					fitting = chroma;
				else
					exceeding = chroma;
			}
			rgb = linearRgb(fitting);
		}

		const auto channel = [](double linear) { return static_cast<float>(detail::delinearized(std::clamp(linear, 0.0, 1.0))); };
		return QColor::fromRgbF(channel(rgb[0]), channel(rgb[1]), channel(rgb[2]));
	}

	// 'chroma' and 'hue' at the lightness on the far side of 'background' that just reaches 'targetContrast' against it.
	// Ends at black or white when the contrast is out of reach.
	[[nodiscard]] inline QColor oklchColorWithContrast(double chroma, double hue, const QColor& background, double targetContrast)
	{
		const bool lighterThanBackground = contrastRatio(background, Qt::white) > contrastRatio(background, Qt::black);

		// The contrast grows with the distance from the background's lightness
		double tooClose = toOklch(background).lightness, farEnough = lighterThanBackground ? 1.0 : 0.0;
		for (int i = 0; i < 40; ++i)
		{
			const double lightness = (tooClose + farEnough) / 2.0;
			if (contrastRatio(fromOklch({ lightness, chroma, hue }), background) >= targetContrast)
				farEnough = lightness;
			else
				tooClose = lightness;
		}

		return fromOklch({ farEnough, chroma, hue });
	}

	enum class SearchMatch { Current, Other };

	// Fill marking a search match: a hue distinct from the palette, the current match contrasting more with Base than the others
	[[nodiscard]] inline QColor searchMatchFill(const QPalette& palette, SearchMatch match)
	{
		return saturatedColorWithContrast(hueDistinctFromPalette(palette), palette.color(QPalette::Base), match == SearchMatch::Current ? 3.0 : 1.8);
	}
}
