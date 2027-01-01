#!/usr/bin/env python3
"""Splits the Server Tests build across machines, and proves that no test was lost doing it.

Nothing here is a list to maintain. What there is to build comes from ninja's `all` target and what there is to
test comes from CTest, so a new test file is picked up as soon as CMake knows it.

  libs    print the ninja targets of one part of the objects that several shards need
  shard   print the ninja targets of one shard
  test    build the test programs of one shard a batch at a time, run the CTest entries of each batch, delete the
          batch's programs, and write a report
  gate    run the sim gate, which `test` leaves out, and write a report
  verify  read the reports of every shard and fail unless together they ran every test exactly once

Every job configures the same commit and computes the same plan, so the jobs do not have to pass a plan around;
`verify` compares the plans' digests to be sure.
"""

import argparse
import collections
import hashlib
import json
import os
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

NOT_BUILT = "_NOT_BUILT"  # gtest_discover_tests() registers <program>_NOT_BUILT until the program is built
SERVER_LIB = "liblibcockatrice_network_server_remote.a"
SIM_PROGRAM = "sim_runner"
GATE = "TierASyntheticPod"  # part of the names of the plain Tier A games, which every sim gate has
# Part of the names of every test of the sim gate: the plain games and the Tier A undo probe games (Suite 3), which the
# gate step plays with SIM_SUITE3=1. Plain words, so each is also a regular expression for ctest -R.
GATE_TESTS = (GATE, "Suite3ProbeUndoTierA", "Suite3AdversarialTierA")

# Rough costs in hundredths of a CPU second. They only decide how even the shards are, never what is built or run.
# Whole numbers on purpose: every job works the plan out again, and the rounding of a sum of fractions depends on
# the order of the terms, which differs from one Python process to the next.
LINK_COST = 60
SIM_COST = 60000  # nine games, one after the other, while the other cores idle (81 s in CI Release)


def in_gate(name):
    return any(part in name for part in GATE_TESTS)


def fail(message):
    print(f"::error::{message}", file=sys.stderr)  # stdout may be a list of targets
    sys.exit(1)


# --- The build graph -------------------------------------------------------------------------------------------


def split_paths(text):
    """Splits a ninja path list on unescaped spaces and undoes the escapes."""
    return [re.sub(r"\$([ :$])", r"\1", p) for p in re.findall(r"(?:\$.|[^ $])+", text)]


class Graph:
    """The build edges of a build.ninja: which rule makes an output, and from what."""

    def __init__(self, build_dir):
        self.build_dir = Path(build_dir).resolve()
        self.rule, self.inputs, self.main_output = {}, {}, {}
        text = (self.build_dir / "build.ninja").read_text().replace("$\n", "")
        for line in text.splitlines():
            if not line.startswith("build "):
                continue
            left, right = re.match(r"build ((?:\$.|[^:$])*):(.*)", line).groups()
            outputs = [p for p in split_paths(left) if p != "|"]
            rule, *words = split_paths(right)
            inputs = [w for w in words if w not in ("|", "||", "|@")]
            for output in outputs:
                self.rule[output], self.inputs[output] = rule, inputs
                self.main_output[output] = outputs[0]

    def closure(self, root):
        seen, todo = set(), [root]
        while todo:
            node = todo.pop()
            if node in seen or node not in self.rule:
                continue
            seen.add(node)
            todo.extend(self.inputs[node])
        return seen

    def roots(self, target="all"):
        """What `ninja all` asks for, with the per-directory `<dir>/all` groups opened up."""
        found = []
        for item in self.inputs[target]:
            if item.endswith("/all") and self.rule.get(item) == "phony":
                found.extend(self.roots(item))
            elif item in self.rule:
                found.append(self.main_output[item])
        return list(dict.fromkeys(found))

    def is_program(self, node):
        return re.match(r"C(XX)?_EXECUTABLE_LINKER", self.rule[node]) is not None

    def is_object(self, node):
        return re.match(r"C(XX)?_COMPILER", self.rule[node]) is not None


def source_size(graph, node):
    source = next((i for i in graph.inputs[node] if re.search(r"\.(c|cc|cpp)$", i)), None)
    # Generated sources appear during the build, and the plan must be the same before and after it.
    path = graph.build_dir / (source or "")
    return 1024 if path.is_relative_to(graph.build_dir) else os.path.getsize(path)


def library_cost(graph, node):
    if node.endswith(".pb.cc.o"):
        return 150
    if node.endswith(".gch"):
        return 2000
    per_kb = 12 if "/server/remote/" in node else 8
    return 500 + source_size(graph, node) * per_kb // 1024


def test_cost(graph, node, uses_server):
    size = source_size(graph, node)
    return 420 + size * 12 // 1024 if uses_server else 185 + size * 25 // 1024


# --- The plan --------------------------------------------------------------------------------------------------


class Plan:
    """Gives every root of `ninja all` to exactly one shard."""

    def __init__(self, build_dir, shards):
        graph = self.graph = Graph(build_dir)
        roots = graph.roots()
        programs = [r for r in roots if graph.is_program(r)]
        self.names = {os.path.basename(p): p for p in programs}
        if len(self.names) != len(programs):
            fail("two programs have the same name, so their tests cannot be told apart")

        closures = {r: graph.closure(r) for r in roots}
        users = collections.Counter(n for r in programs for n in closures[r])
        costs, self.own_objects = {}, {}
        for program in programs:
            uses_server = any(n.endswith(SERVER_LIB) for n in closures[program])
            own = sorted(n for n in closures[program] if users[n] == 1 and graph.is_object(n))
            self.own_objects[program] = own
            costs[program] = LINK_COST + sum(test_cost(graph, n, uses_server) for n in own)
            if os.path.basename(program) == SIM_PROGRAM:
                costs[program] += SIM_COST

        # Largest first, each to the shard with the least work so far. Ties go by name, so every job agrees.
        self.members, self.load = [[] for _ in range(shards)], [0] * shards
        for program in sorted(programs, key=lambda p: (-costs[p], p)):
            shard = min(range(shards), key=lambda s: (self.load[s], s))
            self.members[shard].append(program)
            self.load[shard] += costs[program]

        # Libraries nothing links and other leftovers of `all` still have to build.
        self.members[0].extend(r for r in roots if r not in costs)

        wanted = {n for n in graph.closure("all") if graph.rule[n] != "phony"}
        shard_closures = [set().union(*(closures[r] for r in m)) if m else set() for m in self.members]
        missing = wanted - set().union(*shard_closures)
        if missing:
            fail(f"{len(missing)} build outputs are in no shard, such as {sorted(missing)[:5]}")

        times_needed = collections.Counter(n for c in shard_closures for n in c)
        self.shared = sorted(n for n in wanted if graph.is_object(n) and times_needed[n] > 1)

        text = json.dumps([sorted(m) for m in self.members])
        self.digest = hashlib.sha256(text.encode()).hexdigest()

    def library_part(self, part, parts):
        """Every object that uses a precompiled header goes to the job that builds the header.

        The compiler never writes the same precompiled header twice, byte for byte, and ccache only knows an object
        by the bytes of its header. If two jobs built the same header, the objects of one would be useless to the
        shards.
        """
        groups = collections.defaultdict(list)
        for node in self.shared:
            headers = [node] if node.endswith(".gch") else [i for i in self.graph.inputs[node] if i.endswith(".gch")]
            groups[headers[0] if headers else node].append(node)
        costs = {key: sum(library_cost(self.graph, n) for n in nodes) for key, nodes in groups.items()}
        chosen, load = [[] for _ in range(parts)], [0] * parts
        for key in sorted(groups, key=lambda k: (-costs[k], k)):
            target = min(range(parts), key=lambda p: (load[p], p))
            chosen[target].extend(groups[key])
            load[target] += costs[key]
        return chosen[part]


# --- Running and checking the tests ----------------------------------------------------------------------------


def list_tests(build_dir, *options):
    command = ["ctest", "--test-dir", build_dir, "--show-only=json-v1", *options]
    output = subprocess.run(command, check=True, capture_output=True).stdout
    return json.loads(output.decode(errors="replace"))["tests"]


def forget_build_dependencies(build_dir):
    """Takes the program each test waits for out of the lists CMake wrote.

    CMake gives it by test name, so the tests of one name in several programs of a directory all get the same one, and
    CTest does not run a test whose program it takes to be missing. Each test's own command stays as it is.
    """
    for path in Path(build_dir).rglob("*_tests.cmake"):
        text = path.read_bytes()
        cut = re.sub(rb"_CMAKE_TEST_BUILD_DEPENDS \[(=*)\[.*?\]\1\]", b"", text)
        if cut != text:
            path.write_bytes(cut)


def run_shard(args):
    """Builds and tests the shard's programs, with --batch-size a batch at a time.

    Without it, everything is built at once and kept (in Server Tests, ninja finds it all built already).

    A sanitized test program links the instrumented libraries statically and takes hundreds of megabytes, so the
    programs of a whole shard do not fit on the runner's disk. So a batch is built, its tests run, and its programs
    and their own objects deleted before the next. CTest still knows the deleted programs' tests: it reads them from
    the lists written when the programs were built, but no longer says which program a test is in, so that is noted
    while the program is there. sim_runner stays for the sim gate.

    Tests are picked by their CTest number, not their name: the same name can be in several programs, and a name would
    also pick that test in the programs already deleted.
    """
    plan = Plan(args.build_dir, args.count)
    if plan.digest != plan_file(args.build_dir).read_text():
        fail("the plan changed since the build; the split must not depend on anything the build makes")
    build_dir = plan.graph.build_dir
    programs = registered_programs(args.build_dir)
    if programs - set(plan.names):
        fail(f"these test programs are in no shard: {sorted(programs - set(plan.names))}")
    members = plan.members[args.index]
    mine = {os.path.basename(p) for p in members if plan.graph.is_program(p)}
    tested = [p for p in members if os.path.basename(p) in programs]
    size = args.batch_size or len(tested) or 1
    batches = [tested[i : i + size] for i in range(0, len(tested), size)] or [[]]
    # The libraries nobody links and the programs without tests go with the first batch, and are kept.
    batches[0] = [*batches[0], *(p for p in members if p not in tested)]

    ran, failed, skipped, codes, gate = collections.Counter(), [], 0, [], []
    unfinished = []  # batches in which some target, test program or not, did not build
    # Of the tests in our programs: every name, the names to run (not benchmarks), and the programs that had any.
    owned_all, owned, seen = collections.Counter(), collections.Counter(), set()
    for number, batch in enumerate(batches, 1):
        names = {os.path.basename(p) for p in batch}
        print(f"::group::Batch {number}/{len(batches)}: {len(batch)} targets", flush=True)
        built = subprocess.run(["ninja", "-C", args.build_dir, "-k", "0", *batch]).returncode == 0
        print("::endgroup::", flush=True)
        if not built:
            unfinished.append(number)
            print(f"::error::Batch {number} did not build completely; testing what did.", flush=True)
        if args.batch_size:
            disk_usage(args.build_dir, f"batch {number}/{len(batches)}, built")
            forget_build_dependencies(args.build_dir)  # only the batches delete programs
        # CTest numbers its tests in the order it lists them. They shift when a program gets built, so are read now.
        found = [(n, t) for n, t in enumerate(list_tests(args.build_dir), 1) if program_of(t, plan) in names]
        owned_all.update(t["name"] for _, t in found)
        seen.update(program_of(t, plan) for _, t in found)
        found = [(n, t) for n, t in found if not is_bench(t)]
        owned.update(t["name"] for _, t in found)
        gate += [t["name"] for _, t in found if in_gate(t["name"])]
        numbers = [n for n, t in found if not in_gate(t["name"])]
        if numbers:
            r, f, s, code = run_ctest(args, f"batch-{number}", numbers)
            ran, failed, skipped = ran + r, failed + f, skipped + s
            codes.append(code)
        if not args.batch_size:
            continue
        for program in batch:
            if os.path.basename(program) in programs and os.path.basename(program) != SIM_PROGRAM:
                for node in [program, *plan.own_objects[program]]:
                    (build_dir / node).unlink(missing_ok=True)
        disk_usage(args.build_dir, f"batch {number}/{len(batches)}, deleted")

    tests = list_tests(args.build_dir)
    unbuilt = {t["name"][: -len(NOT_BUILT)] for t in tests if t["name"].endswith(NOT_BUILT)}
    if unbuilt - programs:
        fail(f"only CTest's marks for missing programs may end in {NOT_BUILT}: {sorted(unbuilt - programs)}")
    if programs - mine - unbuilt:
        fail(f"these programs belong to other shards but were built here too: {sorted(programs - mine - unbuilt)}")
    build_failed = sorted(unbuilt & mine)
    empty = (programs & mine) - unbuilt - seen
    if empty:
        fail(f"no tests were found in these programs: {sorted(empty)}")

    # Tests that are not in a program of ours (a CMake script, for example) exist on every shard. The first runs them.
    wanted = [(n, t) for n, t in enumerate(tests, 1) if not t["name"].endswith(NOT_BUILT) and not is_bench(t)]
    loose = sorted((collections.Counter(t["name"] for _, t in wanted) - owned).elements())
    if set(loose) & set(owned_all):
        fail(f"these names are both in our programs and outside them: {sorted(set(loose) & set(owned_all))}")
    if loose and args.index == 0:
        r, f, s, code = run_ctest(args, "loose", [n for n, t in wanted if t["name"] in loose])
        ran, failed, skipped = ran + r, failed + f, skipped + s
        codes.append(code)
    gate = sorted(gate)
    expected = owned + (collections.Counter(loose) if args.index == 0 else collections.Counter())
    expected -= collections.Counter(gate)
    # The programs that did not build have no tests to expect, so name them; verify fails on them.
    expected += collections.Counter(f"{p}{NOT_BUILT}" for p in build_failed)

    code = next((c for c in codes if c), 0)
    report = {
        "index": args.index,
        "count": args.count,
        "commit": os.environ.get("GITHUB_SHA", ""),
        "plan": plan.digest,
        "all_programs": sorted(programs),
        "programs": sorted(programs & mine),
        "build_failed": build_failed,
        "unfinished": unfinished,
        "loose": loose,
        "gate": gate,
        "expected": expected,
        "ran": ran,
        "failed": sorted(failed),
        "skipped": skipped,
        "ctest_exit": code,
    }
    (Path(args.reports) / f"shard-{args.index}.json").write_text(json.dumps(report))
    if "GITHUB_OUTPUT" in os.environ:
        with open(os.environ["GITHUB_OUTPUT"], "a") as output:
            output.write(f"built={str(not build_failed).lower()}\n")
    print(f"Shard {args.index + 1}/{args.count}: {len(report['programs'])} programs, {sum(ran.values())} tests")
    if build_failed:
        fail(f"these programs of this shard did not build: {build_failed}")
    if unfinished:
        fail(f"not every target of this shard built, in these batches: {unfinished}")
    if ran != expected:
        fail(f"the tests that ran differ from the tests that exist: {dict((expected - ran) + (ran - expected))}")
    sys.exit(code)


def disk_usage(build_dir, when):
    free = subprocess.run(["df", "-h", "--output=avail", build_dir], capture_output=True, text=True).stdout.split()
    used = subprocess.run(["du", "-sh", build_dir], capture_output=True, text=True).stdout.split()
    print(f"Disk, {when}: {used[0] if used else '?'} in {build_dir}, {free[-1] if free else '?'} free", flush=True)


def run_gate(args):
    """Plays the sim gate's games one at a time and shows all of their output."""
    ran, failed, skipped, code = run_ctest(args, "gate", None, "-V", "-R", "|".join(GATE_TESTS))
    report = {"ran": ran, "failed": failed, "skipped": skipped, "ctest_exit": code}
    (Path(args.reports) / "sim-gate.json").write_text(json.dumps(report))
    if not ran:
        fail("the sim gate has no tests")
    sys.exit(code)


def is_bench(test):
    return any(p["name"] == "LABELS" and "bench" in p["value"] for p in test.get("properties", []))


def run_ctest(args, part, numbers, *options):
    """Runs the tests with these CTest numbers, or with numbers None those the options select."""
    reports = Path(args.reports)
    reports.mkdir(parents=True, exist_ok=True)
    junit = (reports / f"junit-{part}-{args.index}.xml").resolve()
    if numbers is not None:
        # -I Start,End,Stride,test#,...: no range, only the numbers given.
        picked = ",".join(["0,0,0", *map(str, numbers)])
        options = ("-I", picked, "--output-on-failure", "-j", str(os.cpu_count()), *options)
    command = ["ctest", "--test-dir", args.build_dir, *options, "--output-junit", str(junit)]
    code = subprocess.run(command).returncode
    ran, failed, skipped = collections.Counter(), [], 0
    for case in ET.parse(junit).getroot().iter("testcase"):
        ran[case.get("name")] += 1
        if case.get("status") == "fail":
            failed.append(case.get("name"))
        elif case.get("status") != "run":
            skipped += 1
    return ran, sorted(failed), skipped, code


def program_of(test, plan):
    """The name of the program of ours that this CTest entry starts, if any."""
    command = os.path.realpath((test.get("command") or [""])[0])
    name = os.path.basename(command)
    return name if name in plan.names and command == str(plan.graph.build_dir / plan.names[name]) else None


def registered_programs(build_dir):
    """The test programs CMake handed to CTest, built or not, read from the files it generated."""
    programs = set()
    for path in Path(build_dir).rglob("*_include.cmake"):
        programs.update(re.findall(r"add_test\(\"?(\S+?)" + NOT_BUILT, path.read_text()))
    return programs


def plan_file(build_dir):
    return Path(build_dir) / "server-test-plan.txt"


def verify(args):
    needs = json.loads(os.environ["NEEDS"])
    failures = [f"job '{job}' ended as '{r['result']}'" for job, r in needs.items() if r["result"] != "success"]
    reports = [json.loads(p.read_text()) for p in sorted(Path(args.reports).rglob("shard-*.json"))]
    if not reports:
        fail("; ".join([*failures, "no shard delivered a report"]))

    # Did every test run, and only once?
    gaps = []
    count = reports[0]["count"]
    missing = sorted(set(range(count)) - {r["index"] for r in reports})
    if missing or len(reports) != count:
        gaps.append(f"expected one report from each of {count} shards; missing: {[m + 1 for m in missing]}")
    for key in ("count", "commit", "plan", "all_programs", "loose"):
        if any(r[key] != reports[0][key] for r in reports):
            gaps.append(f"the shards disagree about '{key}'")
    everything = set(reports[0]["all_programs"])
    owners = collections.Counter(p for r in reports for p in r["programs"])
    if everything - set(owners):
        gaps.append(f"test programs no shard ran: {sorted(everything - set(owners))}")
    if [p for p, n in owners.items() if n > 1]:
        gaps.append(f"test programs more than one shard ran: {[p for p, n in owners.items() if n > 1]}")
    for r in reports:
        if r["ran"] != r["expected"] or not r["ran"]:
            gaps.append(f"shard {r['index'] + 1} did not run exactly its tests")
    for name in reports[0]["loose"]:
        if sum(r["ran"].get(name, 0) for r in reports) != 1:
            gaps.append(f"{name} did not run exactly once")

    gates = [json.loads(p.read_text()) for p in sorted(Path(args.reports).rglob("sim-gate.json"))]
    planned = collections.Counter(name for r in reports for name in r["gate"])
    if not planned or [g["ran"] for g in gates] != [planned]:
        gaps.append(f"the sim gate should have run once, with these tests: {sorted(planned)}")

    # Did everything pass?
    for r in reports:
        if r.get("build_failed"):
            failures.append(f"shard {r['index'] + 1}: these programs did not build: {r['build_failed']}")
        elif r.get("unfinished"):
            failures.append(f"shard {r['index'] + 1}: not every target built (batches {r['unfinished']})")
        if r["ctest_exit"] or r["failed"]:
            failures.append(f"shard {r['index'] + 1}: {len(r['failed'])} failed tests, ctest exit {r['ctest_exit']}")
    if any(g["ctest_exit"] or g["failed"] or g["skipped"] for g in gates):
        failures.append("the sim gate did not pass")

    total = sum(sum(r["ran"].values()) for r in [*reports, *gates])
    programs = f"{len(owners)} of {len(everything)} test programs"
    lines = [f"{total} tests from {programs}, on {len(reports)} of {count} shards."]
    skipped = sum(r["skipped"] for r in [*reports, *gates])
    complete = f"Complete: every test CTest knows was run exactly once ({skipped} of them skip themselves here)."
    lines += ["", complete] if not gaps else ["", "NOT complete:"]
    lines += [f"- {p}" for p in gaps]
    lines += ["", "Everything that ran passed."] if not failures else ["", "Not everything passed:"]
    lines += [f"- {p}" for p in failures]
    failed = sorted(name for r in [*reports, *gates] for name in r["failed"])
    if failed:
        lines += ["", f"Failed tests ({len(failed)}):", "```", *failed, "```"]
    print("\n".join(lines))
    if "GITHUB_STEP_SUMMARY" in os.environ:
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as summary:
            summary.write("\n".join(lines) + "\n")
    if gaps or failures:
        fail(f"{len(gaps) + len(failures)} problems, listed above")


def print_targets(args):
    if args.command == "libs":
        targets = Plan(args.build_dir, args.shards).library_part(args.index, args.count)
    else:
        plan = Plan(args.build_dir, args.count)
        targets = plan.members[args.index]
        plan_file(args.build_dir).write_text(plan.digest)
        print(f"Planned CPU seconds per shard: {[x // 100 for x in plan.load]}", file=sys.stderr)
        if "GITHUB_OUTPUT" in os.environ:
            with open(os.environ["GITHUB_OUTPUT"], "a") as output:
                output.write(f"has_sim={str(plan.names.get(SIM_PROGRAM) in targets).lower()}\n")
    print(f"{len(targets)} targets", file=sys.stderr)
    if not targets:
        fail("nothing to build: there are more machines than work")
    print("\n".join(targets))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    functions = {"libs": print_targets, "shard": print_targets, "test": run_shard, "gate": run_gate, "verify": verify}
    for name, function in functions.items():
        command = commands.add_parser(name)
        command.set_defaults(function=function)
        if name in ("test", "gate", "verify"):
            command.add_argument("--reports", default="reports")
        if name != "verify":
            command.add_argument("--build-dir", default="build")
            command.add_argument("--index", type=int, required=True, help="which part, from 0")
            command.add_argument("--count", type=int, required=True, help="how many parts")
        if name == "libs":
            command.add_argument("--shards", type=int, required=True, help="how many test shards there are")
        if name == "test":
            command.add_argument("--batch-size", type=int, default=0, help="build, run and delete this many at a time")
    args = parser.parse_args()
    args.function(args)


if __name__ == "__main__":
    main()
