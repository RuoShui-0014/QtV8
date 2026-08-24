#pragma once

#include <QHash>
#include <QSet>
#include <QSyntaxHighlighter>


class QTextDocument;

namespace qtv8 {

// JavaScript 语法高亮器。
// 颜色跟随主题（SetTheme 的 index 与 QtV8GUI 的 kThemes 顺序一致：
// 0 = 深色, 1 = 浅色, 2 = Nord）。
class JsSyntaxHighlighter final : public QSyntaxHighlighter {
  Q_OBJECT

 public:
  explicit JsSyntaxHighlighter(QTextDocument* document);

  // 切换高亮配色并重新高亮，index 对应主题下标（非法值回退到深色）。
  void SetTheme(int index);

 protected:
  void highlightBlock(const QString& text) override;

 private:
  bool IsKeyword(const QString& word) const;
  bool IsBuiltin(const QString& word) const;
  // 返回数字结束后的下标
  int ScanNumber(const QString& text, int start) const;
  // 从 start 起找第一个未转义的引号，返回其下标，找不到返回 -1
  int FindClosingQuote(const QString& text, int start, QChar quote) const;
  // 返回 "*/" 中 '*' 的下标，找不到返回 -1
  int FindBlockCommentEnd(const QString& text, int start) const;

  QTextCharFormat default_fmt_;
  QTextCharFormat keyword_fmt_;
  QTextCharFormat string_fmt_;
  QTextCharFormat comment_fmt_;
  QTextCharFormat number_fmt_;
  QTextCharFormat function_fmt_;
  QTextCharFormat builtin_fmt_;
  QTextCharFormat property_fmt_;

  QSet<QString> keywords_;
  QSet<QString> builtins_;
};

}  // namespace qtv8
