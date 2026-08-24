#include "gui/js_syntax_highlighter.h"

#include <QColor>
#include <QFont>

namespace qtv8 {

namespace {

const QSet<QString>& KeywordSet() {
  static const QSet<QString> k = {
      "const", "let",      "var",     "function", "return",    "if",
      "else",  "for",      "while",   "do",       "switch",    "case",
      "break", "continue", "new",     "delete",   "typeof",    "instanceof",
      "in",    "of",       "this",    "null",     "undefined", "true",
      "false", "class",    "extends", "super",    "import",    "export",
      "from",  "default",  "try",     "catch",    "finally",   "throw",
      "async", "await",    "yield",   "void",     "static",    "get",
      "set"};
  return k;
}

const QSet<QString>& BuiltinSet() {
  static const QSet<QString> k = {
      "console",       "Math",       "JSON",         "Promise",
      "Date",          "Object",     "Array",        "String",
      "Number",        "Boolean",    "Symbol",       "RegExp",
      "Error",         "TypeError",  "RangeError",   "ReferenceError",
      "SyntaxError",   "setTimeout", "clearTimeout", "setInterval",
      "clearInterval", "parseInt",   "parseFloat",   "isNaN",
      "isFinite",      "globalThis", "eval",         "decodeURI",
      "encodeURI"};
  return k;
}

// 与 QtV8GUI::kThemes 顺序对应的三套高亮配色（0 深色 / 1 浅色 / 2 Nord）
struct HighlightColors {
  QRgb keyword;
  QRgb string;
  QRgb comment;
  QRgb number;
  QRgb function;
  QRgb builtin;
  QRgb property;
};

const HighlightColors kHighlightPalettes[] = {
    // 深色（Catppuccin Mocha）
    {0xCBA6F7, 0xA6E3A1, 0x6C7086, 0xFAB387, 0x89B4FA, 0xF38BA8, 0x94E2D5},
    // 浅色（Catppuccin Latte）
    {0x8839EF, 0x40A02B, 0x8C8FA1, 0xFE640B, 0x1E66F5, 0xD20F39, 0x179299},
    // Nord
    {0x81A1C1, 0xA3BE8C, 0x616E88, 0xD08770, 0x88C0D0, 0xBF616A, 0x8FBCBB},
};

constexpr int kHighlightPaletteCount = static_cast<int>(
    sizeof(kHighlightPalettes) / sizeof(kHighlightPalettes[0]));

}  // namespace

JsSyntaxHighlighter::JsSyntaxHighlighter(QTextDocument* document)
    : QSyntaxHighlighter{document},
      keywords_{KeywordSet()},
      builtins_{BuiltinSet()} {
  keyword_fmt_.setFontWeight(QFont::Bold);
  comment_fmt_.setFontItalic(true);
  SetTheme(0);  // 默认深色
}

void JsSyntaxHighlighter::SetTheme(int index) {
  const int i = (index >= 0 && index < kHighlightPaletteCount) ? index : 0;
  const HighlightColors& c = kHighlightPalettes[i];
  keyword_fmt_.setForeground(QColor(c.keyword));
  string_fmt_.setForeground(QColor(c.string));
  comment_fmt_.setForeground(QColor(c.comment));
  number_fmt_.setForeground(QColor(c.number));
  function_fmt_.setForeground(QColor(c.function));
  builtin_fmt_.setForeground(QColor(c.builtin));
  property_fmt_.setForeground(QColor(c.property));
  rehighlight();
}

bool JsSyntaxHighlighter::IsKeyword(const QString& word) const {
  return keywords_.contains(word);
}

bool JsSyntaxHighlighter::IsBuiltin(const QString& word) const {
  return builtins_.contains(word);
}

int JsSyntaxHighlighter::ScanNumber(const QString& text, int start) const {
  int i = start;
  const int n = text.size();
  // 0x / 0b / 0o 前缀
  if (i < n && text.at(i) == QLatin1Char('0') && i + 1 < n) {
    const QChar x = text.at(i + 1);
    if (x == QLatin1Char('x') || x == QLatin1Char('X') ||
        x == QLatin1Char('b') || x == QLatin1Char('B') ||
        x == QLatin1Char('o') || x == QLatin1Char('O')) {
      i += 2;
      while (i < n && (text.at(i).isLetterOrNumber() ||
                       text.at(i) == QLatin1Char('_'))) {
        ++i;
      }
      return i;
    }
  }
  while (i < n && text.at(i).isDigit()) {
    ++i;
  }
  if (i < n && text.at(i) == QLatin1Char('.')) {
    ++i;
    while (i < n && text.at(i).isDigit()) {
      ++i;
    }
  }
  if (i < n &&
      (text.at(i) == QLatin1Char('e') || text.at(i) == QLatin1Char('E'))) {
    ++i;
    if (i < n &&
        (text.at(i) == QLatin1Char('+') || text.at(i) == QLatin1Char('-'))) {
      ++i;
    }
    while (i < n && text.at(i).isDigit()) {
      ++i;
    }
  }
  return i;
}

int JsSyntaxHighlighter::FindClosingQuote(const QString& text,
                                          int start,
                                          QChar quote) const {
  int i = start;
  const int n = text.size();
  while (i < n) {
    const QChar c = text.at(i);
    if (c == QLatin1Char('\\')) {  // 跳过转义
      i += 2;
      continue;
    }
    if (c == quote) {
      return i;
    }
    ++i;
  }
  return -1;
}

int JsSyntaxHighlighter::FindBlockCommentEnd(const QString& text,
                                             int start) const {
  const int idx = text.indexOf(QLatin1String("*/"), start);
  return idx >= 0 ? idx : -1;
}

void JsSyntaxHighlighter::highlightBlock(const QString& text) {
  const int n = text.size();
  const int prev =
      previousBlockState();  // 0 正常 / 1 块注释中 / 2 模板字符串中
  int i = 0;
  int out_state = 0;

  // 延续上一块的状态
  if (prev == 1) {  // 块注释延续
    const int end = FindBlockCommentEnd(text, 0);
    if (end < 0) {
      setFormat(0, n, comment_fmt_);
      setCurrentBlockState(1);
      return;
    }
    setFormat(0, end + 2, comment_fmt_);
    i = end + 2;
  } else if (prev == 2) {  // 模板字符串延续
    const int end = FindClosingQuote(text, 0, QLatin1Char('`'));
    if (end < 0) {
      setFormat(0, n, string_fmt_);
      setCurrentBlockState(2);
      return;
    }
    setFormat(0, end + 1, string_fmt_);
    i = end + 1;
  }

  while (i < n) {
    const QChar c = text.at(i);

    // 行注释 //
    if (c == QLatin1Char('/') && i + 1 < n &&
        text.at(i + 1) == QLatin1Char('/')) {
      setFormat(i, n - i, comment_fmt_);
      break;
    }
    // 块注释 /* */
    if (c == QLatin1Char('/') && i + 1 < n &&
        text.at(i + 1) == QLatin1Char('*')) {
      const int end = FindBlockCommentEnd(text, i + 2);
      if (end < 0) {
        setFormat(i, n - i, comment_fmt_);
        out_state = 1;
        break;
      }
      setFormat(i, end - i + 2, comment_fmt_);
      i = end + 2;
      continue;
    }
    // 字符串 ' " `
    if (c == QLatin1Char('\'') || c == QLatin1Char('"') ||
        c == QLatin1Char('`')) {
      const int end = FindClosingQuote(text, i + 1, c);
      if (end < 0) {
        setFormat(i, n - i, string_fmt_);
        if (c == QLatin1Char('`')) {
          out_state = 2;
        }
        break;
      }
      setFormat(i, end - i + 1, string_fmt_);
      i = end + 1;
      continue;
    }
    // 数字
    if (c.isDigit() ||
        (c == QLatin1Char('.') && i + 1 < n && text.at(i + 1).isDigit())) {
      const int end = ScanNumber(text, i);
      setFormat(i, end - i, number_fmt_);
      i = end;
      continue;
    }
    // 标识符 / 关键字
    if (c.isLetter() || c == QLatin1Char('_') || c == QLatin1Char('$')) {
      const int start = i;
      while (i < n &&
             (text.at(i).isLetterOrNumber() || text.at(i) == QLatin1Char('_') ||
              text.at(i) == QLatin1Char('$'))) {
        ++i;
      }
      const QString word = text.mid(start, i - start);
      if (IsKeyword(word)) {
        setFormat(start, i - start, keyword_fmt_);
      } else if (IsBuiltin(word)) {
        setFormat(start, i - start, builtin_fmt_);
      } else if (i < n && text.at(i) == QLatin1Char('(')) {
        // 后跟左括号视为函数调用
        setFormat(start, i - start, function_fmt_);
      }
      continue;
    }
    // 属性访问 .xxx
    if (c == QLatin1Char('.')) {
      const int j = i + 1;
      if (j < n && (text.at(j).isLetter() || text.at(j) == QLatin1Char('_'))) {
        int k = j;
        while (k < n && (text.at(k).isLetterOrNumber() ||
                         text.at(k) == QLatin1Char('_'))) {
          ++k;
        }
        setFormat(j, k - j, property_fmt_);
        i = k;
        continue;
      }
    }
    ++i;
  }
  setCurrentBlockState(out_state);
}

}  // namespace qtv8
