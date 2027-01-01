"""Entirely new evaluator tests: hand-calculated fixtures + independent enumeration."""
import random
import json
from pathlib import Path
import unittest
from oracle import FixtureError, parse, solve, judge

def edge(id, source, target, cost, eligibility="allowed"):
    return dict(id=id, source=source, target=target, cost=cost, eligibility=eligibility)

def case(edges, source="A", target="D", **kw):
    nodes = sorted({source, target} | {x[k] for x in edges for k in ("source", "target")})
    return parse(dict(id="synthetic", nodes=nodes, edges=edges, source=source, target=target, **kw))

def exhaustive(c):
    """Independent slow DFS through all simple edge-states on tiny graphs.
    Positive costs guarantee a shortest path has no repeated edge-state.
    """
    if any(e.eligibility == "unknown" for e in c.edges):
        return ("BLOCKED", None)
    best = None
    def walk(node, incoming, seen, cost):
        nonlocal best
        if node == c.target:
            best = cost if best is None else min(best, cost)
            return
        for e in c.edges:
            if e.source != node or e.eligibility != "allowed" or e.id in seen:
                continue
            if any(a == incoming and b == e.id for a, b in c.forbidden):
                continue
            if any(a == incoming and e.id not in allowed for a, allowed in c.only):
                continue
            walk(e.target, e.id, seen | {e.id}, cost + e.cost)
    walk(c.source, None, set(), 0)
    return ("NO_ROUTE", None) if best is None else ("ROUTE", best)

class FreshOracleTests(unittest.TestCase):
    def assert_result(self, c, status, cost, path=None):
        r = solve(c)
        self.assertEqual((r.status,r.cost),(status,cost))
        if path is not None: self.assertEqual(r.edges,tuple(path))
        if r.status != "BLOCKED":
            self.assertEqual(judge(c,dict(status=r.status,cost=r.cost,edges=list(r.edges)))["status"],"PASS")

    def test_external_hand_labelled_fixture_contract(self):
        for raw in json.loads(Path(__file__).with_name("fixtures-v1.json").read_text()):
            with self.subTest(id=raw["id"]):
                expected=raw["expected"]
                self.assert_result(parse(raw),expected["status"],expected["cost"])
    def test_directed_shortest(self):
        self.assert_result(case([edge("ab","A","B",2),edge("bd","B","D",3),edge("ad","A","D",13)]),"ROUTE",5,["ab","bd"])
    def test_wrong_way_unreachable(self):
        self.assert_result(case([edge("da","D","A",1)]),"NO_ROUTE",None)
    def test_forbidden_road(self):
        self.assert_result(case([edge("ad","A","D",1,"forbidden"),edge("ab","A","B",4),edge("bd","B","D",5)]),"ROUTE",9)
    def test_forbidden_turn_preserves_alternate_incoming(self):
        c=case([edge("ab","A","B",1),edge("ac","A","C",2),edge("cb","C","B",2),edge("bd","B","D",1)],forbidden=[["ab","bd"]])
        self.assert_result(c,"ROUTE",5,["ac","cb","bd"])
    def test_compulsory_turn(self):
        c=case([edge("ab","A","B",1),edge("bd","B","D",1),edge("bc","B","C",3),edge("cd","C","D",2)],only={"ab":["bc"]})
        self.assert_result(c,"ROUTE",6,["ab","bc","cd"])
    def test_positive_cycle_needed_for_legal_arrival(self):
        c=case([edge("ab","A","B",1),edge("bc","B","C",2),edge("cb","C","B",2),edge("bd","B","D",1)],forbidden=[["ab","bd"]])
        self.assert_result(c,"ROUTE",6,["ab","bc","cb","bd"])
    def test_start_equals_destination(self):
        self.assert_result(case([],source="A",target="A"),"ROUTE",0,[])
    def test_unknown_blocks_not_false_no_route(self):
        c=case([edge("ad","A","D",1,"unknown")])
        self.assert_result(c,"BLOCKED",None)
        self.assertEqual(judge(c,{"status":"NO_ROUTE"})["status"],"BLOCKED")
    def test_equal_optimal_paths(self):
        c=case([edge("ab","A","B",1),edge("bd","B","D",2),edge("ad","A","D",3)])
        self.assertEqual(judge(c,{"status":"ROUTE","edges":["ad"],"cost":3})["status"],"PASS")
        self.assertEqual(judge(c,{"status":"ROUTE","edges":["ab","bd"],"cost":3})["status"],"PASS")
    def test_malformed_and_unsupported_truth(self):
        base=dict(id="invalid",source="A",target="D",nodes=["A","D"],edges=[edge("ad","A","D",1)])
        for patch in [dict(edges=[edge("ad","A","D",0)]),dict(edges=[edge("ad","A","D",True)]),
                      dict(edges=[edge("ad","A","D",1),edge("ad","A","D",2)]),
                      dict(forbidden=[["ad","ad"]]),dict(edges=[edge("ad","A","D",1,"unmapped")]),
                      dict(time_dependent=True),dict(nodes=["A","A","D"]),dict(edges=[{"id":"ad","source":"A","target":"D","cost":1}])]:
            with self.subTest(patch=patch):
                with self.assertRaises(FixtureError): parse(base|patch)
    def test_failure_sentinels(self):
        c=case([edge("ab","A","B",1),edge("bd","B","D",2),edge("ad","A","D",10),
                edge("closed","A","D",1,"forbidden"),edge("da","D","A",1)])
        mutants=[
            ({"status":"ROUTE","edges":["closed"],"cost":1},"forbidden_edge"),
            ({"status":"ROUTE","edges":["da"],"cost":1},"disconnected_or_wrong_way"),
            ({"status":"ROUTE","edges":["unknown"],"cost":1},"unknown_edge"),
            ({"status":"ROUTE","edges":["ab"],"cost":1},"wrong_destination"),
            ({"status":"ROUTE","edges":["ab","bd"],"cost":2},"wrong_cost"),
            ({"status":"ROUTE","edges":["ad"],"cost":10},"nonoptimal_cost"),
            ({"status":"NO_ROUTE","edges":[],"cost":None},"false_no_route"),
            ({"status":"ROUTE","edges":[],"cost":0},"wrong_destination"),
            ({"status":"ROUTE","edges":["ab","bd"],"cost":True},"wrong_cost"),
            ({"status":"UNKNOWN"},"invalid_status"),
        ]
        for candidate, code in mutants:
            with self.subTest(code=code,candidate=candidate):
                outcome=judge(c,candidate)
                self.assertEqual(outcome["status"],"FAIL")
                self.assertIn(code,outcome["violations"])
        forbidden=case([edge("ab","A","B",1),edge("bd","B","D",1),edge("ad","A","D",5)],forbidden=[["ab","bd"]])
        self.assertIn("forbidden_turn",judge(forbidden,dict(status="ROUTE",edges=["ab","bd"],cost=2))["violations"])
        only=case([edge("ab","A","B",1),edge("bc","B","C",1),edge("cd","C","D",1),edge("bd","B","D",1)],only={"ab":["bc"]})
        self.assertIn("only_turn_violation",judge(only,dict(status="ROUTE",edges=["ab","bd"],cost=2))["violations"])
    def test_seeded_independent_enumeration(self):
        rng = random.Random(290172)
        nodes=list("ABCDE")
        for n in range(300):
            edges=[]
            for a in nodes:
                for b in nodes:
                    if a!=b and rng.random()<0.29:
                        edges.append(edge(f"{a}{b}",a,b,rng.randint(1,12),"forbidden" if rng.random()<0.12 else "allowed"))
            restrictions=[[a["id"],b["id"]] for a in edges for b in edges if a["target"]==b["source"] and rng.random()<0.12]
            c=case(edges,forbidden=restrictions)
            with self.subTest(seed=290172,index=n):
                r=solve(c)
                self.assertEqual((r.status,r.cost),exhaustive(c))
                self.assertEqual(judge(c,dict(status=r.status,cost=r.cost,edges=list(r.edges)))["status"],"PASS")
    def test_metamorphic_remove_allowed_edge_never_improves_cost(self):
        rng=random.Random(892)
        nodes=list("ABCD")
        for n in range(100):
            es=[edge(f"{a}{b}",a,b,rng.randint(1,10)) for a in nodes for b in nodes if a!=b and rng.random()<0.5]
            if not es: continue
            before=solve(case(es))
            ix=rng.randrange(len(es))
            es[ix]=es[ix]|{"eligibility":"forbidden"}
            after=solve(case(es))
            with self.subTest(index=n):
                if before.status=="NO_ROUTE": self.assertEqual(after.status,"NO_ROUTE")
                elif after.status=="ROUTE": self.assertGreaterEqual(after.cost,before.cost)

if __name__=="__main__":
    unittest.main()
