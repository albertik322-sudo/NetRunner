#pragma once
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

// Keep the document plain and selectable. Rich-text conversion would change
// the offsets of whitespace, '<', '&' and CLI examples in the glossary.
class Paragraph final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    Q_INVOKABLE void spacing(QQuickTextDocument* control, double factor) const {
        if (!control || !control->textDocument()) return;
        auto doc = control->textDocument();
        const int proportional = QTextBlockFormat::ProportionalHeight;
        const double percent = qBound(100., factor * 100., 165.);
        for (auto block = doc->begin(); block.isValid(); block = block.next()) {
            auto f = block.blockFormat();
            if (f.lineHeightType() == proportional && qFuzzyCompare(f.lineHeight(), percent)) continue;
            QTextCursor cursor(doc);
            cursor.select(QTextCursor::Document);
            QTextBlockFormat style;
            style.setLineHeight(percent, proportional);
            cursor.mergeBlockFormat(style);
            return;
        }
    }
};
