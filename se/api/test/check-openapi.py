#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
"""Check that the description of the API holds together.

    check-openapi.py se/api/openapi.yaml

The server is tested against the description; this checks the description
itself: that every reference leads somewhere, that every schema is a valid
JSON Schema, and the rules that docs/design/08-bokvard-och-api.md sets for
it. Exits with 77 (skipped) where PyYAML or jsonschema is missing, unless
GCSE_REQUIRE_CONTRACT is set.
"""

import os
import re
import sys

try:
    import yaml
    from jsonschema import Draft202012Validator
except ImportError as error:
    print(f"check-openapi: {error}", file=sys.stderr)
    sys.exit(1 if os.environ.get("GCSE_REQUIRE_CONTRACT") else 77)

METHODS = ("get", "put", "post", "delete", "patch", "head", "options")


def resolve(document, reference):
    """The part of the document that a local reference names."""
    if not reference.startswith("#/"):
        raise KeyError(reference)
    node = document
    for part in reference[2:].split("/"):
        node = node[part.replace("~1", "/").replace("~0", "~")]
    return node


def references(node, path=""):
    """Every $ref in the document, with where it is."""
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "$ref" and isinstance(value, str):
                yield path, value
            else:
                yield from references(value, f"{path}/{key}")
    elif isinstance(node, list):
        for index, value in enumerate(node):
            yield from references(value, f"{path}/{index}")


def check(document):
    problems = []

    def problem(where, what):
        problems.append(f"{where}: {what}")

    if not str(document.get("openapi", "")).startswith("3.1"):
        problem("openapi", "the description is written for OpenAPI 3.1")

    for where, reference in references(document):
        try:
            resolve(document, reference)
        except (KeyError, TypeError):
            problem(where, f"{reference} leads nowhere")

    schemas = document.get("components", {}).get("schemas", {})
    for name, schema in schemas.items():
        where = f"schemas/{name}"
        try:
            Draft202012Validator.check_schema(schema)
        except Exception as error:  # jsonschema.SchemaError
            problem(where, f"not a valid schema: {error}")
            continue
        if schema.get("type") == "object":
            # A request with a field we do not know is refused, and an
            # answer has no field that is not described.
            if schema.get("additionalProperties") is not False:
                problem(where, "an object says additionalProperties: false")
            properties = schema.get("properties", {})
            for required in schema.get("required", []):
                if required not in properties:
                    problem(where, f"requires {required}, which it does not describe")
            for key in properties:
                if not re.fullmatch(r"[a-z][a-z0-9_]*", key):
                    problem(where, f"the field {key} is not in snake_case")
        for example in schema.get("examples", []):
            errors = list(Draft202012Validator(schema).iter_errors(example))
            if errors:
                problem(where, f"its example {example!r} does not fit it")

    seen = {}
    for path, item in document.get("paths", {}).items():
        declared = {
            resolve(document, p["$ref"])["name"] if "$ref" in p else p["name"]
            for p in item.get("parameters", [])
            if (resolve(document, p["$ref"]) if "$ref" in p else p).get("in") == "path"
        }
        in_template = set(re.findall(r"\{([^}]+)\}", path))
        if declared != in_template:
            problem(path, f"declares the path parameters {sorted(declared)}, has {sorted(in_template)}")
        for method in METHODS:
            operation = item.get(method)
            if operation is None:
                continue
            where = f"{method.upper()} {path}"
            operation_id = operation.get("operationId")
            if not operation_id:
                problem(where, "has no operationId")
            elif operation_id in seen:
                problem(where, f"shares the operationId {operation_id} with {seen[operation_id]}")
            else:
                seen[operation_id] = where
            if not operation.get("tags"):
                problem(where, "has no tag")
            responses = operation.get("responses", {})
            if not any(str(status).startswith("2") for status in responses):
                problem(where, "describes no successful answer")
            secured = operation.get("security", document.get("security")) != []
            if secured and "default" not in responses:
                problem(where, "describes no answer for a refusal")
            names = set()
            for parameter in operation.get("parameters", []):
                if "$ref" in parameter:
                    parameter = resolve(document, parameter["$ref"])
                names.add(parameter.get("name"))
            # What creates something in a company's books takes an
            # Idempotency-Key, and what changes a resource there names the
            # version it started from. (A session is not in the books.)
            in_the_books = path.startswith("/companies/")
            if in_the_books and "201" in responses and "Idempotency-Key" not in names:
                problem(where, "creates something but takes no Idempotency-Key")
            if in_the_books and method in ("put", "patch", "delete") and "If-Match" not in names:
                problem(where, "changes a resource but takes no If-Match")
    return problems, len(seen), len(schemas)


def main():
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    with open(sys.argv[1], encoding="utf-8") as file:
        document = yaml.safe_load(file)
    problems, operations, schemas = check(document)
    for line in problems:
        print(line)
    print(f"{operations} operations, {schemas} schemas, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
