# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""A scene or prefab text from before scene format 13 / prefab version 12 with its rotations as the
current editor writes them: {x, y, z, w} by name instead of four numbers [w, x, y, z] (#579). For
tests that compare a re-save with a file or golden captured before: the migration's only change to
a rotation. The keys are StreamMigrations.cpp's kStoredRotations; any other four numbers (a shader
uniform named rotation) are left alone."""
from __future__ import annotations

import re

# (component, [list,] key) below a GameObject's `components:`
ROTATION_PATHS = {
    ("transform", "rotation"), ("transform", "billboardRotation"),
    ("rigidbody", "inertiaTensorRotation"), ("rigidbody", "colliders", "rotation"),
    ("instancedmesh", "instances", "rotation"),
    ("bone", "bindRotation"),
    ("joint3d", "motorTargetRotation"), ("joint3d", "targetRotation"),
    ("rotationtween", "startRotation"), ("rotationtween", "endRotation"),
}
POSITIONAL = re.compile(r"^(\s*(?:- )?)(\w+): \[([^,\[\]]+), ([^,\]]+), ([^,\]]+), ([^,\]]+)\]$")


def named(text: str) -> str:
    out: list[str] = []
    parents: list[tuple[int, str]] = []   # (indent of the key, key) of the mapping keys above the line
    for line in text.splitlines(keepends=True):
        body = line.rstrip("\r\n")
        stripped = body.lstrip()
        if not stripped or stripped.startswith("#"):
            out.append(line)
            continue
        indent = len(body) - len(stripped)
        if stripped.startswith("- "):
            indent, stripped = indent + 2, stripped[2:]
        while parents and parents[-1][0] >= indent:
            parents.pop()
        match = POSITIONAL.match(body)
        keys = [key for _, key in parents]
        if match and "components" in keys:
            below = tuple(keys[len(keys) - keys[::-1].index("components"):]) + (match.group(2),)
            if below in ROTATION_PATHS:
                w, x, y, z = match.group(3, 4, 5, 6)
                line = f"{match.group(1)}{match.group(2)}: {{x: {x}, y: {y}, z: {z}, w: {w}}}" + line[len(body):]
        if stripped.endswith(":"):
            parents.append((indent, stripped[:-1]))
        out.append(line)
    return "".join(out)
