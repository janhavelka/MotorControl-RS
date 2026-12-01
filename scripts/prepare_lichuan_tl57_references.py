"""Check the TL57-R research bundle offline; optionally restore or extract sources.

This documentation tool performs no serial I/O. Downloads restore missing files
only, verify pinned bytes before writing, and never replace existing snapshots.
"""

import argparse
import re

from _lichuan_reference_tools import (
    check_citations, check_fields, check_issue_ids, check_page, check_research_status, check_sources,
    check_vectors, has_text, read_ledger, review_issue_ids,
)


PREFIX = "lichuan_tl57_rs485"
ROW_FIELDS = {
    "parameter", "address", "address_hex", "source_id", "pdf_pages", "extracted_cells", "name_en",
    "word_width_bits", "default", "value_range", "units", "semantic_type", "access_evidence",
    "implementation", "hardware", "issue_ids",
}
SUPPLEMENTARY_FIELDS = {
    "semantic_sources", "semantic_note", "definition", "values", "allowed_values", "documented_values",
    "default_source", "default_sources", "pair_start", "pair_order", "range_note",
}
TYPE_LIMITS = {
    None: (-32768, 65535),  # Signedness unresolved for a single word.
    "unsigned_16": (0, 65535),
    "signed_16": (-32768, 32767),
    "signed_32_bit_pair": (-2147483648, 2147483647),
}


def check_range(bounds, minimum, maximum):
    if (not isinstance(bounds, list) or len(bounds) != 2 or any(type(n) is not int for n in bounds)
            or not minimum <= bounds[0] <= bounds[1] <= maximum):
        raise ValueError(f"invalid numeric range: {bounds}")


def check_values(values, minimum, maximum):
    if (not isinstance(values, list) or not values
            or any(type(n) is not int or not minimum <= n <= maximum for n in values)
            or len(values) != len(set(values))):
        raise ValueError(f"invalid value list: {values}")


def check_definition(name, definition, by_id, issues):
    is_bits = name in ("status_bits", "control_bits")
    field = "bits" if is_bits else "values"
    check_fields(definition, {field, "sources"}, {"printed_range", "issue_ids", "note", "host_allowed_values"}, name)
    if "note" in definition and not has_text(definition["note"]):
        raise ValueError(f"invalid definition note: {name}")
    check_citations(definition.get("sources"), by_id)
    if "issue_ids" in definition:
        check_issue_ids(definition["issue_ids"], issues)
    mapping = definition.get(field)
    if not isinstance(mapping, dict) or not mapping:
        raise ValueError(f"missing {field} in definition {name}")
    codes = set()
    maximum = 15 if is_bits else 65535
    for key, value in mapping.items():
        if not re.fullmatch(r"0|[1-9][0-9]*|0x[0-9a-fA-F]+", key):
            raise ValueError(f"invalid numeric key in {name}: {key}")
        code = int(key, 0)
        if code > maximum or code in codes:
            raise ValueError(f"duplicate or out-of-range key in {name}: {key}")
        codes.add(code)
        if name == "software_baud":
            if type(value) is not int or value <= 0:
                raise ValueError("invalid baud value")
        elif not has_text(value):
            raise ValueError(f"invalid definition label: {name}")
    if "printed_range" in definition:
        check_range(definition["printed_range"], 0, maximum)
    if "host_allowed_values" in definition:
        allowed = definition["host_allowed_values"]
        check_values(allowed, 0, maximum)
        if not codes.issuperset(allowed):
            raise ValueError(f"undocumented host code in {name}")


def check_row_metadata(row, definitions, by_id, issues):
    check_fields(row, ROW_FIELDS, SUPPLEMENTARY_FIELDS, "TL register")
    if not has_text(row["parameter"]) or not has_text(row["access_evidence"]):
        raise ValueError("invalid register parameter or access evidence")
    if row["units"] is not None and not has_text(row["units"]):
        raise ValueError("invalid register units")
    cells = row["extracted_cells"]
    if not isinstance(cells, list) or not cells or any(c is not None and not isinstance(c, str) for c in cells):
        raise ValueError("invalid extracted table cells")
    check_issue_ids(row["issue_ids"], issues)
    check_research_status(row)
    if "semantic_sources" in row:
        check_citations(row["semantic_sources"], by_id)
    semantic_type = row["semantic_type"]
    if (type(row["word_width_bits"]) is not int or row["word_width_bits"] != 16
            or (semantic_type is not None and not isinstance(semantic_type, str))
            or semantic_type not in TYPE_LIMITS):
        raise ValueError("invalid register width or semantic type")
    for field in ("semantic_note", "range_note"):
        if field in row and not has_text(row[field]):
            raise ValueError(f"invalid {field}")
    minimum, maximum = TYPE_LIMITS[semantic_type]
    bounds = row["value_range"]
    if bounds is not None:
        check_range(bounds, minimum, maximum)
    lower, upper = bounds if bounds is not None else (minimum, maximum)
    if "documented_values" in row:
        check_values(row["documented_values"], minimum, maximum)
    if "allowed_values" in row:
        allowed = row["allowed_values"]
        check_values(allowed, lower, upper)
        if "documented_values" in row and not set(allowed).issubset(row["documented_values"]):
            raise ValueError("allowed values include an undocumented code")
    default = row["default"]
    if default is not None:
        if type(default) is not int or not lower <= default <= upper:
            raise ValueError("invalid documented default")
        check_citations(row.get("default_sources"), by_id)
        if row.get("default_source") != row["default_sources"][0]:
            raise ValueError("primary default source differs from first citation")
        check_citations([row["default_source"]], by_id)
    elif "default_source" in row or "default_sources" in row:
        raise ValueError("default citation without a documented default")
    if "definition" in row and row["definition"] not in definitions:
        raise ValueError("unknown register definition")
    if "values" in row and row["values"] != definitions.get(row.get("definition"), {}).get("values"):
        raise ValueError("register values differ from named definition")


def check_registers(ledger, by_id, issues):
    definitions = ledger["definitions"]
    for name, definition in definitions.items():
        check_definition(name, definition, by_id, issues)
    rows = ledger["registers"]
    by_address = {r["address"]: r for r in rows}
    addresses = set(by_address)
    if len(rows) != 203 or len(addresses) != 203:
        raise ValueError("expected 203 distinct documented register words")
    gaps = ledger["missing_addresses_through_0x0119"]
    if (gaps != [a for a in range(282) if a not in addresses]
            or any(type(address) is not int for address in gaps)):
        raise ValueError("gap ledger differs")
    for row in rows:
        check_row_metadata(row, definitions, by_id, issues)
        if (type(row["address"]) is not int or not 0 <= row["address"] <= 0x0119
                or row["address_hex"] != f"0x{row['address']:04X}" or not has_text(row["name_en"])
                or row["source_id"] != "TL-USER"):
            raise ValueError("invalid register transcription")
        if not row["pdf_pages"] or any(p not in range(15, 24) for p in row["pdf_pages"]):
            raise ValueError("invalid register-table page")
        for page in row["pdf_pages"]:
            check_page(row["source_id"], page, by_id)
        if row["semantic_type"] == "signed_32_bit_pair":
            start = row.get("pair_start")
            if (type(start) is not int or row.get("pair_order") != "high_word_first"
                    or row["address"] not in (start, start + 1)
                    or any(by_address.get(a, {}).get("pair_start") != start for a in (start, start + 1))):
                raise ValueError("incomplete or inconsistent documented pair")
        elif "pair_start" in row or "pair_order" in row:
            raise ValueError("pair metadata on a single word")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Offline check (also the default)")
    parser.add_argument("--download-missing", action="store_true")
    parser.add_argument("--extract", action="store_true")
    args = parser.parse_args()
    if args.check and (args.download_missing or args.extract):
        parser.error("--check cannot be combined with --download-missing or --extract")
    records = read_ledger(PREFIX, "sources")["references"]
    by_id = check_sources(records, 4, args.download_missing, args.extract)
    issues = review_issue_ids("14_lichuan_tl57_rs485.md", "TL")
    check_registers(read_ledger(PREFIX, "registers"), by_id, issues)
    vectors = read_ledger(PREFIX, "vectors")["vectors"]
    check_vectors(vectors, by_id, 53, "WIRE_VALID_REVIEW_SEMANTICS", "REJECT_PUBLISHED_FRAME")
    for vector in vectors:
        check_issue_ids(vector["issue_ids"], issues)
        check_research_status(vector, implementation=False)
    models = read_ledger(PREFIX, "models")["models"]
    if len(models) != 6 or len({m["model"] for m in models}) != 6:
        raise ValueError("expected six RS485 model candidates")
    for model in models:
        check_issue_ids(model["issue_ids"], issues)
        check_research_status(model)
        if model["source_id"] not in by_id:
            raise ValueError("unknown model source")
    print(f"PASS: 4 preserved sources/extracts, 203 register words, {len(vectors)} frame checks, 6 model candidates; no hardware I/O")


if __name__ == "__main__":
    main()
