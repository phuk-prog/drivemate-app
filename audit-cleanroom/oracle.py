"""Independent, standard-library oracle for small, frozen synthetic directed graphs.

This is NOT DriveMate routing code, a parser for its data, or a legal oracle
for real roads. Restrictions must be independently resolved at the fixture's
effective time. Unknown edge eligibility blocks the scenario. Costs are
positive integer test units; no time-dependent costs or via-way restrictions.
"""
from __future__ import annotations

from dataclasses import dataclass
from heapq import heappop, heappush
from typing import Any

class FixtureError(ValueError):
    pass

@dataclass(frozen=True)
class Edge:
    id: str
    source: str
    target: str
    cost: int
    eligibility: str = "allowed"

@dataclass(frozen=True)
class Case:
    id: str
    nodes: tuple[str, ...]
    edges: tuple[Edge, ...]
    source: str
    target: str
    forbidden: frozenset[tuple[str, str]] = frozenset()
    only: tuple[tuple[str, tuple[str, ...]], ...] = ()

@dataclass(frozen=True)
class Result:
    status: str
    cost: int | None
    edges: tuple[str, ...]
    reason: str = ""

def nonempty(value: object) -> bool:
    return isinstance(value, str) and bool(value.strip())

def parse(raw: dict[str, Any]) -> Case:
    """Strict reader: unsupported truth must not silently become allowed."""
    if not isinstance(raw, dict):
        raise FixtureError("fixture must be an object")
    extra = set(raw) - {"id", "nodes", "edges", "source", "target", "forbidden", "only", "expected", "description"}
    if extra:
        raise FixtureError(f"unsupported fields: {sorted(extra)}")
    try:
        source, target, nodes = raw["source"], raw["target"], raw["nodes"]
        if not isinstance(nodes, list) or not nodes or not all(nonempty(n) for n in nodes) or len(set(nodes)) != len(nodes):
            raise FixtureError("nodes must be unique, nonempty strings")
        if not nonempty(raw["id"]) or source not in nodes or target not in nodes:
            raise FixtureError("invalid fixture id/endpoints")
        edges = []
        if not isinstance(raw["edges"], list):
            raise FixtureError("edges must be a list")
        for obj in raw["edges"]:
            if not isinstance(obj, dict) or set(obj) - {"id", "source", "target", "cost", "eligibility"}:
                raise FixtureError("unsupported edge field")
            e = Edge(obj["id"], obj["source"], obj["target"], obj["cost"], obj["eligibility"])
            if not nonempty(e.id) or e.source not in nodes or e.target not in nodes:
                raise FixtureError("invalid edge identity or endpoints")
            if type(e.cost) is not int or e.cost <= 0:
                raise FixtureError("cost must be a positive integer")
            if e.eligibility not in ("allowed", "forbidden", "unknown"):
                raise FixtureError("unknown eligibility vocabulary")
            edges.append(e)
        by_id = {e.id: e for e in edges}
        if len(by_id) != len(edges):
            raise FixtureError("duplicate edge id")
        def transition(a: str, b: str) -> tuple[str, str]:
            if a not in by_id or b not in by_id or by_id[a].target != by_id[b].source:
                raise FixtureError("turn must reference incident directed edges")
            return a, b
        forb = raw.get("forbidden", [])
        if not isinstance(forb, list) or any(not isinstance(pair, list) or len(pair) != 2 or not all(nonempty(x) for x in pair) for pair in forb):
            raise FixtureError("forbidden turns must be edge-id pairs")
        forbidden = frozenset(transition(*pair) for pair in forb)
        only = raw.get("only", {})
        if not isinstance(only, dict):
            raise FixtureError("only-turn rules must be an object")
        restrictions = []
        for a, bs in only.items():
            if a not in by_id or not isinstance(bs, list) or not bs or not all(nonempty(b) for b in bs) or len(set(bs)) != len(bs):
                raise FixtureError("invalid only-turn rule")
            for b in bs:
                transition(a, b)
                if (a, b) in forbidden:
                    raise FixtureError("conflicting turn rule")
            restrictions.append((a, tuple(bs)))
        return Case(raw["id"], tuple(nodes), tuple(edges), source, target, forbidden, tuple(restrictions))
    except (KeyError, TypeError) as exc:
        raise FixtureError(f"malformed fixture: {exc}") from exc

def solve(case: Case) -> Result:
    """Dijkstra on (node, incoming directed edge), not merely node."""
    if any(e.eligibility == "unknown" for e in case.edges):
        return Result("BLOCKED", None, (), "edge eligibility unresolved in independent truth")
    outgoing = {n: [] for n in case.nodes}
    for e in case.edges:
        if e.eligibility == "allowed":
            outgoing[e.source].append(e)
    only = dict(case.only)
    start = (case.source, None)
    best = {start: 0}
    # Queue serial prevents comparisons of None and str, and preserves deterministic tie handling.
    serial = 0
    queue = [(0, serial, case.source, None, ())]
    while queue:
        cost, _, node, incoming, path = heappop(queue)
        if best.get((node, incoming)) != cost:
            continue
        if node == case.target:
            return Result("ROUTE", cost, path)
        for e in outgoing[node]:
            if (incoming, e.id) in case.forbidden or (incoming in only and e.id not in only[incoming]):
                continue
            nxt = (e.target, e.id)
            next_cost = cost + e.cost
            if nxt not in best or next_cost < best[nxt]:
                best[nxt] = next_cost
                serial += 1
                heappush(queue, (next_cost, serial, e.target, e.id, path + (e.id,)))
    return Result("NO_ROUTE", None, ())

def judge(case: Case, candidate: dict[str, Any]) -> dict[str, Any]:
    """Independent candidate gate; checks actual edges rather than claimed cost."""
    ref = solve(case)
    if ref.status == "BLOCKED":
        return {"status": "BLOCKED", "violations": [], "reason": ref.reason}
    violations = []
    if not isinstance(candidate, dict):
        return {"status": "FAIL", "violations": ["invalid_candidate"]}
    status = candidate.get("status")
    if status not in ("ROUTE", "NO_ROUTE"):
        return {"status": "FAIL", "violations": ["invalid_status"]}
    if status == "NO_ROUTE":
        if candidate.get("edges", []) != [] or candidate.get("cost") is not None:
            violations.append("invalid_no_route_payload")
        if ref.status != "NO_ROUTE":
            violations.append("false_no_route")
    else:
        path = candidate.get("edges")
        if not isinstance(path, list) or not all(nonempty(e) for e in path):
            return {"status": "FAIL", "violations": ["invalid_edge_list"]}
        by_id = {e.id: e for e in case.edges}
        only = dict(case.only)
        node, incoming, cost = case.source, None, 0
        for edge_id in path:
            if edge_id not in by_id:
                violations.append("unknown_edge")
                break
            e = by_id[edge_id]
            if e.source != node:
                violations.append("disconnected_or_wrong_way")
            if e.eligibility != "allowed":
                violations.append("forbidden_edge")
            if (incoming, edge_id) in case.forbidden:
                violations.append("forbidden_turn")
            if incoming in only and edge_id not in only[incoming]:
                violations.append("only_turn_violation")
            node, incoming, cost = e.target, e.id, cost + e.cost
        if node != case.target:
            violations.append("wrong_destination")
        if type(candidate.get("cost")) is not int or candidate.get("cost") != cost:
            violations.append("wrong_cost")
        if ref.status == "NO_ROUTE":
            violations.append("route_when_impossible")
        elif cost != ref.cost:
            violations.append("nonoptimal_cost")
    return {"status": "FAIL" if violations else "PASS", "violations": sorted(set(violations)),
            "reference_status": ref.status, "reference_cost": ref.cost}
