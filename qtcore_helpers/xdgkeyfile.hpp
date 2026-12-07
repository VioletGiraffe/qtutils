#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QFile>
#include <QHash>
#include <QString>
#include <QStringBuilder>
#include <QStringList>
#include <QStringView>
RESTORE_COMPILER_WARNINGS

#include <map>
#include <optional>

// The key files of freedesktop.org's Desktop Entry Specification: desktop entries, mimeapps.list, thumbnailer entries
namespace XdgKeyFile {

using Group = QHash<QString, QString>; // Key -> raw value

// Group name -> its keys. Empty when the file cannot be read.
[[nodiscard]] inline std::map<QString, Group> read(const QString& path)
{
	QFile file{ path };
	if (!file.open(QIODevice::ReadOnly))
		return {};

	std::map<QString, Group> groups;
	Group* group = nullptr; // Null before the first group header: keys there belong to no group
	for (const QString& line : QString::fromUtf8(file.readAll()).split('\n'))
	{
		const QStringView trimmed = QStringView{ line }.trimmed();
		if (trimmed.isEmpty() || trimmed.startsWith('#'))
			continue;

		if (trimmed.startsWith('[') && trimmed.endsWith(']'))
			group = &groups[trimmed.sliced(1, trimmed.size() - 2).toString()];
		else if (const qsizetype equals = trimmed.indexOf('='); group && equals > 0)
			group->insert(trimmed.first(equals).trimmed().toString(), trimmed.sliced(equals + 1).trimmed().toString());
	}

	return groups;
}

namespace detail {

[[nodiscard]] inline std::optional<QChar> unescapedChar(const QChar escaped)
{
	switch (escaped.unicode())
	{
	case 's': return QChar{ ' ' };
	case 'n': return QChar{ '\n' };
	case 't': return QChar{ '\t' };
	case 'r': return QChar{ '\r' };
	case '\\': return QChar{ '\\' };
	case ';': return QChar{ ';' }; // Only meaningful in a list
	default: return std::nullopt;
	}
}

}

// An unknown escape is kept as written
[[nodiscard]] inline QString unescapedString(const QStringView raw)
{
	QString value;
	value.reserve(raw.size());
	for (qsizetype i = 0; i < raw.size(); ++i)
	{
		if (raw[i] == '\\' && i + 1 < raw.size())
		{
			if (const std::optional<QChar> c = detail::unescapedChar(raw[i + 1]))
			{
				value += *c;
				++i;
				continue;
			}
		}

		value += raw[i];
	}

	return value;
}

// A list value's entries, split at the semicolons that are not escaped. Empty entries are dropped.
[[nodiscard]] inline QStringList unescapedList(const QStringView raw)
{
	QStringList values;
	qsizetype start = 0;
	for (qsizetype i = 0; i <= raw.size(); ++i)
	{
		if (i + 1 < raw.size() && raw[i] == '\\')
		{
			++i; // The escaped character is no separator
			continue;
		}

		if (i == raw.size() || raw[i] == ';')
		{
			if (i > start)
				values.push_back(unescapedString(raw.sliced(start, i - start)));
			start = i + 1;
		}
	}

	return values;
}

// Unescaped: the value for localeName (as QLocale::name() gives it), else for its language, else the unlocalized one
[[nodiscard]] inline QString localizedValue(const Group& group, const QString& key, const QString& localeName)
{
	const QString language = localeName.section('_', 0, 0);
	for (const QString& localizedKey : { QString{ key % '[' % localeName % ']' }, QString{ key % '[' % language % ']' } })
	{
		if (const auto value = group.constFind(localizedKey); value != group.cend())
			return unescapedString(*value);
	}

	return unescapedString(group.value(key));
}

}
