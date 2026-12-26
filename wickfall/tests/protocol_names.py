"""The message names live in three places. Fail if they disagree."""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
cpp = (root / "src/net/messages.hpp").read_text()
cs = (root / "unity/com.wickfall.client/Runtime/Core/Messages.cs").read_text()
guide = (root / "docs/protocol.md").read_text()

server = dict(re.findall(r'string_view (\w+) = "(\w+)";', cpp))
client = dict(re.findall(r'const string (\w+) = "(\w+)";', cs))
problems = [f"{n} is spelled {v}" for names in (server, client) for n, v in names.items() if n != v]
problems += [f"{n} is missing from Messages.cs" for n in sorted(set(server) - set(client))]
problems += [f"{n} is only in Messages.cs" for n in sorted(set(client) - set(server))]
problems += [f"{n} is not in docs/protocol.md" for n in sorted(server) if f"`{n}`" not in guide]
versions = [re.search(p, text)[1] for p, text in ((r"kProtocolVersion = (\d+)", cpp), (r"ProtocolVersion = (\d+)", cs))]
if versions[0] != versions[1]:
    problems.append(f"protocol versions differ: {versions}")
print("\n".join(problems) or f"{len(server)} messages agree")
sys.exit(bool(problems))
