// SPDX-License-Identifier: GPL-2.0-or-later
// SPDX-FileCopyrightText: 2024 Louis Schul <schul9louis@gmail.com>

// KleverNotes includes
#include "editorHighlighterPrivate.hpp"
#include "logic/editor/editorHandler.hpp"
#include "logic/editor/editorTextManipulation.hpp"

// Qt include.
#include <QApplication>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>

using namespace Qt::Literals::StringLiterals;

static const int USERDEFINEDINT = static_cast<int>(MD::ItemType::UserDefined);

namespace MdEditor
{
// EditorHighlighter
EditorHighlighter::EditorHighlighter(EditorHandler *editor)
    : d(new EditorHighlighterPrivate(editor))
{
}

EditorHighlighter::~EditorHighlighter()
{
}

void EditorHighlighter::setFont(const QFont &f)
{
    d->font = f;
}

void EditorHighlighter::clearHighlighting()
{
    d->clearFormats();
}

void EditorHighlighter::setColors(const Colors &colors)
{
    d->colors = colors;
}

void EditorHighlighter::cacheAndHighlight(QSharedPointer<MD::Document> doc, const bool highlight)
{
    restoreLink();
    m_highlightEnabled = highlight;
    d->clearFormats();

    d->doc = doc;

    MD::PosCache::initialize(d->doc);
    showDelimAroundCursor();
}

void EditorHighlighter::addExtendedSyntax(const long long int opts, const QStringList &info)
{
    d->modifications[opts] = info;
}

void EditorHighlighter::changeAdaptiveTagSize(const bool adaptive)
{
    d->adaptiveTagSize = adaptive;
}

void EditorHighlighter::changeTagScale(const int tagSizeScale)
{
    if (tagSizeScale < 1 || 100 < tagSizeScale) {
        return;
    }
    d->tagSizeScale = tagSizeScale;
}

void EditorHighlighter::addBlockDelims(QList<posCacheUtils::DelimsInfo> &delims,
                                       const QTextBlock &block,
                                       const MD::WithPosition &pos,
                                       const MD::WithPosition &selectStartPos,
                                       const MD::WithPosition &selectEndPos)
{
    const auto blockLen = editorTextManipulation::rstrip(block.text()).length();
    const auto blockEnd = 1 < blockLen ? blockLen - 1 : blockLen;
    if (blockEnd) {
        const auto line = block.blockNumber();
        Items blockItems = findFirstInCache({blockEnd, line, blockEnd, line});

        if (!blockItems.isEmpty()) {
            posCacheUtils::addDelimsFromItems(delims, blockItems, pos, selectStartPos, selectEndPos);
        }
    }
}

QList<posCacheUtils::DelimsInfo> EditorHighlighter::getDelimsFromCursor()
{
    QList<posCacheUtils::DelimsInfo> delims;

    const auto selectionStart = d->editor->selectionStart();
    const auto selectionEnd = d->editor->selectionEnd();
    auto cursor = d->editor->textCursor();
    if (cursor.position() != selectionStart) {
        cursor.setPosition(selectionStart);
    }

    auto block = cursor.block();
    const auto startingBlock = block;
    if (!block.contains(selectionEnd)) {
        block = block.next();
        while (block.isValid() && !block.contains(selectionEnd)) {
            const auto blockLen = editorTextManipulation::rstrip(block.text()).length();
            const auto blockEnd = 1 < blockLen ? blockLen - 1 : blockLen;
            const MD::WithPosition blockPos(blockEnd, block.blockNumber(), blockEnd, block.blockNumber());
            addBlockDelims(delims, block, blockPos);

            block = block.next();
        }
    }

    const int startLine = startingBlock.blockNumber();
    const int inBlockStart = selectionStart - startingBlock.position();
    const MD::WithPosition startPos(inBlockStart, startLine, inBlockStart, startLine);

    const int endLine = block.blockNumber();
    const int inBlockEnd = selectionEnd - block.position();
    const MD::WithPosition endPos(inBlockEnd, endLine, inBlockEnd, endLine);

    addBlockDelims(delims, startingBlock, startPos, startPos, endPos);
    addBlockDelims(delims, block, endPos, startPos, endPos);

    return delims;
}

void EditorHighlighter::revertDelimsStyle(const QList<posCacheUtils::DelimsInfo> &delims)
{
    for (const auto &delimInfo : delims) {
        d->revertFormats(delimInfo);
    }
}

QList<posCacheUtils::DelimsInfo> EditorHighlighter::showDelimAroundCursor(const bool clearCache)
{
    if (clearCache) {
        d->cachedFormats.clear();
    } else {
        d->restoreCachedFormats();
    }

    const auto delims = getDelimsFromCursor();
    if (m_highlightEnabled) {
        revertDelimsStyle(delims);
        d->applyFormats();

        Q_EMIT d->editor->repaintTextArea();
    }

    return delims;
}

MD::ListItem *EditorHighlighter::searchListItem(const int line, const int pos)
{
    const Items blockItems = findFirstInCache({pos, line, pos, line});

    for (int i = blockItems.size() - 1; -1 != i; --i) {
        const auto item = blockItems.at(i);
        if (item->type() == MD::ItemType::ListItem) {
            return static_cast<MD::ListItem *>(item);
        }
    }

    return nullptr;
}

namespace /* anonymous */
{

bool operator!=(const MD::WithPosition &p1, const MD::WithPosition &p2)
{
    return (p1.startLine() != p2.startLine() || p1.startColumn() != p2.startColumn() || p1.endLine() != p2.endLine() || p1.endColumn() != p2.endColumn());
}

} /* namespace anonymous */

void EditorHighlighter::underlineLink(MD::Link *link)
{
    const MD::WithPosition pos = {link->startColumn(), link->startLine(), link->endColumn(), link->endLine()};

    if (pos != d->m_underlinedLink) {
        restoreLink();

        for (auto i = pos.startLine(); i <= pos.endLine(); ++i) {
            if (!d->ensureBlockFormat(i)) {
                return;
            }
        }

        QApplication::setOverrideCursor(Qt::PointingHandCursor);

        d->m_underlinedLink = pos;

        for (auto i = pos.startLine(); i <= pos.endLine(); ++i) {
            const auto block = d->editor->document()->findBlockByNumber(i);

            const int start = (i == pos.startLine() ? pos.startColumn() : 0);
            const int length = (i == pos.startLine() ? (i == pos.endLine() ? pos.endColumn() - pos.startColumn() + 1 : block.length() - 1 - pos.startColumn())
                                                     : (i == pos.endLine() ? pos.endColumn() + 1 : block.length() - 1));

            QList<QTextCharFormat> formats;

            auto cursor = QTextCursor(block);
            qsizetype localPos = 0;

            while (cursor.position() < block.position() + block.length() - 1) {
                auto fmt = cursor.charFormat();

                if (localPos >= start && localPos < start + length) {
                    fmt.setFontUnderline(true);
                }

                formats.append(fmt);

                ++localPos;
                cursor.movePosition(QTextCursor::NextCharacter);
            }

            auto &format = d->formats[i];
            if (!d->underlinedLinks.contains(i)) {
                d->underlinedLinks.insert(i, format);
            }

            format.formats = formats;
        }

        d->applyFormats();

        Q_EMIT d->editor->repaintTextArea();
    }
}

void EditorHighlighter::restoreLink()
{
    if (!d->m_underlinedLink.isNullPositions()) {
        for (auto i = d->m_underlinedLink.startLine(); i <= d->m_underlinedLink.endLine(); ++i) {
            const auto previousFormat = d->underlinedLinks.constFind(i);
            if (previousFormat != d->underlinedLinks.cend()) {
                d->formats[i] = previousFormat.value();
            }
        }

        d->m_underlinedLink = {};
        d->applyFormats();

        QApplication::restoreOverrideCursor();

        Q_EMIT d->editor->repaintTextArea();
    }
}

void EditorHighlighter::onItemWithOpts(MD::ItemWithOpts *i)
{
    if (m_highlightEnabled) {
        QTextCharFormat special;
        special.setForeground(d->colors.specialColor);
        special.setFont(d->styleFont(d->additionalStyle, true));

        for (const auto &s : i->openStyles())
            d->setFormat(special, s);

        for (const auto &s : i->closeStyles())
            d->setFormat(special, s);
    }
}

void EditorHighlighter::onText(MD::Text *t)
{
    if (m_highlightEnabled) {
        QTextCharFormat format = d->makeFormat(t->opts());
        d->setFormat(format, t->startLine(), t->startColumn(), t->endLine(), t->endColumn());
    }
    onItemWithOpts(t);

    MD::PosCache::onText(t);
}

void EditorHighlighter::onMath(MD::Math *m)
{
    if (m_highlightEnabled) {
        QTextCharFormat format;
        format.setForeground(d->colors.mathColor);
        format.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(format, m->startLine(), m->startColumn(), m->endLine(), m->endColumn());

        QTextCharFormat special;
        special.setForeground(d->colors.specialColor);
        special.setFont(d->styleFont(d->additionalStyle, true));

        if (m->startDelim().startColumn() != -1)
            d->setFormat(special, m->startDelim());

        if (m->endDelim().startColumn() != -1)
            d->setFormat(special, m->endDelim());

        if (m->syntaxPos().startColumn() != -1)
            d->setFormat(special, m->syntaxPos());
    }
    onItemWithOpts(m);

    MD::PosCache::onMath(m);
}

void EditorHighlighter::onHeading(MD::Heading *h)
{
    const int inititalHeadingLevel = d->headingLevel;
    const int inititalAdditionalStyle = d->additionalStyle;
    if (m_highlightEnabled) {
        d->headingLevel = h->level();
        d->additionalStyle = d->additionalStyle | MD::BoldText;

        QTextCharFormat baseFormat;
        baseFormat.setForeground(d->colors.titleColor);
        baseFormat.setFont(d->styleFont(MD::BoldText));
        const long long int formatStart = 0 <= h->text()->startColumn() ? h->text()->startColumn() : h->startColumn();
        d->setFormat(baseFormat, h->startLine(), formatStart, h->endLine(), h->endColumn());
    }

    MD::PosCache::onHeading(h);

    d->additionalStyle = inititalAdditionalStyle;

    if (m_highlightEnabled) {
        QTextCharFormat special;
        special.setForeground(d->colors.specialColor);
        special.setFont(d->styleFont(MD::TextWithoutFormat, true));

        if (!h->delims().empty()) {
            for (const auto &delim : h->delims())
                d->setFormat(special, delim);
        }

        if (h->labelPos().startColumn() != -1) {
            d->setFormat(special, h->labelPos());
        }
    }

    d->headingLevel = inititalHeadingLevel;
}

void EditorHighlighter::onCode(MD::Code *c)
{
    if (m_highlightEnabled) {
        QTextCharFormat format;
        QTextCharFormat special;
        format.setBackground(d->colors.codeBgColor);
        format.setFont(d->styleFont(d->additionalStyle));

        QColor foregroundColor = d->colors.codeColor;
        if (c->opts() & 8) {
            special.setBackground(d->colors.highlightColor);
            foregroundColor = d->colors.highlightColor;
        }
        format.setForeground(foregroundColor);

        if (c->startColumn() != c->endColumn() || c->startLine() != c->endLine()) {
            d->setFormat(format, c->startLine(), c->startColumn(), c->endLine(), c->endColumn());
        }

        special.setForeground(d->colors.specialColor);
        special.setFont(d->styleFont(d->additionalStyle, true));

        if (c->startDelim().startColumn() != -1)
            d->setFormat(special, c->startDelim());

        if (c->endDelim().startColumn() != -1)
            d->setFormat(special, c->endDelim());

        QTextCharFormat syntax;
        syntax.setForeground(d->colors.highlightColor);
        syntax.setFont(d->styleFont(d->additionalStyle));
        if (c->syntaxPos().startColumn() != -1)
            d->setFormat(syntax, c->syntaxPos());
    }
    onItemWithOpts(c);

    MD::PosCache::onCode(c);
}

void EditorHighlighter::onInlineCode(MD::Code *c)
{
    if (m_highlightEnabled) {
        QTextCharFormat format;
        QTextCharFormat special;
        format.setBackground(d->colors.codeBgColor);
        format.setFont(d->styleFont(d->additionalStyle));

        QColor foregroundColor = d->colors.codeColor;
        if (c->opts() & 8) {
            special.setBackground(d->colors.highlightColor);
            foregroundColor = d->colors.highlightColor;
        }
        format.setForeground(foregroundColor);

        d->setFormat(format, c->startLine(), c->startColumn(), c->endLine(), c->endColumn());

        special.setForeground(d->colors.specialColor);
        special.setFont(d->styleFont(d->additionalStyle, true));

        if (c->startDelim().startColumn() != -1)
            d->setFormat(special, c->startDelim());

        if (c->endDelim().startColumn() != -1)
            d->setFormat(special, c->endDelim());
    }
    onItemWithOpts(c);

    MD::PosCache::onInlineCode(c);
}

void EditorHighlighter::onBlockquote(MD::Blockquote *b)
{
    MD::PosCache::onBlockquote(b);
    if (m_highlightEnabled) {
        QTextCharFormat special;
        special.setForeground(d->colors.linkColor);
        special.setFont(d->styleFont(d->additionalStyle));

        for (const auto &dd : b->delims())
            d->setFormat(special, dd);
    }
}

void EditorHighlighter::onListItem(MD::ListItem *l, bool first, bool skipOpeningWrap, MD::ListLooseness looseness)
{
    MD::PosCache::onListItem(l, first, skipOpeningWrap, looseness);
    if (m_highlightEnabled) {
        QTextCharFormat special;
        special.setForeground(d->colors.highlightColor);
        special.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(special, l->delim());

        if (l->taskDelim().startColumn() != -1)
            d->setFormat(special, l->taskDelim());
    }
}

void EditorHighlighter::onTable(MD::Table *t)
{
    if (m_highlightEnabled) {
        QTextCharFormat format;
        format.setForeground(d->colors.highlightColor);
        format.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(format, t->startLine(), t->startColumn(), t->endLine(), t->endColumn());
    }
    MD::PosCache::onTable(t);
}

void EditorHighlighter::onRawHtml(MD::RawHtml *h)
{
    if (m_highlightEnabled) {
        QTextCharFormat format;
        format.setForeground(d->colors.highlightColor);
        format.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(format, h->startLine(), h->startColumn(), h->endLine(), h->endColumn());
    }
    onItemWithOpts(h);

    MD::PosCache::onRawHtml(h);
}

void EditorHighlighter::onHorizontalLine(MD::HorizontalLine *l)
{
    if (m_highlightEnabled) {
        QTextCharFormat special;
        special.setForeground(d->colors.linkColor);
        special.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(special, l->startLine(), l->startColumn(), l->endLine(), l->endColumn());
    }
    MD::PosCache::onHorizontalLine(l);
}

void EditorHighlighter::onLink(MD::Link *l)
{
    const int inititalAdditionalStyle = d->additionalStyle;
    if (m_highlightEnabled) {
        QTextCharFormat generalFormat;
        generalFormat.setForeground(d->colors.specialColor);
        generalFormat.setFont(d->styleFont(l->opts() | d->additionalStyle));

        d->setFormat(generalFormat, l->startLine(), l->startColumn(), l->endLine(), l->endColumn());

        d->additionalStyle = d->additionalStyle | l->opts();

        if (!l->textPos().isNullPositions()) {
            QTextCharFormat textFormat;
            textFormat.setForeground(d->colors.textColor);
            textFormat.setFont(d->styleFont(l->opts() | d->additionalStyle));
            d->setFormat(textFormat, l->textPos());
        }

        QTextCharFormat urlFormat;
        urlFormat.setForeground(d->colors.linkColor);
        urlFormat.setFont(d->styleFont(l->opts() | d->additionalStyle));
        urlFormat.setFontUnderline(true);
        d->setFormat(urlFormat, l->urlPos());
    }
    MD::PosCache::onLink(l);

    onItemWithOpts(l);

    d->additionalStyle = inititalAdditionalStyle;
}

void EditorHighlighter::onReferenceLink(MD::Link *l)
{
    if (m_highlightEnabled) {
        QTextCharFormat generalFormat;
        generalFormat.setForeground(d->colors.specialColor);
        generalFormat.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(generalFormat, l->startLine(), l->startColumn(), l->endLine(), l->endColumn());

        QTextCharFormat urlFormat;
        urlFormat.setForeground(d->colors.linkColor);
        urlFormat.setFont(d->styleFont(d->additionalStyle));
        urlFormat.setFontUnderline(true);
        d->setFormat(urlFormat, l->urlPos());
    }
    MD::PosCache::onReferenceLink(l);
}

void EditorHighlighter::onImage(MD::Image *i)
{
    if (m_highlightEnabled) {
        QTextCharFormat generalFormat;
        generalFormat.setForeground(d->colors.specialColor);
        generalFormat.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(generalFormat, i->startLine(), i->startColumn(), i->endLine(), i->endColumn());

        QTextCharFormat urlFormat;
        urlFormat.setForeground(d->colors.linkColor);
        urlFormat.setFont(d->styleFont(d->additionalStyle));
        urlFormat.setFontUnderline(true);
        d->setFormat(urlFormat, i->urlPos());

        QTextCharFormat textFormat;
        textFormat.setForeground(d->colors.highlightColor);
        textFormat.setFont(d->styleFont(d->additionalStyle));
        d->setFormat(textFormat, i->textPos());
    }
    MD::PosCache::onImage(i);

    onItemWithOpts(i);
}

void EditorHighlighter::onFootnoteRef(MD::FootnoteRef *ref)
{
    if (m_highlightEnabled) {
        if (d->doc->footnotesMap().find(ref->id()) != d->doc->footnotesMap().cend()) {
            QTextCharFormat format;
            format.setForeground(d->colors.linkColor);
            format.setFont(d->styleFont(ref->opts() | d->additionalStyle));

            d->setFormat(format, ref->startLine(), ref->startColumn(), ref->endLine(), ref->endColumn());
        } else {
            QTextCharFormat format;
            format.setForeground(d->colors.textColor);
            format.setFont(d->styleFont(ref->opts() | d->additionalStyle));

            d->setFormat(format, ref->startLine(), ref->startColumn(), ref->endLine(), ref->endColumn());
        }
    }
    MD::PosCache::onFootnoteRef(ref);

    onItemWithOpts(ref);
}

void EditorHighlighter::onFootnote(MD::Footnote *f)
{
    if (m_highlightEnabled) {
        QTextCharFormat format;
        format.setForeground(d->colors.linkColor);
        format.setFont(d->styleFont(d->additionalStyle));

        d->setFormat(format, f->startLine(), f->startColumn(), f->endLine(), f->endColumn());
    }
    MD::PosCache::onFootnote(f);
}

void EditorHighlighter::onEmoji(EmojiPlugin::EmojiItem *e)
{
    const int inititalAdditionalStyle = d->additionalStyle;
    if (m_highlightEnabled) {
        QTextCharFormat generalFormat;
        generalFormat.setForeground(d->colors.specialColor);
        generalFormat.setFont(d->styleFont(e->opts() | d->additionalStyle, true));

        d->setFormat(generalFormat, e->startLine(), e->startColumn(), e->endLine(), e->endColumn());

        d->additionalStyle = d->additionalStyle | e->opts();

        QTextCharFormat emojiFormat;
        emojiFormat.setForeground(d->colors.linkColor);
        emojiFormat.setFont(d->styleFont(e->opts() | d->additionalStyle));
        d->setFormat(emojiFormat, e->emojiNamePos());

        QTextCharFormat optionsFormat;
        optionsFormat.setForeground(d->colors.highlightColor);
        optionsFormat.setFont(d->styleFont(e->opts() | d->additionalStyle));

        d->setFormat(optionsFormat, e->optionsPos());
    }
    onItemWithOpts(e);

    d->additionalStyle = inititalAdditionalStyle;
}

void EditorHighlighter::onUserDefined(MD::Item *item)
{
    if (m_highlightEnabled) {
        const int itemType = static_cast<int>(item->type());
        switch (itemType) {
        case USERDEFINEDINT + 1: {
            auto emoji = static_cast<EmojiPlugin::EmojiItem *>(item);
            onEmoji(emoji);
            break;
        }
        default:
            qWarning() << "Unsupported custom item";
            return;
        }
    }
    MD::PosCache::onUserDefined(item);
}
// !EditorHighlighter
} // !namespace M
