"""Offline regressions for source restoration and research-vector validation."""

import copy
import builtins
import hashlib
from pathlib import Path
import sys
import subprocess
import tempfile
import unittest
from unittest.mock import Mock, patch

import fitz

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import _lichuan_reference_tools as checker
import check_tl57_operations as tl57_operations
import prepare_lichuan_references as lc57
import prepare_lichuan_tl57_references as tl57


class SourceChecks(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.docs = Path(directory.name)
        docs_patch = patch.object(checker, "DOCS", self.docs)
        docs_patch.start()
        self.addCleanup(docs_patch.stop)
        with fitz.open() as pdf:
            for text in ("First source page", "Second source page"):
                page = pdf.new_page()
                page.insert_text((40, 40), text)
            self.data = pdf.tobytes()
        self.record = {
            "id": "MANUAL", "path": "vendor/manual.pdf", "format": "pdf", "pages": 2,
            "bytes": len(self.data), "sha256": hashlib.sha256(self.data).hexdigest(),
            "url": "https://origin.invalid/manual.pdf",
            "resolved_url": "https://cdn.invalid/manual.pdf?expired_signature=1",
            "referer": "https://origin.invalid/",
            "text_extract": "pdf-extracted-md/manual.md",
        }
        self.path = self.docs / self.record["path"]
        self.originals = {self.record["path"]: self.record["id"]}
        checker.check_extract(self.record, self.data, regenerate=True)

    def write_snapshot(self):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self.path.write_bytes(self.data)

    def test_restore_uses_stable_origin_and_preserves_existing_snapshot(self):
        response = Mock(content=self.data)
        with patch("requests.get", return_value=response) as get:
            checker.check_sources([self.record], self.originals, download_missing=True)
            self.assertEqual(get.call_args.args[0], self.record["url"])
            self.assertEqual(self.path.read_bytes(), self.data)
            get.reset_mock()
            checker.check_sources([self.record], self.originals, download_missing=True)
            get.assert_not_called()

    def test_changed_download_is_never_saved(self):
        with patch("requests.get", return_value=Mock(content=b"changed")):
            with self.assertRaisesRegex(ValueError, "snapshot differs"):
                checker.check_sources([self.record], self.originals, download_missing=True)
        self.assertFalse(self.path.exists())

    def test_changed_existing_file_is_not_replaced(self):
        self.write_snapshot()
        self.path.write_bytes(b"changed existing snapshot")
        with patch("requests.get") as get:
            with self.assertRaisesRegex(ValueError, "snapshot differs"):
                checker.check_sources([self.record], self.originals, download_missing=True)
            get.assert_not_called()
        self.assertEqual(self.path.read_bytes(), b"changed existing snapshot")

    def test_incorrect_pdf_page_count_rejected(self):
        self.write_snapshot()
        self.record["pages"] = 1
        with self.assertRaisesRegex(ValueError, "page count differs"):
            checker.check_sources([self.record], self.originals)

    def test_bundle_requires_the_original_identity_format_and_extract(self):
        self.write_snapshot()
        for field, value in (("id", "OTHER"), ("format", "html"), ("text_extract", None),
                             ("text_extract", "pdf-extracted-md/other.md")):
            changed = dict(self.record)
            if value is None:
                del changed[field]
            else:
                changed[field] = value
            with self.subTest(field=field, value=value), self.assertRaisesRegex(ValueError, "expected"):
                checker.check_sources([changed], self.originals)

    def test_bundle_rejects_bad_html_even_when_hash_matches(self):
        data = b"<script>invalid product snapshot</script>"
        path = self.docs / "product.html"
        path.write_bytes(data)
        record = {"id": "PRODUCT", "format": "html", "path": path.name,
                  "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}
        with self.assertRaisesRegex(ValueError, "HTML signature"):
            checker.check_sources([record], {path.name: "PRODUCT"})

    def test_offline_sources_do_not_require_requests(self):
        self.write_snapshot()
        original_import = builtins.__import__

        def without_requests(name, *args, **kwargs):
            if name == "requests":
                raise ImportError("downloads unavailable")
            return original_import(name, *args, **kwargs)

        with patch("builtins.__import__", side_effect=without_requests):
            checker.check_sources([self.record], self.originals)

    def test_extract_rejects_missing_pages_labels_and_changed_text(self):
        self.write_snapshot()
        destination = self.docs / self.record["text_extract"]
        expected = destination.read_text(encoding="utf-8")
        for broken in ("", expected.replace("# manual.pdf", "# another.pdf"), "Unsupported source claim\n" + expected,
                       expected.split("## PDF page 2")[0],
                       expected.replace("## PDF page 2", "## PDF page 3"),
                       expected.replace("First source page", "Invented source page")):
            with self.subTest(broken=broken):
                destination.write_text(broken, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "extract pages/text differ"):
                    checker.check_sources([self.record], self.originals)
                self.assertEqual(self.path.read_bytes(), self.data)
                self.assertEqual(destination.read_text(encoding="utf-8"), broken)
        # Platform newline conversion is not evidence corruption.
        destination.write_bytes(expected.replace("\n", "\r\n").encode("utf-8"))
        checker.check_sources([self.record], self.originals)

    def test_extract_cannot_overwrite_an_original(self):
        self.write_snapshot()
        self.record["text_extract"] = self.record["path"]
        with self.assertRaisesRegex(ValueError, "overlap"):
            checker.check_sources([self.record], self.originals, extract=True)
        self.assertEqual(self.path.read_bytes(), self.data)

    def test_regeneration_preserves_tl_notice_and_page_whitespace(self):
        self.record["id"] = "TL-USER"
        checker.check_extract(self.record, self.data, regenerate=True)
        extract = (self.docs / self.record["text_extract"]).read_text(encoding="utf-8")
        with fitz.open(stream=self.data, filetype="pdf") as pdf:
            first, second = [page.get_text(sort=True) for page in pdf]
        self.assertEqual(extract, "# manual.pdf\n\nPhysical PDF pages start at 1. "
                         "Search aid only; original tables and figures are authoritative.\n\n\n"
                         f"## PDF page 1\n\n{first}\n\n## PDF page 2\n\n{second}")

    def test_paths_cannot_escape_docs(self):
        self.record["path"] = "../outside.pdf"
        with self.assertRaisesRegex(ValueError, "escapes docs"):
            checker.check_sources([self.record], self.originals, download_missing=True)

    def test_duplicate_source_ids_and_path_aliases_are_rejected(self):
        for field, value in (("id", "MANUAL"), ("path", "vendor/../vendor/manual.pdf")):
            second = dict(self.record, id="SECOND", path="vendor/second.pdf")
            second[field] = value
            with self.subTest(field=field):
                with self.assertRaisesRegex(ValueError, "distinct original"):
                    checker.check_sources([self.record, second], {**self.originals, "vendor/second.pdf": "SECOND"})


class VectorChecks(unittest.TestCase):
    by_id = {"MANUAL": {"format": "pdf", "pages": 20}}

    def vector(self, payload="01 06 03 F0 00 01", shape="fc06"):
        data = bytes.fromhex(payload)
        crc = checker.crc16(data)
        return {"id": "VECTOR", "published_hex": (data + crc).hex(" ").upper(),
                "calculated_crc_hex": crc.hex(" ").upper(), "crc_matches": True,
                "shape": shape, "bytes": len(data) + 2, "disposition": "VALID",
                "source": "MANUAL", "pdf_page": 15}

    def check(self, vectors):
        checker.check_vectors(vectors, self.by_id, len(vectors), "VALID", "REJECT")

    def test_known_crc_and_valid_shapes(self):
        self.assertEqual(checker.crc16(b"123456789"), bytes.fromhex("37 4B"))
        for payload, shape in (("01 03 00 04 00 01", "fc03_request"),
                               ("01 03 02 00 01", "fc03_reply"),
                               ("01 06 03 F0 00 01", "fc06"),
                               ("01 10 26 01 00 02 04 75 30 00 00", "fc10_request"),
                               ("01 10 26 01 00 02", "fc10_reply"),
                               ("01 83 02", "exception")):
            with self.subTest(shape=shape):
                self.check([self.vector(payload, shape)])

    def test_crc_valid_malformed_shapes_cannot_be_accepted(self):
        cases = (("01 03 00 04 00 00", "fc03_request"),
                 ("01 03 00", "fc03_reply"), ("01 03 01 00", "fc03_reply"),
                 ("01 06 03 F0 00", "fc06"),
                 ("01 03 03 F0 00 01", "fc06"),
                 ("01 10 26 01 00 00 00", "fc10_request"),
                 ("01 10 26 01 00 02 02 00 00", "fc10_request"),
                 ("01 10 26 01 00 00", "fc10_reply"),
                 ("01 06 04", "invalid_exception"))
        for payload, shape in cases:
            with self.subTest(payload=payload, shape=shape):
                vector = self.vector(payload, shape)
                with self.assertRaisesRegex(ValueError, "disposition"):
                    self.check([vector])
                vector["disposition"] = "REJECT"
                self.check([vector])

    def test_published_bad_crc_retained_only_with_explicit_rejection(self):
        vector = self.vector("01 06 04", "invalid_exception")
        vector.update(published_hex="01 06 04 10 00", crc_matches=False, disposition="REJECT")
        self.check([vector])
        vector["disposition"] = "VALID"
        with self.assertRaisesRegex(ValueError, "disposition"):
            self.check([vector])

    def test_address_and_quantity_bounds_preserve_raw_exception_codes(self):
        for payload, shape in (("F8 06 00 01 00 01", "fc06"),
                               ("00 03 00 01 00 01", "fc03_request"),
                               ("00 83 02", "exception"),
                               ("00 10 00 01 00 01", "fc10_reply"),
                               ("01 03 00 01 00 7E", "fc03_request"),
                               ("01 10 00 01 00 7C", "fc10_reply"),
                               ("01 10 00 01 00 7C F8 " + "00 " * 248, "fc10_request")):
            with self.subTest(payload=payload[:25], shape=shape):
                with self.assertRaisesRegex(ValueError, "disposition"):
                    self.check([self.vector(payload, shape)])
        for payload, shape in (("F7 03 00 00 00 7D", "fc03_request"),
                               ("01 10 00 00 00 7B", "fc10_reply"),
                               ("00 06 00 01 00 01", "fc06"),
                               ("01 83 05", "exception"),
                               ("01 83 FF", "exception")):
            with self.subTest(payload=payload, shape=shape):
                self.check([self.vector(payload, shape)])


    def test_byte_count_unknown_shape_and_invented_disposition_rejected(self):
        for key, value in (("bytes", 9), ("shape", "unknown"), ("disposition", "HARDWARE_PROVEN"),
                           ("shape_valid", False), ("crc_matches", False)):
            with self.subTest(key=key):
                vector = self.vector()
                vector[key] = value
                with self.assertRaises(ValueError):
                    self.check([vector])

    def test_duplicate_vector_ids_and_byte_equivalent_frames_rejected(self):
        original = self.vector()
        changed = self.vector("01 06 03 F1 00 01")
        with self.assertRaisesRegex(ValueError, "distinct published"):
            self.check([original, changed])
        changed = copy.deepcopy(original)
        changed.update(id="SECOND", published_hex=original["published_hex"].lower().replace(" ", ""))
        with self.assertRaisesRegex(ValueError, "distinct published"):
            self.check([original, changed])

    def test_missing_or_invalid_provenance_rejected_in_both_schemas(self):
        for edits in ({"source": "UNKNOWN"}, {"pdf_page": 21}, {"sources": []},
                      {"sources": [{"source_id": "MANUAL", "pdf_page": 0}]}):
            with self.subTest(edits=edits):
                vector = self.vector()
                vector.update(edits)
                with self.assertRaises(ValueError):
                    self.check([vector])


class FamilyLedgerChecks(unittest.TestCase):
    def setUp(self):
        self.tl = checker.read_ledger(tl57.PREFIX, "registers")
        self.tl_sources = self.sources(tl57.PREFIX)
        self.tl_issues = checker.review_issue_ids("14_lichuan_tl57_rs485.md", "TL")

    @staticmethod
    def sources(prefix):
        return {r["id"]: r for r in checker.read_ledger(prefix, "sources")["references"]}

    def check_tl(self):
        tl57.check_registers(self.tl, self.tl_sources, self.tl_issues)

    def test_tl_gap_and_pair_membership(self):
        self.tl["missing_addresses_through_0x0119"].pop()
        with self.assertRaisesRegex(ValueError, "gap"):
            self.check_tl()
        self.tl = checker.read_ledger(tl57.PREFIX, "registers")
        member = next(r for r in self.tl["registers"] if r.get("pair_start") == r["address"] - 1)
        del member["pair_start"]
        with self.assertRaisesRegex(ValueError, "pair"):
            self.check_tl()

    def test_tl_semantic_and_default_citations(self):
        rows = self.tl["registers"]
        semantic = next(r for r in rows if "semantic_sources" in r)["semantic_sources"]
        defaults = next(r for r in rows if len(r.get("default_sources", [])) > 1)
        for citation, changes in (
                (semantic[0], {"pdf_page": 0}), (semantic[0], {"source_id": "TL-WEB"}),
                (defaults["default_source"], {"source_id": "TYPO"}),
                (defaults["default_sources"][-1], {"pdf_page": True}),
                (defaults["default_sources"][-1], {"source_id": "TYPO"})):
            with self.subTest(changes=changes), patch.dict(citation, changes):
                with self.assertRaisesRegex(ValueError, "PDF provenance|primary default"):
                    self.check_tl()
        with patch.dict(defaults, default_sources=[]):
            with self.assertRaisesRegex(ValueError, "missing PDF"):
                self.check_tl()

    def test_tl_definitions_and_ranges(self):
        definitions = self.tl["definitions"]
        output = definitions["output_functions"]
        rows = self.tl["registers"]
        subdivision = next(row for row in rows if row["address"] == 0x0023)
        home_method = next(row for row in rows if "documented_values" in row)
        # Documented code 11 and host code 10 both exceed the printed upper bound 3.
        self.assertIn("11", output["values"])
        self.assertIn(10, output["host_allowed_values"])
        self.assertEqual(output["printed_range"], [0, 3])
        self.check_tl()
        for mapping, changes in (
                (output, {"printed_range": [3, 0]}), (output, {"printed_range": ["0", 3]}),
                (output, {"host_allowed_values": [7]}), (output, {"note": 1}),
                (output["sources"][0], {"pdf_page": 100}),
                (output, {"issue_ids": ["LC-D04"]}), (output["values"], {"1": 123}),
                (definitions["status_bits"]["bits"], {"16": "out_of_word"}),
                (definitions["auxiliary_commands"]["values"], {"65536": "out_of_word"}),
                (definitions["software_baud"]["values"], {"0": True}),
                (rows[0], {"definition": "typo"}), (rows[0], {"value_range": [0, 65536]}),
                (rows[0], {"word_width_bits": 16.0}), (rows[0], {"semantic_source": []}),
                (subdivision, {"default": 1}), (home_method, {"allowed_values": [19]}),
                (home_method, {"allowed_values": [60000]})):
            with self.subTest(changes=changes), patch.dict(mapping, changes):
                with self.assertRaises(ValueError):
                    self.check_tl()

    def test_family_status_and_issue_references(self):
        for family, review, prefix, field in (
                (tl57, "14_lichuan_tl57_rs485.md", "TL", "issue_ids"),
                (lc57, "13_lichuan_lc57bk_rs485.md", "LC", "issues")):
            ledger = checker.read_ledger(family.PREFIX, "registers")
            sources = self.sources(family.PREFIX)
            issues = checker.review_issue_ids(review, prefix)
            for changes, error in (({"hardware": "PASS"}, "hardware"),
                                   ({"implementation": "NOT_TESTED"}, "implementation"),
                                   ({field: [f"{prefix}-D99"]}, "issue IDs")):
                with self.subTest(family=prefix, changes=changes), patch.dict(ledger["registers"][0], changes):
                    with self.assertRaisesRegex(ValueError, error):
                        family.check_registers(ledger, sources, issues)

    def test_lc_semantic_notes_and_defaults(self):
        ledger = checker.read_ledger(lc57.PREFIX, "registers")
        sources = self.sources(lc57.PREFIX)
        issues = checker.review_issue_ids("13_lichuan_lc57bk_rs485.md", "LC")
        row = next(r for r in ledger["registers"] if "semantic_notes" in r)
        for mapping, changes in ((row, {"default": 0}), (row, {"semantic_source": []}),
                                 (row, {"range": [0, 1]}),
                                 (row["semantic_notes"][0], {"source": "LC-PRODUCT"}),
                                 (row["semantic_notes"][0], {"pdf_page": 999}),
                                 (row["semantic_notes"][0], {"text": ""})):
            with self.subTest(changes=changes), patch.dict(mapping, changes):
                with self.assertRaises(ValueError):
                    lc57.check_registers(ledger, sources, issues)

    def test_tl_transcribed_cells_and_units_have_their_original_types(self):
        row = self.tl["registers"][0]
        for field, value in (("parameter", 123), ("access_evidence", False),
                             ("units", []), ("extracted_cells", [1])):
            with self.subTest(field=field), patch.dict(row, {field: value}), self.assertRaises(ValueError):
                self.check_tl()

    def test_tl_output_policy_keeps_the_published_conflict(self):
        output = self.tl["definitions"]["output_functions"]
        allowed = output["host_allowed_values"]
        for changes in ({"host_allowed_values": allowed + [11]}, {"printed_range": [0, 11]},
                        {"issue_ids": []}):
            with self.subTest(changes=changes), patch.dict(output, changes), self.assertRaisesRegex(ValueError, "TL-D04"):
                self.check_tl()
        del output["host_allowed_values"]
        with self.assertRaisesRegex(ValueError, "TL-D04"):
            self.check_tl()

    def test_tl_defaults_and_local_values_agree_with_their_codebooks(self):
        rows = {r["address"]: r for r in self.tl["registers"]}
        for address in (0x11, 0x1C):
            with self.subTest(address=address), patch.dict(rows[address], default=7):
                with self.assertRaisesRegex(ValueError, "documented selector"):
                    self.check_tl()
            other = "output_functions" if address == 0x11 else "input_functions"
            with self.subTest(address=address), patch.dict(rows[address], definition=other):
                with self.assertRaisesRegex(ValueError, "selector requires"):
                    self.check_tl()
                del rows[address]["definition"]
                with self.assertRaisesRegex(ValueError, "selector requires"):
                    self.check_tl()
        # A printed default is independent from host admission of a selector.
        with patch.dict(rows[0x1C], default=11):
            self.check_tl()
        with patch.dict(rows[0x28]["values"], {"0": 115200.0}):
            with self.assertRaisesRegex(ValueError, "named definition"):
                self.check_tl()
        with patch.dict(rows[0x4], {"values": None}):
            with self.assertRaisesRegex(ValueError, "named definition"):
                self.check_tl()
        with patch.dict(rows[0x40], default=19):
            with self.assertRaisesRegex(ValueError, "documented values"):
                self.check_tl()

    def test_tl_pairs_and_supplementary_notes_preserve_their_evidence(self):
        rows = self.tl["registers"]
        member = next(r for r in rows if r.get("pair_start") == r["address"] - 1)
        for changes in ({"value_range": [0, 1]}, {"units": "rpm"}):
            with self.subTest(changes=changes), patch.dict(member, changes), self.assertRaisesRegex(ValueError, "pair"):
                self.check_tl()
        high = next(r for r in rows if r["address"] == member["pair_start"])
        with patch.dict(member, name_en=high["name_en"]), self.assertRaisesRegex(ValueError, "pair names"):
            self.check_tl()
        with patch.dict(member, access_evidence="FULLY_QUALIFIED"), self.assertRaisesRegex(ValueError, "access evidence"):
            self.check_tl()
        note = next(r for r in rows if "semantic_note" in r)
        del note["semantic_sources"]
        with self.assertRaisesRegex(ValueError, "PDF citations"):
            self.check_tl()

    def test_lc_register_count_is_an_integer(self):
        ledger = checker.read_ledger(lc57.PREFIX, "registers")
        ledger["register_count"] = 127.0
        with self.assertRaisesRegex(ValueError, "127"):
            lc57.check_registers(ledger, self.sources(lc57.PREFIX),
                                 checker.review_issue_ids("13_lichuan_lc57bk_rs485.md", "LC"))


class ResearchSchemaChecks(unittest.TestCase):
    def test_duplicate_fields_and_unqualified_status_claims(self):
        with tempfile.TemporaryDirectory() as directory:
            docs = Path(directory)
            path = docs / "reference" / "test_registers.json"
            path.parent.mkdir()
            for record, error in (
                    ('{"hardware": "PASS", "hardware": "NOT_TESTED"}', "duplicate JSON field"),
                    ('{"pdf_page": 2, "pdf_page": 3}', "duplicate JSON field"),
                    ('{"hardware": "PASS"}', "hardware status"),
                    ('{"implementation": "IMPLEMENTED"}', "implementation status")):
                path.write_text('{"schema_version": 1, "supplement": ' + record + '}', encoding="utf-8")
                with self.subTest(record=record), patch.object(checker, "DOCS", docs), self.assertRaisesRegex(ValueError, error):
                    checker.read_ledger("test", "registers")

    def test_family_frames_require_their_own_fields_and_evidence_types(self):
        for family in (lc57, tl57):
            vectors = checker.read_ledger(family.PREFIX, "vectors")["vectors"]
            sources = FamilyLedgerChecks.sources(family.PREFIX)
            if family is tl57:
                args = (sources, checker.review_issue_ids("14_lichuan_tl57_rs485.md", "TL"))
                cases = (("source", "LC-USER"), ("shape_valid", 1), ("crc_matches", 1), ("hardware", "PASS"))
                required = "shape_valid"
            else:
                args = (sources,)
                cases = (("sources", [{"source_id": "LC-OP", "pdf_page": 1}]), ("bytes", 8.0), ("crc_matches", 1))
                required = "bytes"
            for field, value in cases:
                with self.subTest(family=family.PREFIX, field=field), patch.dict(vectors[0], {field: value}):
                    with self.assertRaises(ValueError):
                        family.check_published_vectors(vectors, *args)
            del vectors[0][required]
            with self.subTest(missing=required), self.assertRaises(ValueError):
                family.check_published_vectors(vectors, *args)


class Tl57OperationPolicyChecks(unittest.TestCase):
    def setUp(self):
        self.ledger = tl57.read_operations()
        self.registers = checker.read_ledger(tl57.PREFIX, "registers")
        self.vectors = checker.read_ledger(tl57.PREFIX, "vectors")["vectors"]
        self.sources = FamilyLedgerChecks.sources(tl57.PREFIX)
        self.issues = checker.review_issue_ids("14_lichuan_tl57_rs485.md", "TL")

    def check(self, ledger):
        return tl57.check_operations(ledger, self.registers, self.vectors, self.sources, self.issues)

    def test_complete_source_join_and_typed_pair_policy(self):
        self.assertEqual(self.check(self.ledger),
                         {"IMPLEMENTED": 37, "UNRESOLVED": 6, "UNSUPPORTED": 7})
        # Stage 12 closeout: the word-level and LED rows have explicit dispositions.
        closed = {o["id"]: o for o in self.ledger["operations"]
                  if o["id"] in ("control_word", "auxiliary_word", "alarm_led")}
        self.assertEqual({k: (o["availability"], o["hardware"], "api" in o) for k, o in closed.items()},
                         {"control_word": ("UNRESOLVED", "NOT_TESTED", False),
                          "auxiliary_word": ("UNSUPPORTED", "NOT_TESTED", False),
                          "alarm_led": ("UNSUPPORTED", "NOT_TESTED", False)})
        for operation in closed.values():
            with self.subTest(operation=operation["id"]), patch.dict(operation, availability="NOT_STARTED"):
                with self.assertRaises(ValueError):
                    self.check(self.ledger)
        scan = next(o for o in self.ledger["operations"] if o["id"] == "bounded_scan")
        self.assertEqual((scan["stage"], scan["availability"], scan["hardware"], scan["api"]["test"]),
                         ("11", "IMPLEMENTED", "NOT_TESTED", "test/tl57_scan_test.cpp"))
        with patch.dict(scan, hardware="PASS"), self.assertRaises(ValueError):
            self.check(self.ledger)
        paths = {o["id"]: o for o in self.ledger["operations"] if o["stage"] == "07"}
        installed = {k: ("IMPLEMENTED", "NOT_TESTED", "test/tl57_settings_test.cpp") for k in
                     ("path_policy", "position_slots", "speed_slots", "position_di_start", "speed_di_start")}
        self.assertEqual({k: (o["availability"], o["hardware"], o.get("api", {}).get("test")) for k, o in paths.items()},
                         dict(installed, polarity_trigger=("UNRESOLVED", "NOT_TESTED", None),
                              direct_serial_path=("UNSUPPORTED", "NOT_TESTED", None)))
        for operation in (paths[k] for k in installed):
            with self.subTest(operation=operation["id"]), patch.dict(operation, hardware="PASS"):
                with self.assertRaises(ValueError):
                    self.check(self.ledger)
        io = {o["id"]: o for o in self.ledger["operations"] if o["stage"] == "09"}
        settings = {k: ("IMPLEMENTED", "NOT_TESTED", "test/tl57_settings_test.cpp") for k in
                    ("input_polarity", "input_functions", "input_filter", "output_polarity", "output_function",
                     "forced_output", "direction_scale")}
        self.assertEqual({k: (o["availability"], o["hardware"], o.get("api", {}).get("test")) for k, o in io.items()},
                         dict(settings, torque_control=("UNSUPPORTED", "NOT_TESTED", None),
                              **{k: ("UNRESOLVED", "NOT_TESTED", None) for k in
                                 ("factory_loop_mode", "factory_encoder_current_hold", "factory_filters_gains")}))
        for operation in (io[k] for k in settings):
            with self.subTest(operation=operation["id"]), patch.dict(operation, hardware="PASS"):
                with self.assertRaises(ValueError):
                    self.check(self.ledger)
        commissioning = {o["id"]: o for o in self.ledger["operations"] if o["stage"] == "10"}
        installed = {k: ("IMPLEMENTED", "NOT_TESTED", "test/tl57_commissioning_test.cpp")
                     for k in ("software_serial", "save")}
        self.assertEqual({k: (o["availability"], o["hardware"], o.get("api", {}).get("test"))
                          for k, o in commissioning.items()},
                         dict(installed, **{k: ("UNSUPPORTED", "NOT_TESTED", None)
                                            for k in ("factory_restore", "physical_dip")}))
        for operation in (commissioning[k] for k in installed):
            with self.subTest(operation=operation["id"]), patch.dict(operation, hardware="PASS"):
                with self.assertRaises(ValueError):
                    self.check(self.ledger)
        # Factory restore is refused before any write; it must not claim an API.
        with patch.dict(commissioning["factory_restore"], availability="IMPLEMENTED"), self.assertRaises(ValueError):
            self.check(self.ledger)
        policy = self.ledger["wire_policy"]
        self.assertIn([176, 48], policy["fc03_runs"])
        self.assertIn([8, 2], policy["typed_pairs"])
        self.assertTrue(any(first <= 9 < first + count for first, count in policy["fc03_runs"]))
        self.assertNotIn([9, 1], policy["typed_pairs"])
        self.assertNotIn([8, 2], policy["fc10_pairs"])
        self.assertEqual(policy["fc10_pairs"][-1], [170, 2])
        self.assertEqual(len(policy["fc06_settings"]), 123)

    def test_ledger_status_lives_on_each_operation(self):
        # A top-level status would contradict the per-operation states.
        self.assertNotIn("evidence_status", self.ledger)
        for implementation in ("NOT_IMPLEMENTED", "IMPLEMENTED"):
            status = {"implementation": implementation, "hardware": "NOT_TESTED"}
            with self.subTest(implementation=implementation), patch.dict(self.ledger, evidence_status=status):
                with self.assertRaisesRegex(ValueError, "TL57 operation ledger"):
                    self.check(self.ledger)

    def test_access_policy_rejects_gaps_pairs_and_side_effect_promotion(self):
        for field, update in (
                ("unicast", [0, 254]), ("fc03_max_words", 100), ("fc03_runs", [[176, 49]]),
                ("typed_pairs", [[8, 1]]), ("fc10_pairs", [[55, 1], [176, 2]]),
                ("fc06_settings", self.ledger["wire_policy"]["fc06_settings"] + [56, 256]),
                ("fc06_outputs", {"31": {"range": [0, 7]}}), ("fc06_actions", {"78": [0, 9], "79": [256]})):
            with self.subTest(field=field), patch.dict(self.ledger["wire_policy"], {field: update}):
                with self.assertRaisesRegex(ValueError, "wire policy"):
                    self.check(self.ledger)

    def test_missing_fields_slots_provenance_and_unproven_status_are_rejected(self):
        for operation, field, update in (
                ("factory_filters_gains", "fields", [265]), ("position_slots", "fields", [85]),
                ("speed_slots", "sources", [{"source_id": "TL-USER", "pdf_page": 13}]),
                ("versions", "sources", [{"source_id": "TL-USER", "pdf_page": 27}]),
                ("versions", "issues", []), ("save", "hardware", "PASS"),
                ("wire_codec", "implementation", "NOT_IMPLEMENTED"),
                ("wire_codec", "hardware", "PASS")):
            item = next(o for o in self.ledger["operations"] if o["id"] == operation)
            with self.subTest(operation=operation, field=field), patch.dict(item, {field: update}):
                with self.assertRaises(ValueError):
                    self.check(self.ledger)
        with patch.dict(self.ledger["fixture_policy"], {"excluded_echoes": []}):
            with self.assertRaisesRegex(ValueError, "fixture"):
                self.check(self.ledger)

    def test_tl57_factory_words_keep_individual_guards(self):
        factory = next(o for o in self.ledger["operations"] if o["id"] == "factory_filters_gains")
        guards = dict(factory["guards"])
        guards.pop("0x0117")
        output = next(o for o in self.ledger["operations"] if o["id"] == "forced_output")
        for item, update in ((factory, {"guards": guards}), (factory, {"guards": dict(factory["guards"], **{"0x0117": " "})}),
                             (output, {"guards": {"0x001F": "not a factory word"}})):
            with self.subTest(operation=item["id"]), patch.dict(item, update):
                with self.assertRaisesRegex(ValueError, "guards"):
                    self.check(self.ledger)
        with patch.dict(factory):
            del factory["guards"]
            with self.assertRaisesRegex(ValueError, "guards"):
                self.check(self.ledger)

    def test_tl57_installed_functions_require_matching_ledger(self):
        header = tl57_operations.ROOT / tl57_operations.CODEC_HEADER
        read_text = Path.read_text

        def extra_function(path, *args, **kwargs):
            source = read_text(path, *args, **kwargs)
            return source + "\nbool unclassifiedTl57Function() noexcept;\n" if path == header else source

        with patch.object(Path, "read_text", extra_function):
            with self.assertRaisesRegex(ValueError, "unclassifiedTl57Function"):
                self.check(self.ledger)
        operation = next(o for o in self.ledger["operations"] if o["id"] == "wire_codec")
        with patch.dict(operation["api"], symbols=operation["api"]["symbols"] + ["absentTl57Symbol"]):
            with self.assertRaisesRegex(ValueError, "absentTl57Symbol"):
                self.check(self.ledger)

    def test_tl57_configuration_observations_do_not_claim_setters(self):
        controls = next(o for o in self.ledger["operations"] if o["id"] == "factory_loop_mode")
        for update in ({"observation": None}, {"implementation": "IMPLEMENTED"}):
            with patch.dict(controls, update), self.assertRaises(ValueError):
                self.check(self.ledger)
        snapshot = next(o for o in self.ledger["operations"] if o["id"] == "configuration_snapshot")
        with patch.dict(snapshot, windows=[[0x0100, 26]]), self.assertRaisesRegex(ValueError, "observation coverage"):
            self.check(self.ledger)

    def test_tl57_codec_tables_detect_drift(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in (tl57_operations.ACCESS, tl57_operations.FIXTURES, tl57_operations.BENCH_ACCESS):
                (root / name).parent.mkdir(parents=True)
            tl57_operations.check_codec_tables(self.ledger, self.vectors, root=root, generate=True)
            for name in (tl57_operations.ACCESS, tl57_operations.FIXTURES, tl57_operations.BENCH_ACCESS):
                tl57_operations.check_codec_tables(self.ledger, self.vectors, root=root)
                path = root / name
                original = path.read_text(encoding="utf-8")
                path.write_text(original + "// drift\n", encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "stale TL57 codec table"):
                    tl57_operations.check_codec_tables(self.ledger, self.vectors, root=root)
                path.write_text(original, encoding="utf-8")


class CommandLineChecks(unittest.TestCase):
    def test_candidate_metadata_cites_the_family_product_snapshot(self):
        for family, group, field, wrong_source in (
                (lc57, "manufacturer_candidates", "source", "LC-USER"),
                (tl57, "models", "source_id", "TL-USER")):
            def read_data(prefix, suffix):
                ledger = checker.read_ledger(prefix, suffix)
                if suffix == "models":
                    ledger[group][0][field] = wrong_source
                return ledger

            with self.subTest(family=family.PREFIX), patch.object(family, "read_ledger", side_effect=read_data):
                with patch.object(sys, "argv", ["checker", "--check"]), self.assertRaisesRegex(ValueError, "product snapshot"):
                    family.main()

    def test_check_rejects_mutating_options_before_loading_sources(self):
        scripts = Path(__file__).resolve().parents[1] / "scripts"
        for name in ("prepare_lichuan_references.py", "prepare_lichuan_tl57_references.py"):
            for option in ("--extract", "--download-missing"):
                with self.subTest(script=name, option=option):
                    result = subprocess.run([sys.executable, str(scripts / name), "--check", option],
                                            capture_output=True, text=True)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn("--check cannot be combined", result.stderr)


if __name__ == "__main__":
    unittest.main()
