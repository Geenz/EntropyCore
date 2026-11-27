"""Regression tests for the description schema validator and isolated CLI."""

import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).with_name("validate_description.py")
SPEC = importlib.util.spec_from_file_location("description_validator", SCRIPT)
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)
SCHEMA_PATH = SCRIPT.parents[2] / "tools" / "entropy-reflect" / "description.schema.json"


class DescriptionSchemaTests(unittest.TestCase):
    def valid(self, schema, value):
        MODULE.check_schema(schema)
        return MODULE.DescriptionValidator(schema).is_valid(value)

    def test_used_assertions(self):
        cases = [
            ({"type": "string", "minLength": 1}, "", False),
            ({"type": "string", "minLength": 1}, "x", True),
            ({"type": "string", "pattern": "^-?[0-9]+$"}, "-2147483648", True),
            ({"type": "string", "pattern": "^-?[0-9]+$"}, "not an integer", False),
            ({"type": "integer"}, 1, True),
            ({"type": "integer"}, True, False),
            ({"type": "integer"}, 1.0, False),
            ({"type": "integer", "minimum": 0, "maximum": 255}, -1, False),
            ({"type": "integer", "minimum": 0, "maximum": 255}, 255, True),
            ({"type": "integer", "minimum": 0, "maximum": 255}, 256, False),
            ({"type": ["null", "string"]}, None, True),
            ({"const": 1}, True, False),
            # Standard JSON equality distinguishes booleans inside containers too;
            # the replaced handwritten engine incorrectly treated [True] as [1].
            ({"const": [True]}, [1], False),
            ({"enum": [{"flag": True}]}, {"flag": 1}, False),
            ({"enum": [False, "a"]}, 0, False),
            ({"properties": {"a": {"type": "string"}}, "required": ["a"], "additionalProperties": False}, {"a": "yes"}, True),
            ({"properties": {"a": True}, "additionalProperties": False}, {"extra": 1}, False),
            ({"items": {"type": "string"}}, ["a", 1], False),
            ({"propertyNames": {"enum": ["a"]}}, {"b": 1}, False),
            ({"allOf": [{"type": "integer"}, {"const": 2}]}, 1, False),
            ({"anyOf": [{"const": 1}, {"const": 2}]}, 2, True),
            ({"oneOf": [{"type": "number"}, {"type": "integer"}]}, 1, False),
            ({"if": {"const": 1}, "then": False, "else": True}, 1, False),
            ({"if": {"const": 1}, "then": False, "else": True}, 2, True),
            ({"$defs": {"a/b~": {"type": "string"}}, "$ref": "#/$defs/a~1b~0"}, "yes", True),
        ]
        for schema, value, expected in cases:
            with self.subTest(schema=schema, value=value):
                self.assertEqual(self.valid(schema, value), expected)

    def test_recursive_references_and_ref_siblings(self):
        schema = {"$defs": {"node": {"anyOf": [{"type": "null"}, {"type": "object", "properties": {"next": {"$ref": "#/$defs/node"}}, "required": ["next"]}]}}, "$ref": "#/$defs/node"}
        self.assertTrue(self.valid(schema, {"next": {"next": None}}))
        self.assertFalse(self.valid(schema, {"next": 3}))
        self.assertFalse(self.valid({"$defs": {"string": {"type": "string"}}, "$ref": "#/$defs/string", "const": "yes"}, "no"))

    def test_guard_rejects_typos_in_unused_schema_branches(self):
        for schema in [
            {"$defs": {"unused": {"requred": ["a"]}}},
            {"x-declaration-reference": "yes"},
            {"properties": {"unused": {"exclusiveMinimum": 1}}},
            {"dependentRequired": {"units": ["encoding"]}},
            {"not": {"required": ["extensions"]}},
            {"if": {"const": 1}, "else": {"typ": "string"}},
            {"items": {"$ref": "https://example.invalid/schema"}},
            {"$defs": {"nested": {"$id": "https://example.invalid/nested"}}},
            {"const": {"hidden": {"$ref": "https://example.invalid/schema"}}, "$ref": "#/const/hidden"},
        ]:
            with self.subTest(schema=schema):
                with self.assertRaises(ValueError):
                    MODULE.check_schema(schema)
        with self.assertRaises(Exception):
            MODULE.check_schema({"type": "typo"})

    def test_description_schema_and_targeted_mutations(self):
        schema = json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))
        document = {
            "format_version": 6,
            "producer": {"tool": "entropy-reflect", "clang": "test"},
            "target": {"triple": "test", "data_layout": "", "builtins": {}},
            "inputs": {"headers": [], "select": [], "describe": []},
            "declarations": [], "diagnostics": [],
        }
        self.assertTrue(self.valid(schema, document))
        extended = copy.deepcopy(document)
        extended["format_version"] = 5
        self.assertFalse(self.valid(schema, extended))
        extended["format_version"] = 6
        extended["extensions"] = {"facts": {}, "annotations": []}
        self.assertTrue(self.valid(schema, extended))
        extended["extensions"]["annotations"] = [{
            "target": "record:Component", "name": "example.name", "args": [],
            "provenance": {"kind": "programmatic", "provider": "Example"},
        }]
        self.assertTrue(self.valid(schema, extended))
        extended["extensions"]["annotations"][0]["owner"] = "Consumer"
        self.assertTrue(self.valid(schema, extended))
        for owner in ("", None, 42):
            extended["extensions"]["annotations"][0]["owner"] = owner
            self.assertFalse(self.valid(schema, extended))
        del extended["extensions"]["annotations"][0]["owner"]
        extended["extensions"]["annotations"][0]["provenance"]["provider"] = ""
        self.assertFalse(self.valid(schema, extended))
        mutations = [
            ("format_version", True), ("format_version", 2),
            ("declarations", [None]), ("diagnostics", [None]),
            ("producer", {"tool": "x"}), ("inputs", {"headers": [], "select": []}),
            ("unknown", 1),
        ]
        for name, value in mutations:
            with self.subTest(name=name, value=value):
                mutated = copy.deepcopy(document)
                mutated[name] = value
                self.assertFalse(self.valid(schema, mutated))

    def test_explicit_specifier_states(self):
        document_schema = json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))
        schema = {"$defs": document_schema["$defs"], "$ref": "#/$defs/explicitSpecifier"}
        for state, value, expression, expected in [
            ("known", False, None, True),
            ("known", True, "true", True),
            ("known", None, None, False),
            ("dependent", None, "B", True),
            ("dependent", False, "B", False),
            ("failed", None, None, True),
            ("failed", True, None, False),
            ("unknown", None, None, False),
        ]:
            with self.subTest(state=state, value=value):
                fact = {"state": state, "value": value, "specified": True, "expression": expression}
                self.assertEqual(self.valid(schema, fact), expected)

    def test_reference_visitor_schema_contract(self):
        # The C++ visitor follows these structural compositions. Conditions deliberately
        # stay in its type/const/enum/required/property-discriminator subset; it is not
        # a second general JSON Schema validator.
        schema = json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))
        conditions = []
        metadata = []

        def condition(node):
            self.assertTrue(set(node) <= {"type", "const", "enum", "required", "properties"})
            for child in node.get("properties", {}).values():
                self.assertTrue(set(child) <= {"const", "enum"})

        def visit(node):
            if not isinstance(node, dict):
                return
            if "if" in node:
                conditions.append(node["if"])
                condition(node["if"])
            if "x-declaration-reference" in node:
                metadata.append(node)
                self.assertIs(node["x-declaration-reference"], True)
                self.assertIn(node["type"], ("string", ["string", "null"]))
            for keyword in MODULE.MAPPING_SCHEMAS:
                for child in node.get(keyword, {}).values():
                    visit(child)
            for keyword in MODULE.ARRAY_SCHEMAS:
                for child in node.get(keyword, []):
                    visit(child)
            for keyword in MODULE.SINGLE_SCHEMAS:
                visit(node.get(keyword))

        visit(schema)
        self.assertTrue(conditions)
        self.assertEqual(len(metadata), 2)
        self.assertEqual(schema["$defs"]["doc"]["anyOf"][1]["properties"]["params"],
                         {"type": "object", "additionalProperties": {"type": "string"}})

        # A typed fact declared by the model must be admitted by at least one
        # node kind. Otherwise extraction can emit facts no replay can accept.
        type_node = schema["$defs"]["typeNode"]
        admitted = set()
        for branch in type_node["allOf"]:
            admitted.update(branch["then"].get("propertyNames", {}).get("enum", []))
        self.assertEqual(admitted, set(type_node["properties"]))

    def test_cli_status_output_and_isolated_import(self):
        with tempfile.TemporaryDirectory() as directory:
            paths = [Path(directory) / name for name in ("schema.json", "valid.json", "invalid.json")]
            for path, data in zip(paths, ({"type": "integer"}, 1, "wrong")):
                path.write_text(json.dumps(data), encoding="utf-8")
            # A local jsonschema.py must not shadow the installed pinned package.
            (Path(directory) / "jsonschema.py").write_text("raise RuntimeError('shadowed')", encoding="utf-8")
            command = [sys.executable, "-I", "-B", str(SCRIPT)]
            valid = subprocess.run(command + [str(paths[0]), str(paths[1])], cwd=directory, capture_output=True, text=True, timeout=30)
            self.assertEqual(valid.returncode, 0, valid.stderr)
            self.assertIn("VALID " + str(paths[1]), valid.stdout)
            mixed = subprocess.run(command + [str(path) for path in paths], cwd=directory, capture_output=True, text=True, timeout=30)
            self.assertEqual(mixed.returncode, 1, mixed.stderr)
            self.assertIn("INVALID " + str(paths[2]), mixed.stdout)
            self.assertIn("is not of type 'integer'", mixed.stdout)
            usage = subprocess.run(command, cwd=directory, capture_output=True, text=True, timeout=30)
            self.assertEqual(usage.returncode, 2)


if __name__ == "__main__":
    unittest.main()
