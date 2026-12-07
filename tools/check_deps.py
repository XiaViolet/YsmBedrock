"""Check cyclic local C++ include dependencies against the maintained baseline."""

import argparse
from pathlib import Path
import re

from deps_baseline import CYCLIC_EDGES


SOURCE = Path(__file__).resolve().parents[1] / "src"
SUFFIXES = {".h", ".cpp", ".inc", ".inl"}
INCLUDE = re.compile(r'^\s*#\s*include\s*(?:"([^"\n]+)"|<([^>\n]+)>)', re.MULTILINE)
# Preserve newlines in block comments so a commented-out directive cannot become an edge.
TOKENS = re.compile(r'R"([^\s()\\]{0,16})\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|'
                    r"'(?:\\.|[^'\\\n])*'|//[^\n]*|/\*.*?\*/", re.DOTALL)


def mask_comment_or_raw_string(match):
    token = match[0]
    if token.startswith(("//", "/*", 'R"')):
        return " " + "\n" * token.count("\n")
    return token


def include_graph(root):
    files = {p: p.relative_to(root).with_suffix("").as_posix()
             for p in root.rglob("*") if p.suffix in SUFFIXES and p.is_file()}
    if not files:
        raise ValueError(f"No C++ sources found in {root}")
    graph = {module: set() for module in files.values()}
    for path, module in files.items():
        source = path.read_text(encoding="utf-8-sig").replace("\\\n", "")
        for quoted, angled in INCLUDE.findall(TOKENS.sub(mask_comment_or_raw_string, source)):
            name = quoted or angled
            folders = (path.parent, root) if quoted else (root,)
            for folder in folders:
                target = (folder / name).resolve()
                if target in files:
                    # A .cpp including its paired .h is internal to one module.
                    if files[target] != module or target == path:
                        graph[module].add(files[target])
                    break
    return graph


def cyclic_components(graph):
    """Tarjan's algorithm, considering only SCCs that contain a directed cycle."""
    indices, low, active, stack, components = {}, {}, set(), [], []

    def visit(node):
        indices[node] = low[node] = len(indices)
        stack.append(node)
        active.add(node)
        for other in graph[node]:
            if other not in indices:
                visit(other)
                low[node] = min(low[node], low[other])
            elif other in active:
                low[node] = min(low[node], indices[other])
        if low[node] == indices[node]:
            component = set()
            while node not in component:
                member = stack.pop()
                active.remove(member)
                component.add(member)
            if len(component) > 1 or node in graph[node]:
                components.append(sorted(component))

    for node in graph:
        if node not in indices:
            visit(node)
    return sorted(components)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", action="store_true", help="also list the recorded cyclic edges")
    parser.add_argument("--strict", action="store_true", help="require zero cycles, including known cycles")
    args = parser.parse_args()
    graph = include_graph(SOURCE)
    known = {(source, target) for source, targets in CYCLIC_EDGES.items() for target in targets}
    if args.baseline:
        for source, target in sorted(known):
            print(f"baseline: {source} -> {target}")
    components = cyclic_components(graph)
    print(f"Phase 3 baseline; {len(graph)} modules, {len(components)} cyclic SCCs")
    current = set()
    for component in components:
        print(f"  [{len(component)}] " + ", ".join(component))
        for module in component:
            current.update((module, target) for target in graph[module].intersection(component))
    # Comparing internal edges also catches a new cycle within an unchanged member set.
    added = current - known
    for source, target in sorted(added):
        print(f"NEW cyclic edge: {source} -> {target}")
    print(f"{len(added)} new cyclic edges")
    return int(bool(added or (args.strict and components)))


if __name__ == "__main__":
    raise SystemExit(main())
