#include "csyntaxpalette.h"
#include "cbasepalette.h"
#include "colorutils.h"

#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QPalette>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace {

// OKLCH hues: red 25, orange 55, amber 75, yellow 100, green 145, teal 180, cyan 205, blue 260, violet 300, magenta 340

constexpr double diagnosticRedHue = 25.0;
constexpr double informationHue = 75.0;
constexpr std::array<double, 4> keywordFallbackHues{ 260.0, 300.0, 340.0, 205.0 };

// The families whose hue is searched for; the keyword family takes the accent's
enum HuedFamily { StringFamily, TypeFamily, NumberFamily, FunctionFamily, MetaFamily, HuedFamilyCount };

struct HuePreference
{
	double weight; // how much the family's preference counts against the others'
	std::array<double, 8> rankedHues;
};

using HuePreferences = std::array<HuePreference, HuedFamilyCount>; // indexed by HuedFamily

constexpr HuePreferences darkHuePreferences{ {
	{ 5.0, { 145.0, 55.0, 100.0, 180.0, 205.0, 340.0, 300.0, 260.0 } },
	{ 4.0, { 205.0, 180.0, 260.0, 300.0, 145.0, 100.0, 55.0, 340.0 } },
	{ 3.0, { 300.0, 340.0, 55.0, 100.0, 260.0, 145.0, 180.0, 205.0 } },
	{ 3.0, { 100.0, 260.0, 55.0, 145.0, 205.0, 180.0, 300.0, 340.0 } },
	{ 2.0, { 340.0, 55.0, 300.0, 180.0, 100.0, 260.0, 145.0, 205.0 } },
} };

// Yellow and cyan are nearly grey where they are dark enough to read on a light background: orange, and a cyan closer to blue, come first
constexpr HuePreferences lightHuePreferences{ {
	{ 5.0, { 145.0, 55.0, 100.0, 180.0, 205.0, 340.0, 300.0, 260.0 } },
	{ 4.0, { 230.0, 205.0, 180.0, 260.0, 300.0, 145.0, 100.0, 340.0 } },
	{ 3.0, { 300.0, 340.0, 55.0, 100.0, 260.0, 145.0, 180.0, 205.0 } },
	{ 3.0, { 50.0, 100.0, 260.0, 145.0, 205.0, 180.0, 300.0, 340.0 } },
	{ 2.0, { 340.0, 55.0, 300.0, 180.0, 100.0, 260.0, 145.0, 205.0 } },
} };

// Minimum hue distances between families, tried in order. 0 always finds an assignment.
constexpr std::array<double, 6> familySeparations{ 45.0, 40.0, 35.0, 30.0, 25.0, 0.0 };
constexpr int hueStep = 5;
constexpr double rankPenalty = 20.0; // degrees of hue distance a family gives up for one rank of preference

constexpr double redRadius = 25.0;              // kept by every family: only diagnostics are red
constexpr double avoidedHueRadius = 30.0;       // kept from a chromatic text or background colour
constexpr double chromaticText = 0.04;          // OKLCH chroma from which the text's hue is avoided
constexpr double chromaticBackground = 0.03;    // the same for the background
constexpr double minAccentChroma = 0.05;        // a greyer accent has no hue to give the keywords

constexpr double tokenContrastShareOfText = 0.6;
constexpr double secondaryTierContrastFactor = 1.35;
constexpr double maxSecondaryContrastShareOfText = 0.95;
constexpr double commentContrastShareOfToken = 0.75;
constexpr double minCommentContrast = 3.0;
constexpr double maxCommentChroma = 0.05;
constexpr double documentationChroma = 0.06;
constexpr float alertBackgroundMix = 0.15f;

struct PolarityLimits
{
	double minChroma, maxChroma; // clamp the accent's chroma, which every family takes; a hue that cannot reach it at its contrast gets less
	double minTokenContrast, maxTokenContrast;
};

constexpr PolarityLimits darkLimits{ 0.17, 0.21, 4.5, 6.0 };
constexpr PolarityLimits lightLimits{ 0.25, 0.30, 4.5, 5.0 };

struct AvoidedHue
{
	double hue;
	double radius;
};

// Requires hues in 0..360
[[nodiscard]] double hueDistance(double a, double b)
{
	const double distance = std::abs(a - b);
	return std::min(distance, 360.0 - distance);
}

[[nodiscard]] bool hueAllowed(double hue, std::span<const AvoidedHue> avoided)
{
	return std::ranges::all_of(avoided, [hue](const AvoidedHue& a) { return hueDistance(hue, a.hue) >= a.radius; });
}

// The cheapest hues for the families at least `separation` apart and from the keyword hue: branch and bound, each family
// trying its candidates cheapest first
class FamilyHueSearch
{
public:
	FamilyHueSearch(const HuePreferences& preferences, double separation, double keywordHue, std::span<const AvoidedHue> avoided) :
		_separation{ separation }
	{
		for (size_t family = 0; family < HuedFamilyCount; ++family)
		{
			for (int hue = 0; hue < 360; hue += hueStep)
			{
				if (hueAllowed(hue, avoided) && hueDistance(hue, keywordHue) >= separation)
					_candidates[family].emplace_back(familyCost(preferences[family], hue), hue);
			}
			std::ranges::sort(_candidates[family]);
		}

		search(0, 0.0);
	}

	[[nodiscard]] bool found() const { return _bestCost < std::numeric_limits<double>::infinity(); }
	[[nodiscard]] const std::array<double, HuedFamilyCount>& hues() const { return _best; }

private:
	[[nodiscard]] static double familyCost(const HuePreference& preference, double hue)
	{
		double cost = std::numeric_limits<double>::infinity();
		for (size_t rank = 0; rank < preference.rankedHues.size(); ++rank)
			cost = std::min(cost, hueDistance(hue, preference.rankedHues[rank]) + rankPenalty * static_cast<double>(rank));
		return preference.weight * cost;
	}

	void search(size_t family, double cost)
	{
		if (family == HuedFamilyCount)
		{
			_bestCost = cost;
			_best = _chosen;
			return;
		}

		for (const auto& [candidateCost, hue] : _candidates[family])
		{
			if (cost + candidateCost >= _bestCost)
				break; // The candidates are sorted by cost

			const auto chosenSoFar = std::span{ _chosen }.first(family);
			if (std::ranges::any_of(chosenSoFar, [this, hue](double chosen) { return hueDistance(hue, chosen) < _separation; }))
				continue;

			_chosen[family] = hue;
			search(family + 1, cost + candidateCost);
		}
	}

	const double _separation;
	std::array<std::vector<std::pair<double, double>>, HuedFamilyCount> _candidates; // (cost, hue)
	std::array<double, HuedFamilyCount> _chosen{};
	std::array<double, HuedFamilyCount> _best{};
	double _bestCost = std::numeric_limits<double>::infinity();
};

[[nodiscard]] std::array<double, HuedFamilyCount> familyHues(const HuePreferences& preferences, double keywordHue, std::span<const AvoidedHue> avoided)
{
	for (const double separation : familySeparations)
	{
		const FamilyHueSearch search{ preferences, separation, keywordHue, avoided };
		if (search.found())
			return search.hues();
	}

	assert_and_return_unconditional_r("Separation 0 always finds hues", {});
}

} // namespace

CSyntaxPalette syntaxPaletteFor(const QPalette& palette)
{
	const QColor background = palette.color(QPalette::Base);
	const QColor text = palette.color(QPalette::Text);
	// Qt derives PlaceholderText from Text at half opacity where a palette leaves it unset
	const QColor placeholderText = palette.color(QPalette::PlaceholderText);
	const QColor dimText = ColorUtils::mix(background, placeholderText, placeholderText.alphaF());

	const bool dark = ColorUtils::relativeLuminance(text) > ColorUtils::relativeLuminance(background);
	const PolarityLimits& limits = dark ? darkLimits : lightLimits;

	const ColorUtils::Oklch textColor = ColorUtils::toOklch(text);
	const ColorUtils::Oklch backgroundColor = ColorUtils::toOklch(background);
	const ColorUtils::Oklch accent = ColorUtils::toOklch(palette.color(QPalette::Accent));
	const ColorUtils::Oklch dim = ColorUtils::toOklch(dimText);

	// A family in the text's hue reads as plain text; one in a tinted background's hue looks muddy on it
	std::vector<AvoidedHue> avoided{ { diagnosticRedHue, redRadius } };
	if (textColor.chroma >= chromaticText)
		avoided.push_back({ textColor.hue, avoidedHueRadius });
	if (backgroundColor.chroma >= chromaticBackground)
		avoided.push_back({ backgroundColor.hue, avoidedHueRadius });

	double keywordHue = keywordFallbackHues.front();
	if (accent.chroma >= minAccentChroma && hueAllowed(accent.hue, avoided))
		keywordHue = accent.hue;
	else if (const auto allowedFallback = std::ranges::find_if(keywordFallbackHues, [&avoided](double hue) { return hueAllowed(hue, avoided); });
			 allowedFallback != keywordFallbackHues.end())
		keywordHue = *allowedFallback;

	const std::array<double, HuedFamilyCount> hues = familyHues(dark ? darkHuePreferences : lightHuePreferences, keywordHue, avoided);

	const double chroma = std::clamp(accent.chroma, limits.minChroma, limits.maxChroma);
	const double textContrast = ColorUtils::contrastRatio(text, background);
	const double primaryContrast = std::min(textContrast,
		std::clamp(textContrast * tokenContrastShareOfText, limits.minTokenContrast, limits.maxTokenContrast));
	const double secondaryContrast = std::min(textContrast * maxSecondaryContrastShareOfText, primaryContrast * secondaryTierContrastFactor);
	const double commentContrast = std::max(minCommentContrast,
		std::min(ColorUtils::contrastRatio(dimText, background), primaryContrast * commentContrastShareOfToken));

	const auto family = [&](double hue) {
		return CSyntaxPalette::Family{
			.primary = ColorUtils::oklchColorWithContrast(chroma, hue, background, primaryContrast),
			.secondary = ColorUtils::oklchColorWithContrast(chroma, hue, background, secondaryContrast),
		};
	};

	const QColor error = defaultErrorText(background, text);
	return {
		.text = text,
		.keyword = family(keywordHue),
		.string = family(hues[StringFamily]),
		.type = family(hues[TypeFamily]),
		.number = family(hues[NumberFamily]),
		.function = family(hues[FunctionFamily]),
		.meta = family(hues[MetaFamily]),
		.comment = ColorUtils::oklchColorWithContrast(std::min(dim.chroma, maxCommentChroma), dim.hue, background, commentContrast),
		.documentation = ColorUtils::oklchColorWithContrast(documentationChroma, keywordHue, background, commentContrast),
		.commentTag = ColorUtils::oklchColorWithContrast(chroma, keywordHue, background, commentContrast),
		.error = error,
		.alertBackground = ColorUtils::mix(background, error, alertBackgroundMix),
		.information = ColorUtils::oklchColorWithContrast(chroma, informationHue, background, primaryContrast),
		.regionBackground = palette.color(QPalette::AlternateBase),
	};
}
