#pragma once

#include <QString>

#include <functional>

// The preview: the document as HTML, its math typeset by MathJax, on a page
// that wears the Omarchy theme the editor does.
namespace MarkdownRender {

struct Style {
    QString background;
    QString foreground;
    QString accent;
    QString panel;
    QString muted;
    QString math;
    QString fontFamily;
    int fontPixelSize = 20;
    // How many characters a line may hold; 0 lets it run the window's width.
    int columnChars = 65;
};

// CommonMark with GitHub's tables, task lists and strikethrough. $…$ and
// $$…$$ come out as <x-equation> elements for the page to typeset. Raw HTML
// in the document is shown as text: a Markdown file is not a web page, and
// the preview can read local files.
//
// A ```latex or ```tikz block is LaTeX to show, not code: formulas go to
// MathJax as display math, and a block that needs TeX itself (a TikZ
// picture, a table, a list) becomes what drawing() gives for its source,
// or stays code without one. ```tex stays a listing of LaTeX code.
QString bodyHtml(const QString &markdown,
                 const std::function<QString(const QString &tex)> &drawing = {});

// The whole page around a body from bodyHtml(). An empty mathJaxUrl leaves
// math as its TeX source.
QString page(const QString &body, const Style &style, const QString &mathJaxUrl);

// The system's MathJax, or empty when it is not installed.
QString mathJaxUrl();

// The folder of MathJax's on-demand font parts that bin/install-mathjax-fonts
// fills, or empty when there is none and MathJax fetches them from its CDN.
QString mathJaxFontsUrl();

} // namespace MarkdownRender
