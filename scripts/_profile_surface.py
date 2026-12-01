"""Identify installed free functions using the project's public header convention."""
import re


DECLARATION = re.compile(
    r"^(?:(?:inline|constexpr)\s+)*(?:const\s+)?[A-Za-z_][\w:]*(?:\s*\*)?\s+([A-Za-z_]\w*)\s*\(",
    re.MULTILINE)


def source_text(path):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", path.read_text(encoding="utf-8"), flags=re.DOTALL)


def public_functions(header):
    return set(DECLARATION.findall(source_text(header)))
