#include "latexdrawings.h"

#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

namespace {

// Bumped when the page around a block changes, so old drawings are redone.
constexpr int templateVersion = 1;

QString readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

bool writeFile(const QString &path, const QString &text) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text.toUtf8()) >= 0;
}

// TeX's first complaint and the line of the block it was on.
QString complaint(const QString &log, int lineOffset) {
    const QStringList lines = log.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (!lines.at(i).startsWith(QLatin1Char('!')))
            continue;
        QString message = lines.at(i).mid(1).trimmed();
        for (qsizetype j = i + 1; j < lines.size() && j < i + 12; ++j) {
            if (lines.at(j).startsWith(QLatin1String("l."))) {
                const int line = lines.at(j).section(QLatin1Char(' '), 0, 0).mid(2).toInt() - lineOffset;
                if (line > 0)
                    message = LatexDrawings::tr("Line %1: %2").arg(line).arg(message);
                break;
            }
        }
        return message;
    }
    return QStringLiteral("LaTeX stopped without saying why");
}

} // namespace

LatexDrawings::LatexDrawings(QObject *parent)
    : QObject(parent),
      m_folder(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/latex")) {}

LatexDrawings::~LatexDrawings() {
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(1000);
    }
}

bool LatexDrawings::available() {
    return !QStandardPaths::findExecutable(QStringLiteral("pdflatex")).isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("pdftocairo")).isEmpty();
}

bool LatexDrawings::needsTex(const QString &tex) {
    static const QRegularExpression drawing(QStringLiteral(
        "\\\\(?:begin\\{(?:tikzpicture|tikzcd|circuitikz|forest|axis|tabular|tabularx|array|itemize|enumerate"
        "|description|document)\\}|tikz\\b|documentclass|usetikzlibrary|usepackage|draw\\b|node\\b)"));
    return drawing.match(tex).hasMatch();
}

QString LatexDrawings::document(const QString &tex, const QString &color) {
    // A whole document is the writer's own: it compiles as it is.
    if (tex.contains(QLatin1String("\\documentclass")))
        return tex;
    QColor ink(color);
    if (!ink.isValid())
        ink = QColor(QStringLiteral("#000000"));
    const QString hex = ink.name(QColor::HexRgb).mid(1).toUpper();
    // Lines written before \begin{document} (\usepackage, \usetikzlibrary)
    // join the preamble; without it the whole block is the picture.
    QString preamble;
    QString body = tex;
    const qsizetype begin = tex.indexOf(QLatin1String("\\begin{document}"));
    if (begin >= 0) {
        preamble = tex.left(begin);
        body = tex.mid(begin + 16);
        body.remove(QLatin1String("\\end{document}"));
    }
    return QStringLiteral("\\documentclass[border=4pt]{standalone}\n"
                          "\\usepackage{amsmath,amssymb}\n"
                          "\\usepackage{tikz}\n"
                          "\\usepackage{pgfplots}\n"
                          "\\pgfplotsset{compat=newest}\n"
                          "\\usetikzlibrary{arrows.meta,calc,positioning,shapes.geometric,decorations.pathreplacing}\n"
                          "%1\n"
                          "\\definecolor{omawriteink}{HTML}{%2}\n"
                          "\\begin{document}\n"
                          "\\color{omawriteink}%\n"
                          "%3\n"
                          "\\end{document}\n")
        .arg(preamble.trimmed(), hex, body.trimmed());
}

int LatexDrawings::lineOffset(const QString &tex, const QString &color) {
    const QString full = document(tex, color);
    // The first line of the block's own that the document keeps.
    QString first;
    for (const QString &line : tex.split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty() && !line.contains(QLatin1String("\\begin{document}"))
                && !line.contains(QLatin1String("\\usepackage")) && !line.contains(QLatin1String("\\usetikzlibrary"))) {
            first = line.trimmed();
            break;
        }
    }
    if (first.isEmpty())
        return 0;
    const qsizetype inDocument = full.indexOf(first);
    const qsizetype inBlock = tex.indexOf(first);
    if (inDocument < 0 || inBlock < 0)
        return 0;
    return int(full.left(inDocument).count(QLatin1Char('\n')) - tex.left(inBlock).count(QLatin1Char('\n')));
}

QStringList LatexDrawings::texCommand(const QString &folder, const QStringList &arguments) {
    const QString pdflatex = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
    const QString bwrap = QStandardPaths::findExecutable(QStringLiteral("bwrap"));
    if (bwrap.isEmpty() || pdflatex.isEmpty())
        return QStringList{QStringLiteral("pdflatex")} + arguments;
    QStringList command{bwrap, QStringLiteral("--unshare-all"), QStringLiteral("--die-with-parent"),
                        QStringLiteral("--ro-bind"), QStringLiteral("/usr"), QStringLiteral("/usr"),
                        QStringLiteral("--symlink"), QStringLiteral("usr/lib"), QStringLiteral("/lib"),
                        QStringLiteral("--symlink"), QStringLiteral("usr/lib64"), QStringLiteral("/lib64"),
                        QStringLiteral("--symlink"), QStringLiteral("usr/bin"), QStringLiteral("/bin"),
                        QStringLiteral("--proc"), QStringLiteral("/proc"), QStringLiteral("--dev"), QStringLiteral("/dev"),
                        QStringLiteral("--tmpfs"), QStringLiteral("/tmp")};
    // TeX Live from tug.org, the distribution's own, and the user's packages.
    const QString home = QDir::homePath();
    for (const QString &tree : {QStringLiteral("/opt/texlive"), QStringLiteral("/etc/texmf"),
                                QStringLiteral("/var/lib/texmf"), home + QStringLiteral("/texmf")}) {
        if (QFileInfo(tree).isDir())
            command << QStringLiteral("--ro-bind") << tree << tree;
    }
    const QString binary = QFileInfo(pdflatex).canonicalFilePath();
    command << QStringLiteral("--bind") << folder << folder << QStringLiteral("--chdir") << folder
            << QStringLiteral("--setenv") << QStringLiteral("PATH")
            << QFileInfo(binary).absolutePath() + QStringLiteral(":/usr/bin") << pdflatex;
    return command + arguments;
}

QString LatexDrawings::keyFor(const QString &tex, const QString &color) const {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    hash.addData(QByteArray::number(templateVersion));
    hash.addData(document(tex, color).toUtf8());
    return QString::fromLatin1(hash.result().toHex().left(20));
}

QString LatexDrawings::html(const QString &tex, const QString &color) {
    const QString key = keyFor(tex, color);
    const QString source = QStringLiteral("<pre class=\"latex-source\"><code>%1</code></pre>").arg(tex.toHtmlEscaped());
    const QString base = QDir(m_folder).filePath(key);

    QString svg = m_svgs.value(key);
    if (svg.isEmpty() && QFileInfo::exists(base + QStringLiteral(".svg"))) {
        QFile file(base + QStringLiteral(".svg"));
        if (file.open(QIODevice::ReadOnly)) {
            svg = QStringLiteral("data:image/svg+xml;base64,") + QString::fromLatin1(file.readAll().toBase64());
            m_svgs.insert(key, svg);
        }
    }
    if (!svg.isEmpty())
        return QStringLiteral("<figure class=\"latex-drawing\"><img alt=\"\" src=\"%1\"></figure>").arg(svg);

    const QString error = readFile(base + QStringLiteral(".err"));
    if (!error.isEmpty())
        return QStringLiteral("<div class=\"latex-error\">%1</div>").arg(error.toHtmlEscaped()) + source;

    if (!available())
        return QStringLiteral("<div class=\"latex-note\">%1</div>")
                   .arg(tr("Install TeX Live (pdflatex) and poppler (pdftocairo) to draw this block."))
            + source;

    if (m_running != key && !m_queue.contains(key)) {
        m_queue.append(key);
        m_sources.insert(key, document(tex, color));
        m_lineOffsets.insert(key, lineOffset(tex, color));
        QTimer::singleShot(0, this, &LatexDrawings::startNext);
    }
    return QStringLiteral("<div class=\"latex-note\">%1</div>").arg(tr("Drawing with LaTeX…")) + source;
}

void LatexDrawings::startNext() {
    if (m_process || m_queue.isEmpty())
        return;
    const QString key = m_queue.takeFirst();
    const QString document = m_sources.take(key);
    QDir().mkpath(m_folder);
    if (!writeFile(QDir(m_folder).filePath(key + QStringLiteral(".tex")), document)) {
        finish(key, tr("Could not write to %1").arg(m_folder));
        return;
    }
    m_running = key;

    auto *process = new QProcess(this);
    m_process = process;
    process->setWorkingDirectory(m_folder);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // A Markdown file should draw, not write files elsewhere; reading the
    // rest of the disk is kept away by bubblewrap, where it is installed.
    environment.insert(QStringLiteral("openin_any"), QStringLiteral("p"));
    environment.insert(QStringLiteral("openout_any"), QStringLiteral("p"));
    process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);

    // Then pdftocairo turns the page into SVG, its glyphs as outlines.
    connect(process, &QProcess::finished, this, [this, process, key](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        m_process = nullptr;
        const QString base = QDir(m_folder).filePath(key);
        if (status != QProcess::NormalExit || exitCode != 0 || !QFileInfo::exists(base + QStringLiteral(".pdf"))) {
            finish(key, complaint(readFile(base + QStringLiteral(".log")), m_lineOffsets.value(key)));
            return;
        }
        auto *convert = new QProcess(this);
        m_process = convert;
        convert->setWorkingDirectory(m_folder);
        connect(convert, &QProcess::finished, this, [this, convert, key, base](int code) {
            convert->deleteLater();
            m_process = nullptr;
            finish(key, code == 0 && QFileInfo::exists(base + QStringLiteral(".svg"))
                            ? QString()
                            : tr("pdftocairo could not make the picture"));
        });
        convert->start(QStringLiteral("pdftocairo"),
                       {QStringLiteral("-svg"), key + QStringLiteral(".pdf"), key + QStringLiteral(".svg")});
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, key](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        m_process = nullptr;
        finish(key, tr("pdflatex could not be started"));
    });
    // A picture that loops forever must not hold the queue.
    QTimer::singleShot(30000, process, [process] { process->kill(); });
    const QStringList command = texCommand(
        QFileInfo(m_folder).absoluteFilePath(),
        {QStringLiteral("-no-shell-escape"), QStringLiteral("-interaction=nonstopmode"),
         QStringLiteral("-halt-on-error"), key + QStringLiteral(".tex")});
    process->start(command.first(), command.mid(1));
}

void LatexDrawings::finish(const QString &key, const QString &error) {
    const QString base = QDir(m_folder).filePath(key);
    if (!error.isEmpty())
        writeFile(base + QStringLiteral(".err"), error);
    for (const QString &suffix : {QStringLiteral(".aux"), QStringLiteral(".log"), QStringLiteral(".pdf"),
                                  QStringLiteral(".tex")})
        QFile::remove(base + suffix);
    m_running.clear();
    m_lineOffsets.remove(key);
    emit ready();
    startNext();
}
