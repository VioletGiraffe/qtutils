#include "ctextmatcher.h"


DISABLE_COMPILER_WARNINGS
#include <QRegularExpression>
#include <QStringView>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <variant>

// The first match at 'from' or later, ignoring case; negative when there is none. 'needle' must not be empty.
// For a needle with characters outside the BMP: ignoring case, QString::indexOf() never finds those in a long text (Qt 6.12).
static qsizetype indexOfIgnoringCase(QStringView text, QStringView needle, qsizetype from)
{
	const QChar firstFolded = needle.front().toCaseFolded(); // The two cases of a character outside the BMP have the same high surrogate
	for (; from + needle.size() <= text.size(); ++from)
	{
		if (text[from].toCaseFolded() == firstFolded && text.sliced(from, needle.size()).compare(needle, Qt::CaseInsensitive) == 0)
			return from;
	}
	return -1;
}

CTextMatcher::CTextMatcher(MatchCounting::Pattern pattern, QTextDocument::FindFlags flags, WordChars wordChars) :
	_pattern{ std::move(pattern) },
	_caseSensitivity{ flags.testFlag(QTextDocument::FindCaseSensitively) ? Qt::CaseSensitive : Qt::CaseInsensitive },
	_wholeWords{ flags.testFlag(QTextDocument::FindWholeWords) },
	_wordChars{ wordChars }
{
	if (const QRegularExpression* const regex = std::get_if<QRegularExpression>(&_pattern))
	{
		if (regex->isValid() && !regex->pattern().isEmpty())
			_pattern = withCaseSensitivity(*regex, flags);
		else
			_pattern = QString{};
	}
}

std::optional<qsizetype> CTextMatcher::literalLength() const
{
	const QString* const literal = std::get_if<QString>(&_pattern);
	return literal ? std::optional{ literal->size() } : std::nullopt;
}

qsizetype CTextMatcher::forEachMatch(const QString& text, qsizetype from, qsizetype end, const OnMatch& onMatch, const ShouldStop& shouldStop) const
{
	if (const QRegularExpression* const regex = std::get_if<QRegularExpression>(&_pattern))
	{
		for (auto it = regex->globalMatch(text, from); it.hasNext(); )
		{
			const QRegularExpressionMatch match = it.next();
			if (match.capturedStart() >= end)
				break;

			if (isAcceptable(text, match.capturedStart(), match.capturedLength()))
				onMatch(match.capturedStart(), match.capturedLength());

			// A global match started at the end of this one picks up where the iterator is
			from = match.capturedEnd();
			if (shouldStop && shouldStop(from))
				return from;
		}

		return std::max(from, end);
	}

	const qsizetype length = std::get<QString>(_pattern).size();
	for (qsizetype position = indexOfLiteral(text, from, end); position >= 0; position = indexOfLiteral(text, from, end))
	{
		const bool acceptable = isAcceptable(text, position, length);
		if (acceptable)
			onMatch(position, length);

		from = position + (acceptable ? length : 1);
		if (shouldStop && shouldStop(from))
			return from;
	}

	return std::max(from, end);
}

std::pair<qsizetype, qsizetype> CTextMatcher::firstMatch(const QString& text, qsizetype from, qsizetype end) const
{
	std::pair<qsizetype, qsizetype> found{ -1, 0 };
	forEachMatch(text, from, end, [&found](qsizetype position, qsizetype length) { found = { position, length }; }, [&found](qsizetype /*nextFrom*/) { return found.first >= 0; });
	return found;
}

std::pair<qsizetype, qsizetype> CTextMatcher::lastMatch(const QString& text, qsizetype from, qsizetype end) const
{
	const QString* const literal = std::get_if<QString>(&_pattern);
	if (!literal)
	{
		// QRegularExpression cannot search backward
		std::pair<qsizetype, qsizetype> found{ -1, 0 };
		forEachMatch(text, 0, end, [&found, from](qsizetype position, qsizetype length) {
			if (position >= from)
				found = { position, length };
		});
		return found;
	}

	if (literal->isEmpty())
		return { -1, 0 };

	while (end > from)
	{
		const qsizetype position = QStringView{ text }.sliced(from).lastIndexOf(*literal, end - 1 - from, _caseSensitivity);
		if (position < 0)
			break;

		if (isAcceptable(text, from + position, literal->size()))
			return { from + position, literal->size() };

		end = from + position;
	}

	return { -1, 0 };
}

qsizetype CTextMatcher::indexOfLiteral(const QString& text, qsizetype from, qsizetype end) const
{
	const QString& literal = std::get<QString>(_pattern);
	if (literal.isEmpty())
		return -1;

	const QStringView searched = QStringView{ text }.first(std::min(text.size(), end + literal.size() - 1)); // A match starting before 'end' may end past it
	const bool findableByQt = _caseSensitivity == Qt::CaseSensitive || std::ranges::none_of(literal, [](QChar ch) { return ch.isSurrogate(); });
	return findableByQt ? searched.indexOf(literal, from, _caseSensitivity) : indexOfIgnoringCase(searched, literal, from);
}

// True for a match that is not empty and, for a search for whole words, has nothing word-like on either side
bool CTextMatcher::isAcceptable(const QString& text, qsizetype position, qsizetype length) const
{
	if (length == 0)
		return false;

	return !_wholeWords
		|| ((position == 0 || !isWordChar(text[position - 1])) && (position + length >= text.size() || !isWordChar(text[position + length])));
}

bool CTextMatcher::isWordChar(QChar ch) const
{
	return ch.isLetterOrNumber() && (_wordChars == WordChars::Unicode || ch.unicode() < 0x80);
}
