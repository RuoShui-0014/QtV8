import re

# 将字符串首字母转大写
def to_pascal_case(s: str) -> str:
    if not s:
        return s
    return s[0].upper() + s[1:]

def cleanup_spacing(text: str) -> str:
    return re.sub(r"\n{3,}", "\n\n", text)