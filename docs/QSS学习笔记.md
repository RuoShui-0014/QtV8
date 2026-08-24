# QSS（Qt Style Sheets）学习笔记

> 本笔记基于本项目（QtV8）实际的主题文件编写，所有示例都来自
> `src/gui/themes/*.qss`，可对照源码阅读。

---

## 1. 什么是 QSS

QSS = **Qt Style Sheets**，是 Qt 提供的样式表机制，**语法和 CSS 几乎一样**。
作用：不需要写一行 C++ 代码，就能给界面控件（按钮、文本框、滚动条等）设置
颜色、字体、圆角、边框、间距等外观。

一句话理解：

> **选择器 { 属性: 值; }** —— 选出"要改谁"，然后"改它的什么属性"。

在代码里通过 `控件->setStyleSheet("...")` 应用，本项目在 `QtV8GUI.cpp` 的
`ApplyTheme()` 中从主题文件读出字符串后调用 `setStyleSheet()` 应用。

---

## 2. 基本语法

```css
选择器 {
    属性1: 值1;
    属性2: 值2;
}
```

- 每条声明以 `分号 ;` 结尾
- 属性名与值用 `冒号 :` 分隔
- 可以用 `/* 注释 */` 写注释（项目里每个主题文件头部都有注释）

示例（来自 `dark.qss`）：

```css
QPushButton {
    background-color: #313244;
    color: #cdd6f4;
    border: 1px solid #45475a;
    border-radius: 6px;
    padding: 7px 18px;
}
```

含义：**所有** `QPushButton` 按钮，背景色、文字色、1 像素边框、6 像素圆角、内边距。

---

## 3. 选择器（Selectors）—— "选谁"

### 3.1 类型选择器（Type Selector）

直接用控件类名，匹配**所有**该类型的控件。

```css
QPushButton { ... }        /* 所有按钮 */
QLabel      { ... }        /* 所有标签 */
QTextEdit   { ... }        /* 所有文本框 */
```

### 3.2 对象名选择器（ID Selector，用 #）

匹配**指定 objectName** 的控件。objectName 在 `.ui` 文件里定义，就是控件的
`name` 属性。

```css
/* dark.qss 中：只影响名为 btnRun 的那个按钮（"运行"按钮） */
QPushButton#btnRun {
    background-color: #89b4fa;
    color: #11111b;
}
```

> 注意：`QPushButton#btnRun` 要求**既是 QPushButton 又是 btnRun**；
> 只写 `#btnRun` 则不管是什么类型，只要是这个对象名都生效。

### 3.3 通配选择器（Universal Selector）

```css
* {
    color: #cdd6f4;         /* 所有控件文字颜色 */
}
```

本项目用 `QWidget` 而不是 `*`，因为 `QWidget` 是所有窗口控件的基类，
效果类似"全局默认样式"：

```css
QWidget {
    background-color: #1e1e2e;
    color: #cdd6f4;
    font-family: "Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei";
    font-size: 13px;
}
```

### 3.4 分组选择器（Grouping）

多个选择器用逗号 `,` 分隔，共用同一组样式：

```css
/* dark.qss：代码区和日志区共用字体/背景 */
QTextEdit#codeEditor,
QPlainTextEdit#logOutput {
    background-color: #181825;
    font-family: "Cascadia Code", "Consolas", monospace;
}
```

### 3.5 后代选择器（Descendant，空格分隔）

`A B` 表示：匹配 A **内部**所有的 B（任意层级嵌套）。

```css
/* dark.qss：下拉框弹出的列表项视图的样式 */
QComboBox QAbstractItemView {
    background-color: #181825;
    selection-background-color: #45475a;
}
```

### 3.6 子控件（Sub-controls，用 ::）

某些复杂控件由多个"子控件"拼成，用 `::` 选择子部分。
最典型的是滚动条和下拉框：

```css
/* 滚动条的"把手"（可拖动的那块） */
QScrollBar::handle:vertical {
    background: #45475a;
    border-radius: 5px;
}

/* 去掉滚动条两端的箭头按钮（本项目风格：不要箭头，更简洁） */
QScrollBar::add-line:vertical,
QScrollBar::sub-line:vertical {
    height: 0px;
}

/* 下拉框的"下拉箭头区域"和"箭头图标" */
QComboBox::drop-down { border: none; width: 24px; }
QComboBox::down-arrow { border-top: 5px solid #cdd6f4; }
```

### 3.7 伪状态（Pseudo-states，用 :）

表示控件的**状态**，用于 hover、按下、禁用等交互反馈：

| 伪状态 | 含义 |
|--------|------|
| `:hover` | 鼠标悬停 |
| `:pressed` | 鼠标按下 |
| `:checked` | 选中/勾选（本项目用于"调试"按钮开关） |
| `:disabled` | 禁用 |
| `:focus` | 获得焦点 |

```css
/* dark.qss：按钮悬停变亮 */
QPushButton:hover {
    background-color: #45475a;
}

/* 调试按钮 btnDebug 被"选中"（开启调试）时，黄底黑字 */
QPushButton#btnDebug:checked {
    background-color: #f9e2af;
    color: #11111b;
}
```

---

## 4. 常用属性（Properties）—— "改什么"

### 4.1 颜色

| 属性 | 作用 | 取值 |
|------|------|------|
| `background-color` | 背景色 | 十六进制 `#rrggbb` 或 `transparent`、`rgb(...)` |
| `color` | 前景/文字色 | 同上 |
| `border-color` | 边框颜色 | 同上 |

本项目配色（以 `dark.qss` 为例，Catppuccin Mocha 风格）：

```css
QFrame#headerPanel { background-color: #181825; }  /* 深面板 */
QPushButton        { background-color: #313244; }  /* 按钮底 */
QWidget            { color: #cdd6f4; }             /* 主文字色 */
```

### 4.2 字体

```css
font-family: "Cascadia Code", "Consolas", monospace;  /* 可写多个，找不到就用下一个 */
font-size: 14px;
font-weight: 600;    /* 400=常规，600=半粗，700=粗体 */
```

> **重要：字体栈**。`"A", "B", monospace` 表示依次尝试 A、B，都找不到就用
> monospace。本项目代码区用它来"优先现代编程字体、中文回退到雅黑"：
>
> ```css
> font-family: "Cascadia Code", "JetBrains Mono", "Cascadia Mono",
>              "Consolas", "Courier New", "Microsoft YaHei UI", monospace;
> ```

### 4.3 边框与圆角

```css
border: 1px solid #45475a;   /* 宽度 样式(实线) 颜色 —— 三合一简写 */
border-bottom: 1px solid #313244;  /* 只画下边框 */
border: none;                 /* 去掉边框 */
border-radius: 6px;           /* 圆角，6px 是"胶囊"感的小圆角 */
```

### 4.4 间距

```css
padding: 7px 18px;   /* 内边距：上下 7px，左右 18px */
margin: 0;           /* 外边距 */
```

盒模型顺序（和 CSS 一样）：**内容 → padding → border → margin**。
- 想让按钮"胖一点、好看一点"→ 加 `padding`
- 想让元素之间留空隙 → 加 `margin`

### 4.5 尺寸

```css
min-width: 72px;   /* 最小宽度，防止按钮被压缩 */
min-height: 30px;
width: 10px;       /* 滚动条宽度 */
height: 0px;       /* 隐藏滚动条箭头 */
```

---

## 5. 优先级（谁能覆盖谁）—— 最容易踩坑

QSS 的"谁说了算"顺序（从低到高）：

1. **控件上代码设置的属性**（`setFont`、`setStyleSheet` 之外）
2. **QSS 样式表** —— 只要样式表里写了某属性，就会**覆盖**代码里的对应设置
3. 样式表内部：**选择器越具体越优先**（`QPushButton#btnRun` > `QPushButton` > `QWidget` > `*`）
4. 同一个控件**自身单独 setStyleSheet** > 父级/全局样式表

### 本项目踩过的坑（务必记住）

```css
/* 全局 QWidget 里写了 font-family，会覆盖代码里 setFont() 设置的等宽字体！ */
QWidget { font-family: "Segoe UI"; }
```

所以代码区字体要在 QSS 里**用更具体的选择器**单独指定，而不是靠代码 `setFont`：

```css
QTextEdit#codeEditor,
QPlainTextEdit#logOutput {
    font-family: "Consolas", monospace;   /* 这个比 QWidget 更具体，生效 */
}
```

---

## 6. 本项目主题机制（对照源码理解）

### 6.1 文件组织

```
src/gui/
├── themes.qrc          # Qt 资源文件：把主题打包进二进制
└── themes/
    ├── dark.qss        # 深色（默认）
    ├── light.qss       # 浅色
    └── nord.qss        # Nord 蓝
```

### 6.2 加载流程（QtV8GUI.cpp）

1. `kThemes[]` 数组登记每个主题：**显示名 + 资源路径**
   ```cpp
   const ThemeInfo kThemes[] = {
       {"深色 Dark", ":/themes/dark.qss"},
       {"浅色 Light", ":/themes/light.qss"},
       {"Nord 蓝", ":/themes/nord.qss"},
   };
   ```
2. 下拉框 `themeCombo` 填充显示名，切换时触发 `SlotThemeChanged`
3. `ApplyTheme(index)` 用 `QFile` 读取资源里的 `.qss` 文本 → `setStyleSheet()`
   ```cpp
   QFile file{":/themes/dark.qss"};
   if (file.open(QIODevice::ReadOnly)) {
       setStyleSheet(QString::fromUtf8(file.readAll()));  // 整份主题一次性应用
   }
   ```
4. 选择用 `QSettings` 持久化，重启后恢复。

### 6.3 ⚠️ rcc 资源路径的坑（真实踩过）

`.qrc` 里如果不写 `alias`，资源名会**原样拼接相对路径**：

```xml
<!-- 错误：实际路径是 :/themes/themes/dark.qss，代码里却写 :/themes/dark.qss，
     导致 QFile 打不开、主题静默失效 -->
<file>themes/dark.qss</file>

<!-- 正确：用 alias 指定资源名 -->
<file alias="dark.qss">themes/dark.qss</file>
```

---

## 7. 常见 QSS 套路速查

| 想要的效果 | QSS 写法 |
|-----------|----------|
| 给控件圆角 | `border-radius: 6px;` |
| 悬停变亮 | `QPushButton:hover { background-color: 更亮的颜色; }` |
| 按钮按下反馈 | `QPushButton:pressed { ... }` |
| 开关按钮 | 控件设 `checkable` + `QPushButton:checked { ... }` |
| 主操作按钮突出 | 单独 `#btnRun` 用高亮色 + 深色文字 |
| 去掉滚动条箭头 | `QScrollBar::add-line, QScrollBar::sub-line { height:0; }` |
| 滚动条圆润 | `QScrollBar::handle:vertical { border-radius: 5px; }` |
| 下拉框三角箭头 | `QComboBox::down-arrow { border-left/right/top 画三角形; }` |
| 代码用等宽字体 | `font-family: "Consolas", monospace;` |
| 中文不乱码 | 字体栈末尾加 `"Microsoft YaHei UI"` |

---

## 8. 修改主题的步骤（以后加新主题照着做）

1. 复制一个已有 `.qss`（比如 `dark.qss`）到 `themes/`，改名如 `ocean.qss`
2. 全局替换里面的颜色值，调成想要的样子
3. 在 `themes.qrc` 里加一行：`<file alias="ocean.qss">themes/ocean.qss</file>`
4. 在 `QtV8GUI.cpp` 的 `kThemes[]` 里加一行：`{"海洋 Ocean", ":/themes/ocean.qss"}`
5. 重新构建即可，下拉框会自动出现新主题

---

## 9. 常用颜色参考（本项目的三套配色）

| 用途 | dark（深色） | light（浅色） | nord（蓝） |
|------|-------------|--------------|-----------|
| 窗口背景 | `#1e1e2e` | `#eff1f5` | `#2e3440` |
| 面板/标题栏 | `#181825` | `#e6e9ef` | `#2b303b` |
| 控件表面 | `#313244` | `#ffffff` | `#3b4252` |
| 主文字 | `#cdd6f4` | `#4c4f69` | `#eceff4` |
| 次要文字 | `#a6adc8` | `#6c6f85` | `#d8dee9` |
| 主操作（运行） | `#89b4fa` | `#1e66f5` | `#88c0d0` |
| 警示（调试） | `#f9e2af` | `#df8e1d` | `#ebcb8b` |
| 成功（状态点） | `#a6e3a1` | `#40a02b` | `#a3be8c` |
| 边框 | `#45475a` | `#bcc0cc` | `#4c566a` |
| 代码区背景 | `#181825` | `#ffffff` | `#2b303b` |

---

## 10. 学习资源

- Qt 官方文档：*Qt Style Sheets Reference*（属性/选择器完整清单）
- 想可视化调色：搜索 "Catppuccin palette"（本项目 dark/light 用的就是这个配色方案）
- 想试试：直接改 `themes/dark.qss` 里的颜色 → 重新构建 → 运行看效果，是学习最快的方式
