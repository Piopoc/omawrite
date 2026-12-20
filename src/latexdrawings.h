#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QProcess;

// LaTeX that MathJax cannot draw, such as a TikZ picture, made into SVG by
// the TeX installed on the system: pdflatex on a standalone page, then
// pdftocairo. Drawings are made one at a time in the background and kept in
// the cache folder by their source, so a preview never waits for TeX.
class LatexDrawings : public QObject {
    Q_OBJECT

public:
    explicit LatexDrawings(QObject *parent = nullptr);
    ~LatexDrawings() override;

    // The HTML for a block: the drawing once made, a note while it is being
    // made, or TeX's complaint under the source when it failed. The colour
    // is what lines and text without one of their own are drawn in.
    QString html(const QString &tex, const QString &color);

    // Whether a block needs TeX itself, rather than MathJax: pictures,
    // tables, lists, or a whole document.
    static bool needsTex(const QString &tex);
    // The standalone document for a block.
    static QString document(const QString &tex, const QString &color);
    // How many more lines the document has before the block's text than
    // the block itself, to tell TeX's line numbers as the block's.
    static int lineOffset(const QString &tex, const QString &color);
    static bool available();
    // The command that runs pdflatex on a block: inside bubblewrap when it
    // is installed, where TeX sees its own files and the folder alone.
    static QStringList texCommand(const QString &folder, const QStringList &arguments);

    void setCacheFolder(const QString &folder) { m_folder = folder; }

signals:
    // A drawing was made or failed: the preview can show it now.
    void ready();

private:
    QString keyFor(const QString &tex, const QString &color) const;
    void startNext();
    void finish(const QString &key, const QString &error);

    QString m_folder;
    QStringList m_queue;
    QHash<QString, QString> m_sources;  // key → document, while queued
    QHash<QString, int> m_lineOffsets;  // key → lines the document adds before the block's
    QHash<QString, QString> m_svgs;     // key → data URL, once made
    QPointer<QProcess> m_process;
    QString m_running;
};
