"""Validate descriptions using the pinned test-only jsonschema dependency.

usage: validate_description.py <schema> <document>...

Install Tests/Reflect/requirements.txt into the selected interpreter explicitly.
The schema guard rejects unsupported or misspelled keywords, including in unused
branches. References remain local; validation never fetches remote resources.
"""

import json
import sys

from jsonschema import Draft202012Validator, validators

sys.setrecursionlimit(20000)

ANNOTATION_KEYWORDS = {"$schema", "$id", "$defs", "title", "description", "$comment", "x-declaration-reference"}
ASSERTION_KEYWORDS = {
    "$ref", "type", "enum", "const", "properties", "required",
    "additionalProperties", "items", "oneOf", "anyOf", "allOf", "if", "then",
    "else", "propertyNames", "minLength", "pattern",
    "minimum", "maximum",
}
MAPPING_SCHEMAS = {"$defs", "properties"}
ARRAY_SCHEMAS = {"oneOf", "anyOf", "allOf"}
SINGLE_SCHEMAS = {"additionalProperties", "items", "if", "then", "else", "propertyNames"}

# Descriptions have always required a JSON integer token, rather than an integral
# floating-point token such as 1.0. Preserve that acceptance policy while using
# jsonschema for all assertion evaluation and reference traversal.
DescriptionValidator = validators.extend(
    Draft202012Validator,
    type_checker=Draft202012Validator.TYPE_CHECKER.redefine(
        "integer", lambda checker, value: isinstance(value, int) and not isinstance(value, bool)
    ),
)


def check_schema(schema):
    """Check schema syntax and the supported vocabulary before reading documents."""
    Draft202012Validator.check_schema(schema)

    visited = set()

    def visit(node):
        if isinstance(node, bool) or id(node) in visited:
            return

        visited.add(id(node))

        for keyword, value in node.items():
            if keyword not in ASSERTION_KEYWORDS and keyword not in ANNOTATION_KEYWORDS:
                raise ValueError("unsupported keyword " + keyword)

            if keyword == "x-declaration-reference" and value is not True:
                raise ValueError("x-declaration-reference must be true")
            if keyword == "$ref":
                if not value.startswith("#/"):
                    raise ValueError("unsupported $ref " + value)

                target = schema
                for part in value[2:].split("/"):
                    target = target[part.replace("~1", "/").replace("~0", "~")]
                if not isinstance(target, (dict, bool)):
                    raise ValueError("$ref does not identify a schema: " + value)
                visit(target)
            elif keyword == "$id" and node is not schema:
                # A nested base URI can make a syntactically local reference remote.
                raise ValueError("unsupported nested $id " + value)
            elif keyword in MAPPING_SCHEMAS:
                for child in value.values():
                    visit(child)
            elif keyword in ARRAY_SCHEMAS:
                for child in value:
                    visit(child)
            elif keyword in SINGLE_SCHEMAS:
                visit(value)

    visit(schema)


def main(arguments):
    if len(arguments) < 3:
        print(__doc__)
        return 2

    with open(arguments[1], encoding="utf-8") as stream:
        schema = json.load(stream)

    check_schema(schema)
    validator = DescriptionValidator(schema)
    failures = 0

    for document_path in arguments[2:]:
        with open(document_path, encoding="utf-8") as stream:
            document = json.load(stream)

        error = next(validator.iter_errors(document), None)

        if error is not None:
            failures += 1
            path = "".join("/" + str(part).replace("~", "~0").replace("/", "~1") for part in error.absolute_path)
            print("INVALID", document_path)
            print("  ", (path + ": " + error.message)[:3000])
        else:
            print("VALID", document_path)

    if failures:
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
