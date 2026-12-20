#include "markdownwriter.h"

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QDebug>
#include <QFont>
#include <QFontDatabase>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextFrame>
#include <QTextList>
#include <QTextTable>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <vector>

namespace {

[[nodiscard]] bool isOrderedList(const QTextListFormat::Style style)
{
	return style <= QTextListFormat::ListDecimal && style >= QTextListFormat::ListUpperRoman;
}

[[nodiscard]] qsizetype longestBacktickRun(QStringView text)
{
	qsizetype longest = 0, current = 0;
	for (const QChar c : text)
	{
		current = c == u'`' ? current + 1 : 0;
		longest = std::max(longest, current);
	}
	return longest;
}

// Empty for a URL no Markdown link destination can hold
[[nodiscard]] std::optional<QString> linkDestination(const QString& url)
{
	if (std::any_of(url.cbegin(), url.cend(), [](const QChar c) { return c == u'<' || c == u'>' || c == u'\n' || c == u'\r'; }))
		return {};

	if (std::any_of(url.cbegin(), url.cend(), [](const QChar c) { return c.isSpace() || c == u'(' || c == u')'; }))
		return QChar{ u'<' } + url + u'>';

	return url;
}

// previous: the character written before the text, for the intraword rule of '_'
// inLinkText: ']' would end the link text
[[nodiscard]] QString escapedText(QStringView text, QChar previous, bool inLinkText)
{
	QString escaped;
	escaped.reserve(text.size());
	for (qsizetype i = 0; i < text.size(); ++i)
	{
		const QChar c = text[i];
		const QChar next = i + 1 < text.size() ? text[i + 1] : QChar{};
		bool escape = false;
		switch (c.unicode())
		{
		case u'\\':
		case u'`':
		case u'*':
		case u'[':
		case u'~':
			escape = true;
			break;
		case u']':
			escape = inLinkText;
			break;
		case u'_': // GFM never takes an underscore inside a word for emphasis
			escape = !previous.isLetterOrNumber() || !next.isLetterOrNumber();
			break;
		case u'<': // An HTML tag or an autolink
			escape = next.isLetter() || next == u'/' || next == u'!' || next == u'?';
			break;
		case u'&': // An entity
			escape = next == u'#' || next.isLetter();
			break;
		default:
			break;
		}

		if (escape)
			escaped += u'\\';
		escaped += c;
		previous = c;
	}
	return escaped;
}

// Where a backslash keeps a paragraph line from starting a heading, a list item, a quote, a rule or a setext underline; -1 for nowhere
[[nodiscard]] qsizetype lineStartEscapePosition(QStringView line)
{
	if (line.isEmpty())
		return -1;

	const QChar first = line.front();
	const bool spaceAfterFirst = line.size() == 1 || line[1].isSpace();
	if ((first == u'#' || first == u'-' || first == u'+') && spaceAfterFirst)
		return 0;
	if (first == u'>')
		return 0;
	if ((first == u'-' || first == u'=') && std::all_of(line.cbegin(), line.cend(), [first](const QChar c) { return c == first || c.isSpace(); }))
		return 0;

	qsizetype digits = 0;
	while (digits < line.size() && digits < 9 && line[digits] >= u'0' && line[digits] <= u'9')
		++digits;
	if (digits > 0 && digits < line.size() && (line[digits] == u'.' || line[digits] == u')') && (digits + 1 == line.size() || line[digits + 1].isSpace()))
		return digits;

	return -1;
}

[[nodiscard]] bool isCodeFormat(const QTextCharFormat& format, const QString& fixedFontFamily)
{
	if (format.fontFixedPitch())
		return true;

	// Qt's HTML import marks <code>, <tt>, <kbd>, <samp> and <pre> only with the system's fixed-pitch family
	const QStringList families = format.fontFamilies().toStringList();
	return std::any_of(families.cbegin(), families.cend(), [&](const QString& family) { return family == fixedFontFamily || family == u"monospace"; });
}

// A closing sequence of '#' would be dropped from the heading's text
void escapeClosingHashes(QString& headingText)
{
	qsizetype start = headingText.size();
	while (start > 0 && headingText[start - 1] == u'#')
		--start;
	if (start < headingText.size() && (start == 0 || headingText[start - 1] == u' '))
		headingText.insert(start, u'\\');
}

struct InlineFormat
{
	bool bold = false;
	bool italic = false;
	bool strikeOut = false;

	bool operator==(const InlineFormat&) const = default;
};

// Writes the text of one block
class InlineWriter
{
public:
	enum class Context { Paragraph, Heading, TableCell, TableHeaderCell };

	// linePrefix: starts each line after a line break, such as a list item's indentation
	InlineWriter(Context context, QString linePrefix, const QString& fixedFontFamily) :
		_context{ context }, _linePrefix{ std::move(linePrefix) }, _fixedFontFamily{ fixedFontFamily }
	{}

	// Empty when the block holds what Markdown cannot express in this context
	[[nodiscard]] std::optional<QString> write(const QTextBlock& block);

private:
	enum class Marker { StrikeOut, Bold, Italic };

	[[nodiscard]] InlineFormat inlineFormat(const QTextCharFormat& format) const;
	// Spaces at the edges of a formatted run go outside its markers: "** x**" is not bold
	void changeFormat(const InlineFormat& wanted);
	[[nodiscard]] bool flushCode();
	[[nodiscard]] bool appendText(QStringView text, const InlineFormat& format);
	void appendEscaped(QStringView text);
	[[nodiscard]] bool appendImage(const QTextImageFormat& format);
	[[nodiscard]] bool closeLink();

	const Context _context;
	const QString _linePrefix;
	const QString& _fixedFontFamily;
	QString _out;
	std::vector<Marker> _openMarkers; // In the order they were opened
	QString _pendingCode; // Adjacent code fragments make one code span
	InlineFormat _pendingCodeFormat;
	QString _href; // Of the link being written; empty outside links
	bool _atLineStart = true;
};

std::optional<QString> InlineWriter::write(const QTextBlock& block)
{
	for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it)
	{
		const QTextFragment fragment = it.fragment();
		const QTextCharFormat format = fragment.charFormat();

		if (const QString href = format.isAnchor() ? format.anchorHref() : QString{}; href != _href)
		{
			if (!_href.isEmpty() && !closeLink())
				return {};

			if (!href.isEmpty())
			{
				if (!flushCode())
					return {};
				changeFormat({});
				_out += u'[';
				_atLineStart = false;
			}
			_href = href;
		}

		if (format.isImageFormat())
		{
			if (!flushCode())
				return {};

			changeFormat(inlineFormat(format));
			for (qsizetype i = 0; i < fragment.length(); ++i)
			{
				if (!appendImage(format.toImageFormat()))
					return {};
			}
			continue;
		}

		if (isCodeFormat(format, _fixedFontFamily))
		{
			const InlineFormat codeFormat = inlineFormat(format);
			if (codeFormat != _pendingCodeFormat && !flushCode())
				return {};

			_pendingCodeFormat = codeFormat;
			_pendingCode += fragment.text();
			continue;
		}

		if (!flushCode() || !appendText(fragment.text(), inlineFormat(format)))
			return {};
	}

	if (!flushCode() || (!_href.isEmpty() && !closeLink()))
		return {};

	changeFormat({});
	const auto chopTrailingSpaces = [](QString& text) {
		while (text.endsWith(u' '))
			text.chop(1);
	};
	chopTrailingSpaces(_out);

	// Markdown reads the backslash of a line break at the end of a block literally
	QString lineBreak = QStringLiteral("\\\n") + _linePrefix;
	chopTrailingSpaces(lineBreak);
	while (_out.endsWith(lineBreak))
	{
		_out.chop(lineBreak.size());
		chopTrailingSpaces(_out);
	}

	return _out;
}

InlineFormat InlineWriter::inlineFormat(const QTextCharFormat& format) const
{
	// Headings and table headers are bold already
	const bool boldShown = _context != Context::Heading && _context != Context::TableHeaderCell;
	return { boldShown && format.fontWeight() > QFont::Medium, format.fontItalic(), format.fontStrikeOut() };
}

void InlineWriter::changeFormat(const InlineFormat& wanted)
{
	const auto isWanted = [&wanted](const Marker marker) {
		switch (marker)
		{
		case Marker::StrikeOut: return wanted.strikeOut;
		case Marker::Bold: return wanted.bold;
		case Marker::Italic: return wanted.italic;
		}
		return false;
	};
	const auto markerText = [](const Marker marker) {
		switch (marker)
		{
		case Marker::StrikeOut: return QStringView{ u"~~" };
		case Marker::Bold: return QStringView{ u"**" };
		case Marker::Italic: return QStringView{ u"*" };
		}
		return QStringView{};
	};

	// Markers close in the reverse order of opening: closing one also closes those opened after it
	const auto firstUnwanted = std::find_if(_openMarkers.begin(), _openMarkers.end(), [&](const Marker marker) { return !isWanted(marker); });
	if (firstUnwanted != _openMarkers.end())
	{
		qsizetype trailingSpaces = 0;
		while (trailingSpaces < _out.size() && _out[_out.size() - 1 - trailingSpaces] == u' ')
			++trailingSpaces;
		const QString spaces = _out.right(trailingSpaces);
		_out.chop(trailingSpaces);

		for (auto it = _openMarkers.end(); it != firstUnwanted;)
			_out += markerText(*--it);
		_openMarkers.erase(firstUnwanted, _openMarkers.end());
		_out += spaces;
	}

	for (const Marker marker : { Marker::StrikeOut, Marker::Bold, Marker::Italic })
	{
		if (isWanted(marker) && std::find(_openMarkers.cbegin(), _openMarkers.cend(), marker) == _openMarkers.cend())
		{
			_out += markerText(marker);
			_openMarkers.push_back(marker);
			_atLineStart = false;
		}
	}
}

bool InlineWriter::flushCode()
{
	if (_pendingCode.isEmpty())
		return true;
	if (_pendingCode.contains(QChar::LineSeparator))
		return false;

	changeFormat(_pendingCodeFormat);

	const QString backticks(longestBacktickRun(_pendingCode) + 1, u'`');
	// A space inside each backtick run is stripped, one on each side
	const bool padded = _pendingCode.startsWith(u'`') || _pendingCode.endsWith(u'`')
		|| (_pendingCode.startsWith(u' ') && _pendingCode.endsWith(u' ') && !_pendingCode.trimmed().isEmpty());
	_out += backticks;
	if (padded)
		_out += u' ';
	_out += _pendingCode;
	if (padded)
		_out += u' ';
	_out += backticks;

	_pendingCode.clear();
	_atLineStart = false;
	return true;
}

bool InlineWriter::appendText(QStringView text, const InlineFormat& format)
{
	const QList<QStringView> lines = text.split(QChar::LineSeparator);
	for (qsizetype i = 0; i < lines.size(); ++i)
	{
		if (i > 0)
		{
			if (_context != Context::Paragraph)
				return false;

			// A line break at the start of the block is dropped; write() drops one at the end
			if (!_out.isEmpty())
			{
				// A marker right after the line break would not close
				changeFormat({});
				while (_out.endsWith(u' '))
					_out.chop(1);
				_out += QStringLiteral("\\\n");
				_out += _linePrefix;
			}
			_atLineStart = true;
		}

		QStringView line = lines[i];
		if (_atLineStart)
		{
			while (!line.isEmpty() && line.front().isSpace())
				line = line.sliced(1);
		}

		const auto firstVisible = std::find_if(line.cbegin(), line.cend(), [](const QChar c) { return !c.isSpace(); });
		const qsizetype leadingSpaces = firstVisible - line.cbegin();
		_out += line.first(leadingSpaces);
		if (leadingSpaces == line.size())
			continue; // Spaces keep the current format

		changeFormat(format);
		appendEscaped(line.sliced(leadingSpaces));
	}
	return true;
}

void InlineWriter::appendEscaped(QStringView text)
{
	const qsizetype start = _out.size();
	_out += escapedText(text, _out.isEmpty() ? QChar{} : _out.back(), !_href.isEmpty());

	// The characters before the position are never escaped, so it is the same in the output
	if (_atLineStart && _context == Context::Paragraph)
	{
		if (const qsizetype position = lineStartEscapePosition(text); position >= 0)
			_out.insert(start + position, u'\\');
	}
	_atLineStart = false;
}

bool InlineWriter::appendImage(const QTextImageFormat& format)
{
	const std::optional<QString> destination = linkDestination(format.name());
	if (!destination)
		return false;

	_out += QStringLiteral("![") + escapedText(format.stringProperty(QTextFormat::ImageAltText), QChar{}, true) + QStringLiteral("](") + *destination + u')';
	_atLineStart = false;
	return true;
}

bool InlineWriter::closeLink()
{
	if (!flushCode())
		return false;

	const std::optional<QString> destination = linkDestination(_href);
	if (!destination)
		return false;

	changeFormat({});
	_out += QStringLiteral("](") + *destination + u')';
	_href.clear();
	return true;
}

// Writes the blocks and tables of a document's root frame
class DocumentWriter
{
public:
	[[nodiscard]] std::optional<QString> write(const QTextDocument& document);

private:
	enum class EntryKind { ListItem, Quote, Other };
	struct Entry {
		QString text;
		EntryKind kind;
		const QTextList* topLevelList = nullptr; // Of a list item: the list it is in or nested under
	};

	[[nodiscard]] bool writeBlock(const QTextBlock& block);
	[[nodiscard]] bool writeTable(const QTextTable& table);
	// Empty when the cell holds what a table cell cannot
	[[nodiscard]] std::optional<QString> cellText(const QTextTableCell& cell, InlineWriter::Context context) const;
	[[nodiscard]] bool isCodeBlockLine(const QTextBlock& block) const;
	void flushCodeBlock();
	void addEntry(QString text, EntryKind kind, const QTextList* topLevelList = nullptr);

	const QString _fixedFontFamily = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
	std::vector<Entry> _entries;
	std::vector<qsizetype> _listContentColumns; // Per list depth: where the text of the latest item starts
	const QTextList* _topLevelList = nullptr; // Of the latest list item
	QStringList _codeLines; // Of the code block being collected
};

std::optional<QString> DocumentWriter::write(const QTextDocument& document)
{
	for (QTextFrame::iterator it = document.rootFrame()->begin(); !it.atEnd(); ++it)
	{
		if (const QTextFrame* frame = it.currentFrame())
		{
			flushCodeBlock();
			const auto* table = qobject_cast<const QTextTable*>(frame);
			if (!table || !writeTable(*table))
				return {};

			_listContentColumns.clear();
			continue;
		}

		if (!writeBlock(it.currentBlock()))
			return {};
	}
	flushCodeBlock();

	QString markdown;
	for (size_t i = 0; i < _entries.size(); ++i)
	{
		if (i > 0)
		{
			const Entry& previous = _entries[i - 1];
			const Entry& current = _entries[i];
			// Items of one list go on consecutive lines; a blank line keeps adjacent lists apart
			if (previous.kind == EntryKind::ListItem && current.kind == EntryKind::ListItem && previous.topLevelList == current.topLevelList)
				markdown += u'\n';
			else if (previous.kind == EntryKind::Quote && current.kind == EntryKind::Quote)
				markdown += QStringLiteral("\n>\n");
			else
				markdown += QStringLiteral("\n\n");
		}
		markdown += _entries[i].text;
	}

	if (!markdown.isEmpty())
		markdown += u'\n';
	return markdown;
}

bool DocumentWriter::writeBlock(const QTextBlock& block)
{
	const QTextBlockFormat format = block.blockFormat();
	const QTextList* list = block.textList();
	const bool quote = format.intProperty(QTextFormat::BlockQuoteLevel) > 0;

	// A nested quote has the same level, but a wider margin
	if (quote && (list || format.indent() > 0 || format.nonBreakableLines() || !qFuzzyCompare(format.leftMargin(), 40.0)))
		return false;

	if (format.nonBreakableLines())
	{
		if (list || format.indent() > 0 || !isCodeBlockLine(block))
			return false;

		_codeLines.push_back(block.text().replace(QChar::LineSeparator, u'\n'));
		return true;
	}
	flushCodeBlock();

	if (format.hasProperty(QTextFormat::BlockTrailingHorizontalRulerWidth))
	{
		addEntry(QStringLiteral("---"), EntryKind::Other);
		_listContentColumns.clear();
		return true;
	}

	if (block.text().trimmed().isEmpty())
		return true;

	const QString quotePrefix = quote ? QStringLiteral("> ") : QString{};
	if (format.headingLevel() > 0)
	{
		if (list || format.indent() > 0)
			return false;

		std::optional<QString> text = InlineWriter{ InlineWriter::Context::Heading, {}, _fixedFontFamily }.write(block);
		if (!text)
			return false;

		escapeClosingHashes(*text);
		addEntry(quotePrefix + QString(format.headingLevel(), u'#') + u' ' + *text, quote ? EntryKind::Quote : EntryKind::Other);
		_listContentColumns.clear();
		return true;
	}

	if (list)
	{
		const int depth = list->format().indent();
		if (depth < 1 || static_cast<size_t>(depth) > _listContentColumns.size() + 1)
			return false; // A nested list without an item to nest under

		const qsizetype indentation = depth == 1 ? 0 : _listContentColumns[static_cast<size_t>(depth) - 2];
		const QString marker = isOrderedList(list->format().style()) ? QString::number(list->format().start() + list->itemNumber(block)) + u'.' : QStringLiteral("-");
		const qsizetype contentColumn = indentation + marker.size() + 1;
		_listContentColumns.resize(static_cast<size_t>(depth));
		_listContentColumns.back() = contentColumn;
		if (depth == 1)
			_topLevelList = list;

		const std::optional<QString> text = InlineWriter{ InlineWriter::Context::Paragraph, QString(contentColumn, u' '), _fixedFontFamily }.write(block);
		if (!text)
			return false;

		addEntry(QString(indentation, u' ') + marker + u' ' + *text, EntryKind::ListItem, _topLevelList);
		return true;
	}

	if (format.indent() > 0)
	{
		// A paragraph after the first in a list item
		const auto depth = static_cast<size_t>(format.indent());
		if (depth > _listContentColumns.size())
			return false;

		const QString indentation(_listContentColumns[depth - 1], u' ');
		_listContentColumns.resize(depth);
		const std::optional<QString> text = InlineWriter{ InlineWriter::Context::Paragraph, indentation, _fixedFontFamily }.write(block);
		if (!text)
			return false;

		addEntry(indentation + *text, EntryKind::Other);
		return true;
	}

	_listContentColumns.clear();
	const std::optional<QString> text = InlineWriter{ InlineWriter::Context::Paragraph, quotePrefix, _fixedFontFamily }.write(block);
	if (!text)
		return false;

	addEntry(quotePrefix + *text, quote ? EntryKind::Quote : EntryKind::Other);
	return true;
}

bool DocumentWriter::writeTable(const QTextTable& table)
{
	QStringList lines;
	for (int row = 0; row < table.rows(); ++row)
	{
		QStringList cells;
		for (int column = 0; column < table.columns(); ++column)
		{
			const QTextTableCell cell = table.cellAt(row, column);
			if (cell.rowSpan() != 1 || cell.columnSpan() != 1)
				return false;

			// GFM takes the first row for the header
			const std::optional<QString> text = cellText(cell, row == 0 ? InlineWriter::Context::TableHeaderCell : InlineWriter::Context::TableCell);
			if (!text)
				return false;

			cells.push_back(*text);
		}

		lines.push_back(QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |"));
		if (row == 0)
			lines.push_back(QChar{ u'|' } + QStringLiteral(" --- |").repeated(table.columns()));
	}

	if (!lines.isEmpty())
		addEntry(lines.join(u'\n'), EntryKind::Other);
	return true;
}

std::optional<QString> DocumentWriter::cellText(const QTextTableCell& cell, const InlineWriter::Context context) const
{
	std::optional<QString> text;
	for (QTextFrame::iterator it = cell.begin(); !it.atEnd(); ++it)
	{
		if (it.currentFrame())
			return {};

		const QTextBlock block = it.currentBlock();
		if (block.text().trimmed().isEmpty())
			continue;

		const QTextBlockFormat format = block.blockFormat();
		if (text || block.textList() || format.nonBreakableLines() || format.headingLevel() > 0 || format.intProperty(QTextFormat::BlockQuoteLevel) > 0)
			return {};

		text = InlineWriter{ context, {}, _fixedFontFamily }.write(block);
		if (!text)
			return {};

		// GFM splits the row at every unescaped pipe, inside code spans too
		text->replace(u'|', QStringLiteral("\\|"));
	}
	return text.value_or(QString{});
}

bool DocumentWriter::isCodeBlockLine(const QTextBlock& block) const
{
	for (QTextBlock::iterator it = block.begin(); !it.atEnd(); ++it)
	{
		const QTextFragment fragment = it.fragment();
		const QTextCharFormat format = fragment.charFormat();
		if (format.isImageFormat() || format.isAnchor() || (!isCodeFormat(format, _fixedFontFamily) && !fragment.text().trimmed().isEmpty()))
			return false;
	}
	return true;
}

void DocumentWriter::flushCodeBlock()
{
	while (!_codeLines.isEmpty() && _codeLines.back().isEmpty())
		_codeLines.removeLast();
	if (_codeLines.isEmpty())
		return;

	const QString code = _codeLines.join(u'\n');
	const QString fence(std::max<qsizetype>(3, longestBacktickRun(code) + 1), u'`');
	addEntry(fence + u'\n' + code + u'\n' + fence, EntryKind::Other);
	_codeLines.clear();
	_listContentColumns.clear();
}

void DocumentWriter::addEntry(QString text, const EntryKind kind, const QTextList* topLevelList)
{
	_entries.push_back({ std::move(text), kind, topLevelList });
}

// One line of a block's text, with the block's structure
struct ContentLine
{
	QString text;
	int headingLevel = 0;
	int listDepth = 0; // Of a list item's list, or of the item a continuation paragraph belongs to
	bool listItem = false;
	bool orderedList = false;
	bool quote = false;
	bool code = false;
	bool rule = false;
	int tableRow = -1;
	int tableColumn = -1;

	bool operator==(const ContentLine&) const = default;
};

// Qt's Markdown import starts a block at a line break, where its HTML import keeps a line separator in the block
[[nodiscard]] std::vector<ContentLine> contentLines(const QTextDocument& document)
{
	std::vector<ContentLine> lines;
	for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
	{
		const QTextBlockFormat format = block.blockFormat();
		ContentLine line;
		line.headingLevel = format.headingLevel();
		line.quote = format.intProperty(QTextFormat::BlockQuoteLevel) > 0;
		line.code = format.nonBreakableLines();
		line.rule = format.hasProperty(QTextFormat::BlockTrailingHorizontalRulerWidth);
		if (const QTextList* list = block.textList())
		{
			line.listItem = true;
			line.listDepth = list->format().indent();
			line.orderedList = isOrderedList(list->format().style());
		}
		else
			line.listDepth = format.indent();

		if (const QTextTable* table = QTextCursor{ block }.currentTable())
		{
			const QTextTableCell cell = table->cellAt(block.position());
			line.tableRow = cell.row();
			line.tableColumn = cell.column();
		}

		if (line.rule)
		{
			lines.push_back(line);
			continue;
		}

		const QString blockText = block.text();
		for (const QStringView part : QStringView{ blockText }.split(QChar::LineSeparator))
		{
			line.text = line.code ? part.toString() : part.toString().simplified();
			if (line.text.trimmed().isEmpty())
				continue;

			// md4c keeps the backslash of an escaped pipe inside a code span, where GFM drops it
			if (line.tableRow >= 0)
				line.text.replace(QStringLiteral("\\|"), QStringLiteral("|"));

			// Qt's Markdown import inserts an image for each piece of an image's alt text
			const auto repeatedImage = std::unique(line.text.begin(), line.text.end(), [](const QChar a, const QChar b) {
				return a == QChar::ObjectReplacementCharacter && b == QChar::ObjectReplacementCharacter;
			});
			line.text.truncate(repeatedImage - line.text.begin());

			lines.push_back(line);
		}
	}
	return lines;
}

} // namespace

QString htmlToMarkdown(const QString& html)
{
	QTextDocument document;
	document.setHtml(html);
	if (const std::optional<QString> markdown = textDocumentToMarkdown(document))
	{
		if (markdownReproducesDocument(*markdown, document))
			return *markdown;
		qInfo() << "htmlToMarkdown: the Markdown does not parse back to the document, QTextDocument::toMarkdown() used instead";
	}
	else
		qInfo() << "htmlToMarkdown: content outside the supported subset, QTextDocument::toMarkdown() used instead";

	return document.toMarkdown(QTextDocument::MarkdownDialectGitHub);
}

std::optional<QString> textDocumentToMarkdown(const QTextDocument& document)
{
	return DocumentWriter{}.write(document);
}

bool markdownReproducesDocument(const QString& markdown, const QTextDocument& document)
{
	QTextDocument parsed;
	parsed.setMarkdown(markdown, QTextDocument::MarkdownDialectGitHub);
	return contentLines(parsed) == contentLines(document);
}
