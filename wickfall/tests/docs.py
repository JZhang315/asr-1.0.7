"""The guides must not drift away from the code. Checks what can be checked: links, file
and test names, options, error codes, examples, and that no source file is left out."""
import json
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
guides = [root / "README.md", root / "unity/com.wickfall.client/README.md", *sorted((root / "docs").rglob("*.md"))]
text = {g: g.read_text() for g in guides}
problems = []


def prose(t):
    return re.sub(r"```.*?```", "", t, flags=re.S)


def anchors(t):  # the way GitHub makes them
    headings = re.findall(r"^#+ (.+)$", prose(t), re.M)
    return {re.sub(r"[^\w\- ]", "", h.lower()).replace(" ", "-") for h in headings}


def source(pattern):
    return {p: p.read_text() for p in root.glob(pattern)}


# Links lead somewhere.
for g, t in text.items():
    for link in re.findall(r"\]\(([^)\s]+)\)", prose(t)):
        if link.startswith("http"):
            continue
        path, _, anchor = link.partition("#")
        target = (g.parent / path).resolve() if path else g
        if not target.exists():
            problems.append(f"{g.relative_to(root)}: broken link {link}")
        elif anchor and anchor not in anchors(target.read_text()):
            problems.append(f"{g.relative_to(root)}: no such heading {link}")

# Every source file belongs to a guide, and every file a guide names exists.
for f in [*root.glob("src/**/*.*pp"), *root.glob("src/**/*.map"), *root.glob("unity/*/Runtime/**/*.cs"),
          *[f for f in root.glob("monitor/src/*.ts*") if ".test." not in f.name]]:
    folder = str(f.parent.relative_to(root)) if f.suffix != ".cs" else f.parent.name
    if not any(folder in t and re.search(rf"(?<!\w){re.escape(f.name)}(?!\w)", t) for g, t in text.items() if "docs" in g.parts):
        problems.append(f"{f.relative_to(root)} is in no guide")
for g, t in text.items():
    for path in re.findall(r"`((?:src|tests|unity|docs)/[\w./*~-]+)`", t):
        if not list(root.glob(path)):
            problems.append(f"{g.relative_to(root)}: {path} does not exist")

# Tests that guides refer to.
suites = {}
for t in source("tests/*.cpp").values():
    for suite, name in re.findall(r"^TEST(?:_F)?\((\w+), (\w+)\)", t, re.M):
        suites.setdefault(suite, set()).add(name)
for g, t in text.items():
    for suite, name in re.findall(r"`([A-Z]\w+)\.(\w+|\*)`", t):
        known = suites.get(suite)
        if (known is None and name == "*") or (known and name != "*" and len(name) > 12 and name not in known):
            problems.append(f"{g.relative_to(root)}: no test {suite}.{name}")
scenarios = re.search(r"foreach\(scenario ([\w ]+)\)", (root / "CMakeLists.txt").read_text())[1].split()
problems += [f"tools-and-tests.md: scenario {s} is missing" for s in scenarios if f"| `{s}` |" not in text[root / "docs/tools-and-tests.md"]]

# Options and their defaults.
for main, guide in (("coordinator", "coordinator/coordinator.md"), ("matchserver", "match-server/match-server.md")):
    real = set(re.findall(r'\{"([\w-]+)", "([^"]*)"\}', (root / f"src/{main}/main.cpp").read_text()))
    told = set(re.findall(r"^\| `--([\w-]+)` \| `([^`]*)`", text[root / "docs/modules" / guide], re.M))
    problems += [f"{guide}: option --{k} {v} is only in the {side}" for side, d in (("code", real - told), ("guide", told - real)) for k, v in d]

# Error codes. The code says them in a handful of ways.
protocol = text[root / "docs/protocol.md"]
says = r'(?:rror = |errorMessage\(|refuse\(|requestId, |done\(|settleAdmission\(ticket, |return |kUnavailable = |kRejected = |kBad = |code = |string_view\()"([a-z_]+)"'
used = set()
for f, t in [*source("src/coordinator/*.cpp").items(), *source("src/matchserver/*.cpp").items(), *source("src/net/*.cpp").items(),
             *source("src/game/player.cpp").items()]:
    if f.name != "game_json.cpp":  # names of phases and events
        used |= set(re.findall(says, t))
used -= {"ok", "unknown", "open", "starting", "playing", "full", "draining"}  # states, and reasons between servers
listed = protocol[protocol.index("## Error codes"):protocol.index("## When a connection closes")]
told = {code for row in re.findall(r"^\| (`[a-z_`, ]+`) \|", listed, re.M) for code in re.findall(r"`([a-z_]+)`", row)}
problems += [f"protocol.md: error {c} is missing" for c in sorted(used - told)]
problems += [f"protocol.md: nothing sends error {c}" for c in sorted(told - used)]

# The list of heroes, traits and items has everything, with the right numbers.
content, lists = (root / "src/game/content.cpp").read_text(), text[root / "docs/heroes-and-items.md"]
rows = {r.split("|")[1].strip(): r for r in lists.splitlines() if r.startswith("| ")}
def in_list(name, *parts):
    missing = [p for p in parts if p not in rows.get(name, "")]
    if name not in rows or missing:
        problems.append(f"heroes-and-items.md: {name}: {', '.join(missing) or 'missing'}")
for name, traits, tier, kind, ability, power in re.findall(r'\{\d+, "([^"]+)", \{([^}]+)\}, (\d),[^{]*\{AbilityKind::(\w+), "([^"]+)", \{(\d+),', content):
    if tier != "0":
        in_list(name, ", ".join(x for x in traits.split(", ") if "None" not in x), ability, *([] if kind == "Rally" else [power]))
        if name not in lists.split(f"### Tier {tier}\n")[1].split("###")[0]:
            problems.append(f"heroes-and-items.md: {name} is not in tier {tier}")
for name, effect, needs, values in re.findall(r'\{"([^"]+)", "([^"]+)", \{([\d, ]+)\}, \{([\d, ]+)\}\}', content):
    slashed = lambda numbers: " / ".join(n for n in numbers.split(", ") if n != "0")
    in_list(name, slashed(needs), effect.replace("{}", slashed(values)))
for name, kind, tier, what in re.findall(r'\{\d+, "([^"]+)", (\w+), (\d), "([^"]+)"', (root / "src/game/items.cpp").read_text()):
    in_list(name, kind, what)

# Examples can be read, and use names that exist.
names = set(re.findall(r'string_view \w+ = "(\w+)";', (root / "src/net/messages.hpp").read_text()))
servers = "".join([*source("src/coordinator/*.cpp").values(), *source("src/matchserver/*.cpp").values()])
for g, t in text.items():
    for line in "\n".join(re.findall(r"```json\n(.*?)\n```", t, re.S)).splitlines():
        try:
            m = json.loads(line)
        except ValueError:
            problems.append(f"{g.relative_to(root)}: not JSON: {line[:80]}")
            continue
        if m.get("msg", "Ok") not in names or ("op" in m and f'"{m["op"]}"' not in servers):
            problems.append(f"{g.relative_to(root)}: unknown message: {line[:80]}")

print("\n".join(problems) or f"{len(guides)} guides agree with the code")
sys.exit(bool(problems))
