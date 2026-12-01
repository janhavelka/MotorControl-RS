"""Verify the preserved LC57BK-R research bundle; optionally restore/extract PDFs.

Offline by default. --download-missing retrieves only missing manifest entries,
checks their pinned bytes before writing, and never replaces an existing file.
--extract regenerates page-indexed search aids; original PDFs remain authoritative.
This is a documentation tool, not a drive implementation or serial test program.
"""

import argparse

from _lichuan_reference_tools import (
    VECTOR_FIELDS, check_fields, check_issue_ids, check_page, check_research_status, check_sources,
    check_vectors, has_text, read_ledger, review_issue_ids,
)
from _lichuan_sources import ORIGINALS


PREFIX = "lichuan_lc57bk_rs485"
ROW_FIELDS = {
    "parameter", "address", "name_and_description", "range", "default", "access", "pdf_pages",
    "address_hex", "name_en", "source", "implementation", "hardware", "issues",
}


def check_registers(ledger, by_id, issues):
    rows = ledger["registers"]
    if (type(ledger["register_count"]) is not int or ledger["register_count"] != 127
            or len(rows) != 127 or len({r["address"] for r in rows}) != 127):
        raise ValueError("expected the 127 distinct parameter-table addresses")
    for row in rows:
        check_fields(row, ROW_FIELDS, {"interpretation_note", "semantic_notes"}, "LC register")
        if not all(has_text(row[field]) for field in ("parameter", "range", "name_en", "name_and_description")):
            raise ValueError("invalid parameter table text")
        check_issue_ids(row["issues"], issues)
        check_research_status(row)
        if (type(row["address"]) is not int or not 0 <= row["address"] <= 0xFFFF
                or row["address_hex"] != f"0x{row['address']:04X}" or row["access"] not in ("R", "RW")
                or row["source"] != "LC-USER"):
            raise ValueError(f"invalid extracted row: {row['parameter']}")
        if not row["pdf_pages"] or any(page not in range(6, 11) for page in row["pdf_pages"]):
            raise ValueError("missing parameter-table provenance")
        for page in row["pdf_pages"]:
            check_page(row["source"], page, by_id)
        if row["default"] is not None:
            raise ValueError("LC parameter-table defaults are blank")
        if "interpretation_note" in row and not has_text(row["interpretation_note"]):
            raise ValueError("invalid interpretation note")
        if "semantic_notes" in row:
            notes = row["semantic_notes"]
            if not isinstance(notes, list) or not notes:
                raise ValueError("missing semantic notes")
            for note in notes:
                if (not isinstance(note, dict) or note.keys() != {"source", "pdf_page", "text"}
                        or not has_text(note["text"])):
                    raise ValueError("invalid semantic note")
                check_page(note["source"], note["pdf_page"], by_id)


def check_published_vectors(vectors, by_id):
    fields = VECTOR_FIELDS | {"bytes", "source", "pdf_page", "note"}
    for vector in vectors:
        check_fields(vector, fields, set(), "LC frame")
        if not has_text(vector["note"]):
            raise ValueError("invalid LC frame note")
    check_vectors(vectors, by_id, 21, "CRC_VALID_DOCUMENT_EXAMPLE_NOT_HARDWARE_EVIDENCE", "REJECT_PUBLISHED_BYTES")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Offline verification (also the default)")
    parser.add_argument("--download-missing", action="store_true")
    parser.add_argument("--extract", action="store_true")
    args = parser.parse_args()
    if args.check and (args.download_missing or args.extract):
        parser.error("--check cannot be combined with --download-missing or --extract")
    records = read_ledger(PREFIX, "sources")["references"]
    by_id = check_sources(records, ORIGINALS[PREFIX], args.download_missing, args.extract)
    issues = review_issue_ids("13_lichuan_lc57bk_rs485.md", "LC")
    check_registers(read_ledger(PREFIX, "registers"), by_id, issues)
    vectors = read_ledger(PREFIX, "vectors")["vectors"]
    check_published_vectors(vectors, by_id)
    model_ledger = read_ledger(PREFIX, "models")
    models = model_ledger["models"]
    if len(models) != 8 or len({m["model"] for m in models}) != 8:
        raise ValueError("expected eight RS485 model candidates")
    for model in models:
        check_issue_ids(model["issue_ids"], issues)
        check_research_status(model)
    for candidate in model_ledger["manufacturer_candidates"]:
        if candidate["source"] != "LC-PRODUCT":
            raise ValueError("manufacturer candidate must cite the LC product snapshot")
    print(f"PASS: {len(records)} preserved sources/extracts, 127 parameter rows, {len(vectors)} frame checks, 8 model candidates; no hardware I/O")


if __name__ == "__main__":
    main()
