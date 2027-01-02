"""Patch only coordinate tokens and compile with the bundled Ignite SDK."""
import json
from pathlib import Path
import sys

from compile_ignite import compile_project


def unique_object(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("duplicate JSON key")
    return result


def skip(source, position):
    return json.decoder.WHITESPACE.match(source, position).end()


def members(source, start):
    """Locate immediate members of an already validated object or array."""
    decoder = json.JSONDecoder()
    position = skip(source, start + 1)
    index = 0
    while source[position] not in "]}":
        key = index
        if source[start] == "{":
            key, end = decoder.raw_decode(source, position)
            position = skip(source, skip(source, end) + 1)
        _, end = decoder.raw_decode(source, position)
        yield key, (position, end)
        position = skip(source, end)
        if source[position] == ",":
            position = skip(source, position + 1)
        index += 1


def patch(source, project, positions):
    edits = []
    root = dict(members(source, skip(source, 0)))
    for index, (start, _) in members(source, root["components"][0]):
        component = project["components"][index]
        coords = positions.get(component["id"])
        if coords is None:
            continue
        ui = dict(members(source, start))["ui"][0]
        for layer, (node_start, _) in members(source, ui):
            node = component["ui"][layer]
            fields = dict(members(source, node_start))
            missing = []
            for key, value in zip(("x", "y"), coords[layer]):
                if node.get(key, 0) == value:
                    continue
                if key in fields:
                    edits.append((*fields[key], str(value)))
                else:
                    missing.append(json.dumps(key) + ": " + str(value))
            if missing:
                pos = skip(source, node_start + 1)
                edits.append((pos, pos, ", ".join(missing) + ", "))
    for start, end, replacement in sorted(edits, reverse=True):
        source = source[:start] + replacement + source[end:]
    return source


def main():
    path = Path(sys.argv[1])
    positions = json.loads(sys.stdin.buffer.readline())
    source = sys.stdin.buffer.read().decode("utf-8")
    project = json.loads(source, object_pairs_hook=unique_object)
    if positions:
        source = patch(source, project, positions)
        project = json.loads(source, object_pairs_hook=unique_object)
    output = Path(__file__).with_name("canvas.ignit")
    package = compile_project(project, path.resolve().parent, project_path=path, output=output)
    output.write_bytes(package)
    sys.stdout.buffer.write(source.encode("utf-8"))


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        sys.exit(str(error) or "invalid project")
