"""Original file identities used by the repository and Lichuan bundle checkers."""

from pathlib import PurePosixPath


ORIGINALS = {
    "lichuan_lc57bk_rs485": {
        "vendor/lichuan_lc57bk_rs485/Lichuan_LC57BK-R_Operation_Manual_CN.pdf": "LC-OP",
        "vendor/lichuan_lc57bk_rs485/Lichuan_LC57BK-R_User_Manual_V1.1_CN.pdf": "LC-USER",
        "vendor/lichuan_lc57bk_rs485/Lichuan_LC57BK-R_Product_Page_2026-10-23.html": "LC-PRODUCT",
    },
    "lichuan_tl57_rs485": {
        "vendor/lichuan_tl57_rs485/Lichuan_TL57-R_User_Manual_CN.pdf": "TL-USER",
        "vendor/lichuan_tl57_rs485/Lichuan_TL57-R_Operation_Manual_CN.pdf": "TL-OP",
        "vendor/lichuan_tl57_rs485/Lichuan_TL-R_Serial_Examples_CN.pdf": "TL-EX",
        "vendor/lichuan_tl57_rs485/Lichuan_TL57-R_Product_Page_2026-10-23.html": "TL-WEB",
    },
}


def source_layout_errors(record, originals):
    path = record.get("path")
    if not isinstance(path, str) or path not in originals:
        return [f"unexpected Lichuan original path: {path!r}"]
    errors = []
    if record.get("id") != originals[path]:
        errors.append(f"{path}: expected source ID {originals[path]}")
    original = PurePosixPath(path)
    if record.get("format") != original.suffix[1:]:
        errors.append(f"{path}: expected format {original.suffix[1:]}")
    if original.suffix == ".pdf":
        extract = f"pdf-extracted-md/{original.stem}.md"
        if record.get("text_extract") != extract:
            errors.append(f"{path}: expected text_extract {extract!r}")
    elif "text_extract" in record:
        errors.append(f"{path}: only PDF sources have text extracts")
    return errors


def has_html_doctype(data):
    return data[:15].lower() == b"<!doctype html>"
