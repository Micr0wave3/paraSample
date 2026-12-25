"""Number the entities of a STEP file by what they are, not by when they were written.

KiCad writes the colours of the parts in an order that changes from run to run.
The model is the same; this makes the file the same too.
"""
import hashlib
import re

ENTITY = re.compile(r"^#(\d+)\s*=\s*(.*?);[ \t]*$(?=\n#\d+\s*=|\nENDSEC;)", re.M | re.S)
REF = re.compile(r"#(\d+)")
# Its list of styled items has no meaning in its order.
UNORDERED = "MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION"


def canonical(text):
    """The STEP text with its DATA section sorted and renumbered."""
    head, _, data = text.partition("DATA;\n")
    data, _, tail = data.rpartition("ENDSEC;")
    bodies = {int(n): " ".join(body.split())
              for n, body in ENTITY.findall(data + "ENDSEC;")}
    if len(bodies) != len(re.findall(r"^#\d+\s*=", data, re.M)):
        raise ValueError("could not read every entity of the STEP file")
    keys, stack = {}, list(bodies)
    while stack:                            # a key covers everything the entity refers to
        number = stack[-1]
        if number in keys:
            stack.pop()
            continue
        missing = [int(r) for r in REF.findall(bodies[number]) if int(r) not in keys]
        if missing:
            stack.extend(missing)
            continue
        found = [keys[int(r)] for r in REF.findall(bodies[number])]
        if bodies[number].startswith(UNORDERED):
            found.sort()
        shape = REF.sub("#", bodies[number]) + "".join(found)
        keys[number] = hashlib.sha1(shape.encode()).hexdigest()
        stack.pop()

    # Twins (two entities with the same key) are told apart by who refers to them.
    uses = {n: [] for n in bodies}
    for parent, body in bodies.items():
        for place, child in enumerate(REF.findall(body)):
            unordered = body.startswith(UNORDERED)
            uses[int(child)].append((parent, 0 if unordered else place))
    above, stack = {}, list(bodies)
    while stack:
        number = stack[-1]
        missing = [p for p, _ in uses[number] if p not in above]
        if number not in above and missing:
            stack.extend(missing)
            continue
        if number not in above:
            users = sorted(f"{above[p]}:{place}" for p, place in uses[number])
            above[number] = hashlib.sha1((keys[number] + "".join(users)).encode()).hexdigest()
        stack.pop()

    order = sorted(bodies, key=lambda n: (keys[n], above[n], n))
    new = {old: n for n, old in enumerate(order, 1)}
    lines = []
    for old in order:
        body = REF.sub(lambda m: f"#{new[int(m[1])]}", bodies[old])
        if body.startswith(UNORDERED):
            body = re.sub(r"\(\s*#\d+(?:\s*,\s*#\d+)*\s*\)", lambda m: "(" + ",".join(
                f"#{n}" for n in sorted(map(int, REF.findall(m[0])))) + ")", body, count=1)
        lines.append(f"#{new[old]} = {body};\n")
    return head + "DATA;\n" + "".join(lines) + "ENDSEC;" + tail
