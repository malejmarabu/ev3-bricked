#!/usr/bin/env python3
"""Builds the documentation as a web page.

usage: build_docs.py <output directory>

    index.html      start page
    guide/          the guides from docs/*.md
    cpp/ c/ python/ reference made from the comments in the code
    java/           reference made by javadoc

Only Python and a JDK are needed. The program ends with an error when a public function has
no description or when a link in a guide leads nowhere.
"""
import ast
import html
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORE = ROOT / "system/libev3core"
HEADERS = ["motor", "sensor", "ui", "sound", "display", "net", "port", "device", "types"]

problems = []


# ---------------------------------------------------------------- what a reference contains

class Item:
    """A class, a function, a constant..."""

    def __init__(self, name, signature, doc, kind="function"):
        self.name, self.signature, self.doc, self.kind = name, signature, doc, kind
        self.members = []


class Section:
    def __init__(self, title, doc=""):
        self.title, self.doc, self.items = title, doc, []


# ---------------------------------------------------------------- C and C++

def declarations(text):
    """Yields (declaration, body, documentation, is hidden). A comment with two slashes hides
    the declarations below it up to the next empty line."""
    doc, hidden, declaration = [], False, ""
    lines = iter(text.split("\n"))
    for line in lines:
        line = line.strip()
        if not declaration:
            if not line:
                doc, hidden = [], False
                continue
            if line.startswith("///"):
                doc.append(line[3:].strip())
                continue
            if line.startswith("//"):
                hidden = True
                continue
            if line.startswith("#"):
                continue
        behind = re.search(r"///<\s*(.*)$", line)
        line = re.sub(r"\s*//.*$", "", line)
        declaration = (declaration + " " + line).strip()
        if re.fullmatch(r"(public|private|protected):", declaration) or declaration.startswith("}"):
            yield declaration, "", "", False
            declaration, doc = "", []
            continue
        depth, end = 0, None
        for i, c in enumerate(declaration):
            depth += (c in "(<") - (c in ")" or (c == ">" and declaration[i - 1] != "-"))
            if c == "{" and depth <= 0:
                end = i
                break
            if c == ";" and depth <= 0:
                end = i
                break
        if end is None:
            continue
        head = declaration[:end].strip()
        body = declaration[end:]
        if body.startswith("{") and not re.match(r"(class|struct|namespace|extern)\b", head):
            while body.count("{") > body.count("}"):  # the rest of a function or of an enum
                more = next(lines).strip()
                note = re.search(r"///<\s*(.*)$", more)
                body += "\n" + re.sub(r"\s*//.*$", "", more) + (f"\x00{note.group(1)}" if note else "")
        yield head, body, " ".join(doc) + (behind.group(1) if behind else ""), hidden
        declaration, doc = "", []


def read_cpp():
    sections = []
    for header in HEADERS:
        text = (CORE / f"include/ev3/{header}.hpp").read_text()
        # an empty line of a comment is kept as a mark
        text = re.sub(r"^(\s*)///\s*$", lambda m: m.group(1) + "/// \x01", text, flags=re.M)
        section = Section(f"ev3/{header}.hpp")
        stack = []  # (kind, item, is public)
        for head, body, doc, hidden in declarations(text):
            doc = doc.replace("\x01", "\n\n")
            if head.startswith("}"):
                if stack:
                    stack.pop()
                continue
            if head.endswith(":"):
                stack[-1][2] = head == "public:"
                continue
            visible = all(entry[2] for entry in stack)
            scope = next((entry[1] for entry in reversed(stack) if entry[1]), None)
            kind = re.match(r"(class|struct|enum class|namespace|extern)\b\s*([\w:]*)", head)
            opened = body.startswith("{") and body.count("{") > body.count("}")
            if kind and kind.group(1) in ("namespace", "extern"):
                stack.append(["namespace", None, "detail" not in head])
                continue
            if not visible or hidden:
                if opened:
                    stack.append(["hidden", None, False])
                continue
            if kind:
                if not body.startswith("{"):
                    continue
                name = kind.group(2)
                item = Item((scope.name + "::" if scope else "") + name, head, doc, "class")
                if kind.group(1) == "enum class":
                    item.signature = "enum class " + name
                    for value in re.findall(r"(\w+)(?:\s*=\s*\d+)?\s*(?:,|\}|$)([^\n]*)", body.lstrip("{").strip()):
                        note = value[1].split("\x00")[1] if "\x00" in value[1] else ""
                        item.members.append(Item(value[0], value[0], note, "value"))
                elif not opened:
                    for field in body.strip("{} ;").split(";"):
                        item.members.append(Item(field.strip(), field.strip(), "", "value"))
                section.items.append(item)
                if not doc:
                    problems.append(f"{header}.hpp: {name} has no description")
                if opened:
                    stack.append(["class", item, kind.group(1) == "struct" or None])
                    stack[-1][2] = kind.group(1) == "struct"
                continue
            if re.search(r"\boperator\b|^using\b|^friend\b|^template\b|= default$|= delete$", head) or "= delete" in head or "~" in head:
                continue
            signature = re.sub(r"^(static |virtual |explicit |inline )+", "", head)
            static = "static " if head.startswith("static") and "constexpr" not in head else ""
            signature = signature.replace(" noexcept", "")
            if "(" in signature:
                name = re.search(r"([\w]+)\s*\(", signature).group(1)
                signature = re.sub(r"\)\s*:.*$", ")", signature) if scope and name == scope.name.split("::")[-1] else signature
                item = Item(name, static + signature, doc)
                if not doc and not (scope and name == scope.name.split("::")[-1]):
                    problems.append(f"{header}.hpp: {name}() has no description")
            else:
                signature = re.sub(r"\{[^}]*\}", "", signature + (body if body.startswith("{") else "")).rstrip("; ")
                item = Item(signature, signature, doc, "value")
            (scope.members if scope else section.items).append(item)
        sections.append(section)
    return sections


def read_c():
    text = (CORE / "include/ev3/c_api.h").read_text()
    text = text[text.index("// Ports are 0 to 3"):]
    first, rest = text.split("// -----", 1)
    intro = " ".join(line.lstrip("/ ") for line in first.strip().split("\n"))
    sections = []
    for part in re.split(r"// -{10,} ", "// -----" + rest)[1:]:
        title, body = part.split("\n", 1)
        section = Section(title.strip().capitalize())
        notes = re.match(r"((?:// ?[^/].*\n)+)", body)
        if notes:
            section.doc = " ".join(line.lstrip("/ ") for line in notes.group(1).strip().split("\n"))
        for head, _, doc, hidden in declarations(body):
            if "(" not in head:
                continue
            signature = head.replace("EV3_BLOCKING ", "")
            name = re.search(r"(\w+)\(", signature).group(1)
            if not doc:
                problems.append(f"c_api.h: {name}() has no description")
            section.items.append(Item(name, signature, doc))
        sections.append(section)
    return intro, sections


# ---------------------------------------------------------------- Python

def read_python():
    path = CORE / "bindings/python/ev3core.py"
    source = path.read_text()
    tree = ast.parse(source)
    lines = source.split("\n")
    public = next(ast.literal_eval(n.value) for n in tree.body
                  if isinstance(n, ast.Assign) and getattr(n.targets[0], "id", "") == "__all__")

    def function(node, owner=None):
        decorators = [getattr(d, "id", getattr(d, "attr", "")) for d in node.decorator_list]
        copy = ast.arguments(posonlyargs=[], args=list(node.args.args), vararg=node.args.vararg, kwonlyargs=node.args.kwonlyargs,
                             kw_defaults=node.args.kw_defaults, kwarg=node.args.kwarg, defaults=node.args.defaults)
        if owner and "staticmethod" not in decorators:
            copy.args = copy.args[1:]
        name = owner if node.name == "__init__" else node.name
        signature = name if "property" in decorators else f"{name}({ast.unparse(copy)})"
        if owner and "staticmethod" in decorators:
            signature = f"{owner}.{signature}"
        doc = ast.get_docstring(node) or ""
        if not doc and node.name != "__init__":
            problems.append(f"ev3core.py: {owner + '.' if owner else ''}{name} has no description")
        return Item(name, signature, doc, "property" if "property" in decorators else "function")

    section, sections, found = Section("Constants"), [], set()
    sections.append(section)
    for node in tree.body:
        above = [line for line in lines[:node.lineno - 1] if re.match(r"# -{10,} ", line)]
        title = above[-1].split("- ", 1)[1].strip().capitalize() if above else "Constants"
        if title != section.title:
            section = Section(title)
            sections.append(section)
        if isinstance(node, ast.ClassDef) and node.name in public:
            bases = ", ".join(ast.unparse(b) for b in node.bases)
            item = Item(node.name, f"class {node.name}" + (f"({bases})" if bases else ""), ast.get_docstring(node) or "", "class")
            if not item.doc:
                problems.append(f"ev3core.py: {node.name} has no description")
            for child in node.body:
                if isinstance(child, ast.FunctionDef) and any(getattr(d, "attr", "") == "setter" for d in child.decorator_list):
                    continue  # described by the property
                if isinstance(child, ast.FunctionDef) and (child.name == "__init__" or not child.name.startswith("_")):
                    item.members.append(function(child, node.name))
                elif isinstance(child, ast.Assign):
                    names = child.targets[0].elts if isinstance(child.targets[0], ast.Tuple) else [child.targets[0]]
                    item.members += [Item(n.id, f"{node.name}.{n.id}", "", "value") for n in names if not n.id.startswith("_")]
            section.items.append(item)
            found.add(node.name)
        elif isinstance(node, ast.FunctionDef) and node.name in public:
            section.items.append(function(node))
            found.add(node.name)
        elif isinstance(node, ast.Assign) and getattr(node.targets[0], "id", "") in public:
            name = node.targets[0].id  # a named tuple, the comment above describes it
            note, at = [], node.lineno - 2
            while lines[at].startswith("#"):
                note.insert(0, lines[at].lstrip("# "))
                at -= 1
            fields = ast.literal_eval(node.value.args[1])
            fields = fields.split() if isinstance(fields, str) else fields
            item = Item(name, f"class {name}", " ".join(note), "class")
            item.members = [Item(f, f, "", "value") for f in fields]
            if not note:
                problems.append(f"ev3core.py: {name} has no description")
            section.items.append(item)
            found.add(name)
    problems.extend(f"ev3core.py: {name} was not found" for name in set(public) - found)
    return ast.get_docstring(tree), [s for s in sections if s.items]


# ---------------------------------------------------------------- pages

STYLE = """
:root { --text: #1d2126; --dim: #5c6570; --line: #dfe3e8; --back: #fff; --side: #f6f7f9; --code: #f2f4f7; --accent: #b3261e; --type: #0b5cad }
@media (prefers-color-scheme: dark) { :root { --text: #e4e7eb; --dim: #98a1ac; --line: #30363d; --back: #14171b; --side: #1a1e23; --code: #20252b; --accent: #ff8a7a; --type: #7cb7ff } }
* { box-sizing: border-box }
html { scroll-padding-top: 1rem }
body { margin: 0; color: var(--text); background: var(--back); font: 16px/1.6 system-ui, sans-serif }
a { color: var(--type); text-decoration: none } a:hover { text-decoration: underline }
code, pre { font: .9em/1.5 ui-monospace, Consolas, monospace; background: var(--code); border-radius: 5px }
code { padding: .1em .35em } pre { padding: .9rem 1.1rem; overflow-x: auto } pre code { padding: 0; background: none }
.page { display: grid; grid-template-columns: 17rem minmax(0, 1fr); min-height: 100vh }
nav { position: sticky; top: 0; height: 100vh; overflow-y: auto; padding: 1.2rem; background: var(--side); border-right: 1px solid var(--line); font-size: .92rem }
nav a { display: block; color: var(--text); padding: .12rem 0 } nav .inner { padding-left: .9rem; color: var(--dim) }
nav b { display: block; margin: 1rem 0 .2rem; color: var(--dim); font-size: .8rem } nav .home { font-weight: 700; font-size: 1.05rem }
nav input { width: 100%; margin: .8rem 0 0; padding: .4rem .6rem; color: inherit; background: var(--back); border: 1px solid var(--line); border-radius: 6px; font: inherit }
main { padding: 2rem clamp(1rem, 4vw, 3.5rem) 5rem; max-width: 60rem }
h1 { margin: 0 0 1rem; line-height: 1.2 } h2 { margin: 2.6rem 0 .8rem; padding-bottom: .3rem; border-bottom: 1px solid var(--line) } h3 { margin: 2rem 0 .5rem }
table { border-collapse: collapse; display: block; overflow-x: auto; margin: 1rem 0 } td, th { padding: .45rem .8rem; border: 1px solid var(--line); text-align: left; vertical-align: top } th { background: var(--side) }
blockquote { margin: 1rem 0; padding: .1rem 1rem; border-left: 3px solid var(--accent); background: var(--side) }
.member { padding: .7rem 0; border-top: 1px solid var(--line) } .member > code { background: none; padding: 0; overflow-wrap: anywhere } .member p { margin: .2rem 0 0; color: var(--dim) }
.name { color: var(--accent); font-weight: 600 } .kind { float: right; color: var(--dim); font-size: .8rem }
.values { display: flex; flex-wrap: wrap; gap: .4rem; margin: .7rem 0 } .doc { max-width: 46rem }
.cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(15rem, 1fr)); gap: 1rem; margin: 1.5rem 0 }
.card { padding: 1rem 1.2rem; border: 1px solid var(--line); border-radius: 10px } .card h3 { margin: 0 0 .3rem } .card p { margin: .3rem 0; color: var(--dim) }
@media (max-width: 52rem) { .page { display: block } nav { position: static; height: auto; max-height: 50vh; border: 0 } }
"""
SCRIPT = """
const box = document.querySelector('nav input');
if (box) box.oninput = () => { const t = box.value.toLowerCase();
  for (const a of document.querySelectorAll('nav a[data-find]')) a.style.display = a.dataset.find.includes(t) ? '' : 'none'; };
"""


def page(path, title, body, nav=""):
    up = "../" * (len(path.relative_to(out).parts) - 1)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(title)}</title><link rel="stylesheet" href="{up}style.css"></head>
<body><div class="page"><nav><a class="home" href="{up}index.html">BRICKED EV3</a>{nav}</nav>
<main>{body}</main></div><script src="{up}search.js"></script></body></html>
""")


def inline(text):
    """Comments in the code: names of functions like stop() are set as code."""
    text = html.escape(text, quote=False)
    return re.sub(r"(?<![\w.&])((?:[\w:.]+)\([^()\s]*\))", r"<code>\1</code>", text)


def blocks(doc):
    """Paragraphs and indented examples"""
    result = []
    for part in re.split(r"\n\s*\n", doc.strip()):
        if not part:
            continue
        if all(line.startswith("    ") or not line for line in part.split("\n")):
            code = html.escape("\n".join(line[4:] for line in part.split("\n")))
            if result and result[-1].endswith("</code></pre>"):
                result[-1] = result[-1][:-13] + "\n\n" + code + "</code></pre>"
            else:
                result.append(f"<pre><code>{code}</code></pre>")
        else:
            result.append(f"<p>{inline(' '.join(part.split()))}</p>")
    return "".join(result)


def colored(item):
    text = html.escape(item.signature)
    name = html.escape(item.name.split("::")[-1])
    return re.sub(rf"(?<![\w]){re.escape(name)}(?=\(|$)", f'<span class="name">{name}</span>', text, count=1) if item.kind != "value" else text


def reference(path, title, intro, sections):
    nav, body = ['<input type="search" placeholder="Search" aria-label="Search">'], [f"<h1>{title}</h1>", intro]
    for section in sections:
        nav.append(f"<b>{html.escape(section.title)}</b>")
        body.append(f"<h2>{html.escape(section.title)}</h2>" + (f'<p class="doc">{inline(section.doc)}</p>' if section.doc else ""))
        for item in section.items:
            key = item.name.replace("::", ".")
            nav.append(f'<a href="#{key}" data-find="{key.lower()}">{html.escape(item.name)}</a>')
            if item.kind != "class":
                body.append(f'<div class="member" id="{key}"><code>{colored(item)}</code>{blocks(item.doc)}</div>')
                continue
            body.append(f'<h3 id="{key}"><code>{colored(item)}</code></h3><div class="doc">{blocks(item.doc)}</div>')
            values = [m for m in item.members if m.kind == "value"]
            if any(m.doc for m in values):
                body.append("<table>" + "".join(f"<tr><td><code>{html.escape(m.signature)}</code></td><td>{inline(m.doc)}</td></tr>" for m in values) + "</table>")
            elif values:
                body.append('<div class="values">' + "".join(f"<code>{html.escape(m.signature)}</code>" for m in values) + "</div>")
            for member in item.members:
                if member.kind == "value":
                    continue
                anchor = f"{key}.{member.name}"
                if member.name != item.name.split("::")[-1]:
                    nav.append(f'<a class="inner" href="#{anchor}" data-find="{anchor.lower()}">{html.escape(member.name)}</a>')
                kind = '<span class="kind">property</span>' if member.kind == "property" else ""
                body.append(f'<div class="member" id="{anchor}">{kind}<code>{colored(member)}</code>{blocks(member.doc)}</div>')
    page(path, title, "\n".join(body), "\n".join(nav))


# ---------------------------------------------------------------- guides

def slug(text):
    """The same as on GitHub"""
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    return re.sub(r"[^\w\- ]", "", text.lower()).strip().replace(" ", "-")


def markdown(text, source):
    def spans(t):
        kept = []

        def keep(m):
            kept.append(f"<code>{html.escape(m.group(2).strip() if m.group(1) == '``' else m.group(2), quote=False)}</code>")
            return f"\x02{len(kept) - 1}\x02"
        t = re.sub(r"(`+)(.+?)\1", keep, t)
        t = html.escape(t, quote=False)
        t = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", t)
        t = re.sub(r"(?<![\w*])\*(?!\s)([^*]+?)\*(?![\w*])", r"<em>\1</em>", t)
        t = re.sub(r"!\[([^\]]+)\]\(([^)\s]+)\)", lambda m: f'<img src="{image(m.group(2), source)}" alt="{m.group(1)}" style="max-width:100%">', t)
        t = re.sub(r"\[([^\]]+)\]\(([^)\s]+)\)", lambda m: f'<a href="{link(m.group(2), source)}">{m.group(1)}</a>', t)
        return re.sub(r"\x02(\d+)\x02", lambda m: kept[int(m.group(1))], t)

    result, lines, i = [], text.split("\n"), 0
    while i < len(lines):
        line = lines[i]
        if line.startswith("```"):
            end = next(j for j in range(i + 1, len(lines)) if lines[j].startswith("```"))
            result.append(f"<pre><code>{html.escape(chr(10).join(lines[i + 1:end]))}</code></pre>")
            i = end + 1
        elif re.match(r"#{1,6} ", line):
            marks, title = line.split(" ", 1)
            result.append(f'<h{len(marks)} id="{slug(title)}">{spans(title)}</h{len(marks)}>')
            i += 1
        elif re.fullmatch(r"\s*(---+|\*\*\*+)\s*", line):
            i += 1  # the headings already have a line
        elif line.startswith("|"):
            rows = []
            while i < len(lines) and lines[i].startswith("|"):
                rows.append([c.strip().replace("\\|", "|") for c in re.split(r"(?<!\\)\|", lines[i].strip().strip("|"))])
                i += 1
            head = len(rows) > 1 and all(re.fullmatch(r":?-+:?", c) for c in rows[1])
            table = "".join("<tr>" + "".join(f"<{'th' if head and n == 0 else 'td'}>{spans(c)}</{'th' if head and n == 0 else 'td'}>" for c in row) + "</tr>"
                            for n, row in enumerate(rows) if not (head and n == 1))
            result.append(f"<table>{table}</table>")
        elif line.startswith(">"):
            quote = []
            while i < len(lines) and lines[i].startswith(">"):
                quote.append(lines[i][1:].lstrip())
                i += 1
            result.append(f"<blockquote>{markdown(chr(10).join(quote), source)}</blockquote>")
        elif match := re.match(r"(\s*)([-*]|\d+\.) ", line):
            indent, kind, entries = len(match.group(1)), "ol" if match.group(2)[0].isdigit() else "ul", []
            while i < len(lines):
                m = re.match(r"(\s*)([-*]|\d+\.) +(.*)", lines[i])
                if m and len(m.group(1)) == indent:
                    entries.append([m.group(3)])
                elif lines[i].strip() and len(lines[i]) - len(lines[i].lstrip()) > indent:
                    entries[-1].append(lines[i])
                elif not lines[i].strip() and i + 1 < len(lines) and len(lines[i + 1]) - len(lines[i + 1].lstrip()) > indent:
                    entries[-1].append("")
                else:
                    break
                i += 1
            parts = []
            for first, *more in entries:
                width = min((len(m) - len(m.lstrip()) for m in more if m.strip()), default=0)
                inner = [m[width:] for m in more]
                nested = next((n for n, m in enumerate(inner) if not m.strip() or re.match(r"([-*]|\d+\.) |```|\|", m)), len(inner))
                parts.append(f"<li>{spans(' '.join([first] + inner[:nested]))}{markdown(chr(10).join(inner[nested:]), source)}</li>")
            result.append(f"<{kind}>{''.join(parts)}</{kind}>")
        elif line.strip():
            part = []
            while i < len(lines) and lines[i].strip() and not re.match(r"```|#{1,6} |\||>|\s*([-*]|\d+\.) ", lines[i]):
                part.append(lines[i].strip())
                i += 1
            if not part:
                part, i = [line], i + 1
            result.append(f"<p>{spans(' '.join(part))}</p>")
        else:
            i += 1
    return "\n".join(result)


guides = {}  # source: page


def link(target, source):
    if re.match(r"https?:|mailto:", target):
        return target
    if target.startswith("../../"):  # a page of the project on GitHub
        return json.loads((ROOT / "tools/vscode/package.json").read_text())["repository"]["url"].removesuffix(".git") + target[5:]
    name, _, anchor = target.partition("#")
    file = (source.parent / name).resolve() if name else source
    if not file.exists():
        problems.append(f"{source.relative_to(ROOT)}: the link {target} leads nowhere")
        return target
    if anchor and file.suffix == ".md":
        if anchor not in {slug(h) for h in re.findall(r"^#{1,6} (.*)$", file.read_text(), re.M)}:
            problems.append(f"{source.relative_to(ROOT)}: the link {target} has a wrong chapter")
    if file in guides:
        return guides[file] + (f"#{anchor}" if anchor else "")
    return html.escape(file.relative_to(ROOT).as_posix())


def image(target, source):
    path = link(target, source)
    if (ROOT / path).is_file():  # goes with the pages
        copy = out / "guide" / path
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / path, copy)
    return path


def build_guides():
    files = sorted((ROOT / "docs").glob("[0-9]*.md")) + [ROOT / "README.md"]
    for f in files:
        guides[f.resolve()] = f.stem.lower() + ".html"
    titles = {f: re.sub(r"^[0-9]+ — |[`*]", "", re.search(r"^# (.*)$", f.read_text(), re.M).group(1)) for f in files}
    for f in files:
        text = f.read_text()
        nav = "".join(f'<a href="{guides[g.resolve()]}">{html.escape(titles[g])}</a>' for g in files)
        chapters = "".join(f'<a class="inner" href="#{slug(h)}">{html.escape(re.sub("[`*]", "", h))}</a>' for h in re.findall(r"^## (.*)$", re.sub(r"```.*?```", "", text, flags=re.S), re.M))
        page(out / "guide" / guides[f.resolve()], titles[f], markdown(text, f.resolve()), f"<b>Guides</b>{nav}<b>On this page</b>{chapters}")
    return [(guides[f.resolve()], titles[f]) for f in files]


# ---------------------------------------------------------------- Java

def build_java():
    with tempfile.TemporaryDirectory() as work:
        subprocess.run([sys.executable, CORE / "bindings/generate.py", CORE / "include/ev3/c_api.h", f"{work}/generated"],
                       check=True, stdout=subprocess.DEVNULL)
        source = Path(work) / "src"
        shutil.copytree(ROOT / "system/ev3classes/src", source)
        shutil.copyfile(f"{work}/generated/Core.java", source / "dev/bricked/internal/io/Core.java")
        packages = sorted({".".join(f.parent.relative_to(source).parts) for f in source.rglob("*.java")})
        packages = [p for p in packages if "internal" not in p]
        result = subprocess.run(
            ["javadoc", "-quiet", "-d", out / "java", "-sourcepath", source, *packages,
             "-encoding", "UTF-8", "-docencoding", "UTF-8", "-charset", "UTF-8", "-notimestamp", "-windowtitle", "BRICKED EV3 - Java",
             "-doctitle", "Java API of the EV3 brick", "-header", '<a href="../index.html">BRICKED EV3</a>', "-group", "The brick", "dev.bricked",
             "-group", "Navigation and behavior of robots", "dev.bricked.robotics*",
             "-group", "Parts from leJOS", "dev.bricked.hardware*:dev.bricked.remote*:dev.bricked.utility*",
             "-Xdoclint:reference", "-Xmaxwarns", "1000", "--release", "8"], capture_output=True, text=True)
        for line in result.stderr.split("\n"):
            if re.search(r": (warning|error): |^error", line) and "[removal]" not in line and "[options]" not in line:
                problems.append(line.replace(str(source) + "/", ""))
        # everything in the main package must have a description
        result = subprocess.run(["javadoc", "-quiet", "-d", f"{work}/check", "-sourcepath", source, "-Xdoclint:all", "-Xmaxwarns", "1000",
                                 "--release", "8", "dev.bricked"], capture_output=True, text=True)
        for line in result.stderr.split("\n"):
            # what the arguments are is clear from their names
            if re.search(r": (warning|error): (?!no @)", line):
                problems.append(line.replace(str(source) + "/", ""))


# ---------------------------------------------------------------- all

if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    out = Path(sys.argv[1]).resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    (out / "style.css").write_text(STYLE.strip() + "\n")
    (out / "search.js").write_text(SCRIPT.strip() + "\n")

    reference(out / "cpp/index.html", "C++", '<p class="doc">Include <code>&lt;ev3/ev3.hpp&gt;</code> for everything or only the header you need. '
              "All names are in the namespace <code>ev3</code>.</p>", read_cpp())
    intro, sections = read_c()
    reference(out / "c/index.html", "C", f'<p class="doc">Include <code>&lt;ev3/c_api.h&gt;</code>. {inline(intro)}</p>', sections)
    intro, sections = read_python()
    reference(out / "python/index.html", "Python, MicroPython", f'<div class="doc">{blocks(intro)}</div>', sections)
    build_java()
    pages = build_guides()

    cards = [("Python, MicroPython", "python/index.html", "python", "The ev3core module. The fastest way to your first program."),
             ("Java", "java/index.html", "java", "The dev.bricked package, including navigation and robot behavior."),
             ("C++", "cpp/index.html", "cpp", "The libev3core library, also used by the menu."),
             ("C", "c/index.html", "c", "The ev3_c_* functions for C and other languages.")]
    body = ["<h1>BRICKED EV3</h1><p>Documentation of the system for LEGO MINDSTORMS EV3. All languages share the same classes and names.</p>",
            '<h2>Languages</h2><div class="cards">']
    for title, where, key, text in cards:
        name = next(n for n, _ in pages if n.endswith(f"-{key}.html"))
        body.append(f'<div class="card"><h3>{title}</h3><p>{text}</p><a href="guide/{name}">Guide</a> · <a href="{where}">Reference</a></div>')
    body.append("</div><h2>System</h2><ul>" + "".join(f'<li><a href="guide/{n}">{html.escape(t)}</a></li>' for n, t in pages) + "</ul>")
    page(out / "index.html", "BRICKED EV3", "".join(body),
         "<b>Reference</b>" + "".join(f'<a href="{where}">{title}</a>' for title, where, _, _ in cards))

    for problem in problems:
        print("docs:", problem, file=sys.stderr)
    print(f"documentation: {out}/index.html, {len(problems)} problems")
    sys.exit(1 if problems else 0)
