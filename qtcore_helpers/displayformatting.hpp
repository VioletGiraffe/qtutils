#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QObject>
#include <QString>
#include <QStringBuilder>
#include <QStringList>
#include <QStringView>
#include <QtGlobal>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cctype>
#include <iterator>
#include <stdint.h>

// The argument for the platform built for; otherText covers every platform but Windows and macOS.
// All three deduce one T: mixing plain literals with QString takes textForPlatform<QString>(...).
template <typename T>
[[nodiscard]] T textForPlatform([[maybe_unused]] T windowsText, [[maybe_unused]] T macText, [[maybe_unused]] T otherText)
{
#ifdef Q_OS_WIN
	return windowsText;
#elif defined Q_OS_MACOS
	return macText;
#else
	return otherText;
#endif
}

// Where QFile::moveToTrash() puts a file, named as the system's file manager shows it.
// In a sentence it takes an article: "Move this file to the Trash?"
[[nodiscard]] inline QString trashName()
{
	return textForPlatform(QObject::tr("Recycle Bin"), QObject::tr("Trash"), QObject::tr("Trash"));
}

struct FileSizeFormat
{
	char maxUnit = '\0'; // the largest unit allowed, by its first letter: 'B', 'K', 'M', ...
	QString thousandsSeparator; // inserted into the whole part
	int significantPlaces = 4; // the smallest unit whose whole part fits this many digits is used; 0 selects the largest unit that fits
	int decimalPlaces = 1; // a size in bytes has none
};

// IEC units
[[nodiscard]] inline QString fileSizeToString(uint64_t size, const FileSizeFormat& format = {});
// For tight spaces: the largest unit that fits, as one letter without a space. "12.34M" for 12.34 MiB, "512B".
[[nodiscard]] inline QString fileSizeToShortString(uint64_t size, int decimalPlaces);

[[nodiscard]] inline QString secondsToTimeIntervalString(uint32_t secondsTotal);
// Whole seconds, rounded down: "1:02:03", "12:34", "0:07"
[[nodiscard]] inline QString millisecondsToClockString(int64_t ms);

// The spaces inside each separator-delimited item become non-breaking: word wrap breaks lines only at the separators.
// Text without the separator becomes one unbreakable item.
[[nodiscard]] inline QString wrappableOnlyAtSeparators(const QString& text, QStringView separator);

QString fileSizeToString(uint64_t size, const FileSizeFormat& format)
{
	static constexpr uint64_t KB = 1024ULL;
	static constexpr uint64_t MB = 1024ULL * KB;
	static constexpr uint64_t GB = 1024ULL * MB;
	static constexpr uint64_t TB = 1024ULL * GB;
	static constexpr uint64_t PB = 1024ULL * TB;
	static constexpr uint64_t EB = 1024ULL * PB;

	struct Unit { uint64_t threshold; const char* label; };
	static constexpr Unit units[]{
		{ EB, "EiB" },
		{ PB, "PiB" },
		{ TB, "TiB" },
		{ GB, "GiB" },
		{ MB, "MiB" },
		{ KB, "KiB" },
		{ 0ULL, "B" }
	};

	const char maxUnitUpper = static_cast<char>(std::toupper(static_cast<unsigned char>(format.maxUnit)));

	const uint64_t maxUnitSize = [maxUnitUpper]() -> uint64_t {
		if (maxUnitUpper == 'B')
			return 0ULL; // bytes-only sentinel
		for (const auto& u : units) {
			if (u.label[0] == maxUnitUpper)
				return u.threshold;
		}
		return UINT64_MAX;
	}();

	const auto unitFor = [&](uint64_t bytes) -> const Unit& {
		if (format.significantPlaces > 0)
		{
			// The smallest unit that fits
			for (int i = std::size(units) - 1; i >= 0; --i)
			{
				const Unit& u = units[i];
				if (u.threshold > maxUnitSize || bytes < u.threshold)
					continue;

				int digits = 1;
				for (uint64_t whole = u.threshold == 0ULL ? bytes : bytes / u.threshold; whole >= 10; whole /= 10, ++digits) {}

				if (digits <= format.significantPlaces)
					return u;
			}
		}

		// The largest unit; bytes at the latest
		return *std::ranges::find_if(units, [&](const Unit& u) { return u.threshold <= maxUnitSize && bytes >= u.threshold; });
	};
	const auto valueIn = [&](const Unit& u) {
		return u.threshold == 0ULL ? QString::number(size)
			: QString::number(static_cast<double>(size) / static_cast<double>(u.threshold), 'f', format.decimalPlaces);
	};

	const Unit* chosen = &unitFor(size);
	QString numeric = valueIn(*chosen);
	// Rounding up can reach a value that belongs in the next unit: 1023.999 KiB is "1.00 MiB", not "1024.00 KiB"
	const double roundedSize = numeric.toDouble() * static_cast<double>(chosen->threshold);
	if (roundedSize > static_cast<double>(size) && roundedSize < 0x1p64)
	{
		chosen = &unitFor(static_cast<uint64_t>(roundedSize));
		numeric = valueIn(*chosen);
	}

	// Insert thousands separator into whole part only
	if (!format.thousandsSeparator.isEmpty())
	{
		const qsizetype dotPos = numeric.indexOf('.');
		const qsizetype wholeLen = (dotPos == -1) ? numeric.size() : dotPos;
		for (qsizetype pos = wholeLen - 3; pos > 0; pos -= 3)
			numeric.insert(pos, format.thousandsSeparator);
	}

	QString result;
	if (chosen->threshold == 0ULL)
	{
		result = QStringLiteral("%1 B").arg(numeric);
	}
	else
	{
		result = QStringLiteral("%1 %2").arg(numeric, QString::fromLatin1(chosen->label));
	}

	return result;
}

QString fileSizeToShortString(uint64_t size, int decimalPlaces)
{
	return fileSizeToString(size, { .significantPlaces = 0, .decimalPlaces = decimalPlaces }).remove(' ').remove(QStringLiteral("iB"));
}

QString secondsToTimeIntervalString(uint32_t secondsTotal)
{
	const auto hours = secondsTotal / 3600;
	const auto minutes = (secondsTotal - (hours * 3600)) / 60;
	const auto seconds = secondsTotal % 60;

	QString result;
	if (hours > 0)
		result = QString::number(hours) % ' ' % QObject::tr("hours");

	if (minutes > 0)
	{
		if (hours > 0)
			result += ' ';
		result += QString::number(minutes) % ' ' % QObject::tr("minutes");
	}

	if (minutes > 0 || hours > 0)
		result += ' ';

	result += QString::number(seconds) % ' ' % QObject::tr("seconds");

	return result;
}

QString millisecondsToClockString(int64_t ms)
{
	const int64_t secondsTotal = ms / 1000;
	const int64_t hours = secondsTotal / 3600;
	const int64_t minutes = secondsTotal / 60 % 60;
	const QString seconds = QString::number(secondsTotal % 60).rightJustified(2, '0');
	return hours > 0 ? QStringLiteral("%1:%2:%3").arg(hours).arg(minutes, 2, 10, QChar('0')).arg(seconds) : QStringLiteral("%1:%2").arg(minutes).arg(seconds);
}

QString wrappableOnlyAtSeparators(const QString& text, QStringView separator)
{
	QStringList items = text.split(separator.toString());
	for (QString& item : items)
		item.replace(u' ', QChar::Nbsp);
	return items.join(separator);
}
