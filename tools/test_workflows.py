#!/usr/bin/env python3
"""The GitHub Actions workflows (.github/workflows/*.yml) hold the least
the job needs: no pull_request_target (a fork's code with the repo's
token), only GitHub's own actions (actions/*), the workflow's token read
only, Pages and OIDC (pages: write, id-token: write) only in the job
that publishes (it runs no code of the repo), and checkout keeping no
token in .git for the steps that run the repo's code.

    python3 tools/test_workflows.py

Plain text checks (no YAML library): the files are small and hand made."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("failed: " + what)


def blocks(text):
    """{job name: its text} under jobs:, and the text before jobs:"""
    head, _, rest = text.partition("\njobs:\n")
    jobs, name = {}, None
    for line in rest.splitlines():
        m = re.match(r"^  ([A-Za-z0-9_-]+):\s*$", line)
        if m:
            name = m.group(1)
            jobs[name] = ""
        elif name:
            jobs[name] += line + "\n"
    return head, jobs


for wf in sorted((ROOT / ".github" / "workflows").glob("*.yml")):
    text = wf.read_text()
    head, jobs = blocks(text)
    n = wf.name
    check("pull_request_target" not in text, n + ": no pull_request_target")
    for use in re.findall(r"uses:\s*([^\s#]+)", text):
        check(use.startswith("actions/"), n + ": only GitHub's own actions: " + use)
    top = re.search(r"^permissions:\n((?:  .*\n)+)", head, re.M)
    check(top is not None, n + ": a top-level permissions block")
    if top:
        perms = dict(re.findall(r"^  ([a-z-]+):\s*([a-z]+)", top.group(1), re.M))
        check(perms == {"contents": "read"}, n + ": top-level permissions only contents: read, not " + str(perms))
    for job, body in jobs.items():
        writes = re.findall(r"^\s+([a-z-]+):\s*write", body, re.M)
        runs_code = "run:" in body or "actions/checkout" in body
        check(not (writes and runs_code), "%s: job %s runs the repo's code with %s: write" % (n, job, writes))
        for m in re.finditer(r"uses:\s*actions/checkout@\S+\n((?:\s{8,}.*\n)*)", body):
            check("persist-credentials: false" in m.group(1), "%s: job %s: checkout keeps no token" % (n, job))

print("test_workflows   %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
