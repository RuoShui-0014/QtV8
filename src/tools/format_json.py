"""
格式化 src/core/ 下所有 .json 文件为 test.json 风格。

格式规则:
  - 尾部逗号 (trailing commas)
  - 简单对象/数组内联为一行
  - 复杂对象/数组多行，2空格缩进
  - 顶级 key 的值始终多行
"""

import json
import os
import re

# ─── helpers ────────────────────────────────────────────────────────────────

def _is_primitive(v):
    return v is None or isinstance(v, (bool, int, float, str))


def _is_simple_value(v):
    """值是否'简单'（可内联显示）：
    - 基础类型 → 简单
    - 数组 → 所有元素为基础类型则简单
    - 对象 → 所有值为基础类型或基础类型数组则简单
    """
    if _is_primitive(v):
        return True
    if isinstance(v, (list, tuple)):
        return all(_is_primitive(item) for item in v)
    if isinstance(v, dict):
        for val in v.values():
            if _is_primitive(val):
                continue
            if isinstance(val, (list, tuple)):
                if not all(_is_primitive(item) for item in val):
                    return False
            else:
                return False
        return True
    return False


# ─── serializer ─────────────────────────────────────────────────────────────

def _fmt(v, indent=0, indent_size=2, force_multiline=False):
    """将 Python 对象序列化为 test.json 风格的字符串。"""
    pad = ' ' * indent
    inner = ' ' * (indent + indent_size)

    # ── 基础类型 ──
    if v is None:
        return 'null'
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, (int, float)):
        return str(v)
    if isinstance(v, str):
        return json.dumps(v)

    # ── dict ──
    if isinstance(v, dict):
        if not v:
            return '{}'
        simple = _is_simple_value(v) and not force_multiline
        if simple:
            parts = [
                f"{json.dumps(k)}: {_fmt(val, indent + indent_size, indent_size)}"
                for k, val in v.items()
            ]
            return '{ ' + ', '.join(parts) + ', }'
        lines = ['{']
        for k, val in v.items():
            child_force = (indent == 0)
            val_str = _fmt(
                val, indent + indent_size, indent_size,
                force_multiline=child_force
            )
            val_lines = val_str.split('\n')
            if len(val_lines) == 1:
                lines.append(f"{inner}{json.dumps(k)}: {val_str},")
            else:
                # 首行是 { ，把 key 放在它前面
                lines.append(f"{inner}{json.dumps(k)}: {val_lines[0]}")
                # 其余行已有子序列化器添加的缩进
                for line in val_lines[1:]:
                    lines.append(line)
                lines[-1] += ','  # 给闭合行加尾部逗号
        lines.append(f"{pad}}}")
        return '\n'.join(lines)

    # ── list / tuple ──
    if isinstance(v, (list, tuple)):
        if not v:
            return '[]'
        simple = _is_simple_value(v) and not force_multiline
        if simple:
            parts = [_fmt(item, indent + indent_size, indent_size)
                     for item in v]
            return '[ ' + ', '.join(parts) + ', ]'
        lines = ['[']
        for item in v:
            item_str = _fmt(item, indent + indent_size, indent_size)
            item_lines = item_str.split('\n')
            if len(item_lines) == 1:
                lines.append(f"{inner}{item_str},")
            else:
                lines.append(f"{inner}{item_lines[0]}")
                for line in item_lines[1:]:
                    lines.append(line)
                lines[-1] += ','
        lines.append(f"{pad}]")
        return '\n'.join(lines)

    return json.dumps(v)


# ─── blank lines ───────────────────────────────────────────────────────────

def _add_section_blank_lines(text):
    """在顶级段落（`  },` 行）之间添加空行。"""
    lines = text.split('\n')
    out = []
    for i, line in enumerate(lines):
        out.append(line)
        stripped = line.rstrip()
        if (stripped == '},'
                and line[:2] == '  '
                and line[2:3] == '}'):
            leading = len(line) - len(line.lstrip())
            if (leading == 2
                    and i + 1 < len(lines)
                    and lines[i + 1].strip() not in ('}', '')):
                out.append('')
    return '\n'.join(out)


# ─── public API ────────────────────────────────────────────────────────────

def clean_json(content):
    """移除尾部逗号，使标准 json 模块可解析。"""
    s = re.sub(r',(\s*[\]}])', r'\1', content)   # ] 或 } 前的逗号
    s = re.sub(r'([\[{])\s*,', r'\1', s)          # [ 或 { 后的逗号
    return s


def format_json(content):
    """将 JSON 字符串格式化为 test.json 风格。"""
    obj = json.loads(clean_json(content))
    formatted = _fmt(obj, 0, 2)
    formatted = _add_section_blank_lines(formatted)
    return formatted + '\n'


def format_json_file(filepath, dry_run=False):
    """格式化单个 JSON 文件。dry_run=True 时只返回是否会被修改。"""
    with open(filepath, 'r', encoding='utf-8') as f:
        content = f.read()
    formatted = format_json(content)
    if dry_run:
        return formatted != content
    if formatted != content:
        with open(filepath, 'w', encoding='utf-8') as f:
            f.write(formatted)
        return True
    return False


# ─── CLI ───────────────────────────────────────────────────────────────────

if __name__ == '__main__':
    import argparse

    parser = argparse.ArgumentParser(
        description='格式化 JSON 文件为 test.json 风格'
    )
    parser.add_argument('paths', nargs='*', default=['src/core'],
                        help='文件或目录路径（默认: src/core）')
    parser.add_argument('--dry-run', action='store_true',
                        help='只显示将被修改的文件，不实际写入')
    parser.add_argument('--verbose', '-v', action='store_true',
                        help='显示每个处理的文件')

    args = parser.parse_args()
    root_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

    count = 0
    skipped = 0

    for path in args.paths:
        full = os.path.join(root_dir, path) if not os.path.isabs(path) else path
        if os.path.isfile(full):
            if format_json_file(full, dry_run=args.dry_run):
                count += 1
                if args.verbose:
                    print(f"  {'[DRY-RUN]' if args.dry_run else 'OK':10s} {full}")
            else:
                skipped += 1
        elif os.path.isdir(full):
            for root, dirs, files in os.walk(full):
                for f in sorted(files):
                    if not f.endswith('.json'):
                        continue
                    fp = os.path.join(root, f)
                    if format_json_file(fp, dry_run=args.dry_run):
                        count += 1
                        if args.verbose:
                            print(
                                f"  {'[DRY-RUN]' if args.dry_run else 'OK':10s} {fp}")
                    else:
                        skipped += 1

    if args.dry_run:
        print(f"\nWould format: {count} files (skipped {skipped})")
    else:
        print(f"\nFormatted: {count} files (skipped {skipped})")
